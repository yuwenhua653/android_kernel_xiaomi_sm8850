// SPDX-License-Identifier: GPL-2.0-only
/* Qualcomm modem remote filesystem shared-memory UIO interface. */
#include <linux/dma-map-ops.h>
#include <linux/dma-mapping.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/kref.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/uio_driver.h>
#include <linux/workqueue.h>

#define RMTFS_DMA_ATTRS (DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE)

struct rmtfs_uio {
	struct uio_info info;
	struct device *dev;
	struct kref refs;
	struct delayed_work reclaim;
	void *cpu;
	dma_addr_t dma;
	size_t allocated;
	u64 owners;
};

static int rmtfs_phys_range(struct sg_table *sgt, size_t needed, phys_addr_t *base)
{
	struct scatterlist *sg;
	phys_addr_t start, end;
	int i;

	if (!sgt->orig_nents || !needed)
		return -EINVAL;
	start = sg_phys(sgt->sgl);
	if (!start || !PAGE_ALIGNED(start))
		return -EINVAL;
	end = start;
	for_each_sg(sgt->sgl, sg, sgt->orig_nents, i) {
		if (sg_phys(sg) != end ||
		    check_add_overflow(end, (phys_addr_t)sg->length, &end))
			return -ERANGE;
	}
	if (end - start < needed)
		return -ERANGE;
	*base = start;
	return 0;
}

static int rmtfs_share(struct rmtfs_uio *r, bool navigation)
{
	struct qcom_scm_vmperm dest[] = {
		{ QCOM_SCM_VMID_HLOS, QCOM_SCM_PERM_RW },
		{ QCOM_SCM_VMID_MSS_MSA, QCOM_SCM_PERM_RW },
		{ QCOM_SCM_VMID_NAV, QCOM_SCM_PERM_RW },
	};

	return qcom_scm_assign_mem(r->info.mem[0].addr, r->info.mem[0].size,
				   &r->owners, dest, navigation ? 3 : 2);
}

static void rmtfs_reclaim(struct work_struct *work)
{
	struct rmtfs_uio *r = container_of(to_delayed_work(work), struct rmtfs_uio, reclaim);
	struct qcom_scm_vmperm host = { QCOM_SCM_VMID_HLOS, QCOM_SCM_PERM_RW };
	int ret;

	if (r->owners != BIT_ULL(QCOM_SCM_VMID_HLOS)) {
		ret = qcom_scm_assign_mem(r->info.mem[0].addr, r->info.mem[0].size,
					  &r->owners, &host, 1);
		if (ret) {
			dev_err_ratelimited(r->dev, "RMTFS reclaim failed (%d), retaining pages\n", ret);
			schedule_delayed_work(&r->reclaim, 30 * HZ);
			return;
		}
	}
	if (r->cpu)
		dma_free_attrs(r->dev, r->allocated, r->cpu, r->dma, RMTFS_DMA_ATTRS);
	put_device(r->dev);
	kfree(r);
}

static void rmtfs_last_ref(struct kref *ref)
{
	struct rmtfs_uio *r = container_of(ref, struct rmtfs_uio, refs);

	schedule_delayed_work(&r->reclaim, 0);
}

static void rmtfs_vma_open(struct vm_area_struct *vma)
{
	struct rmtfs_uio *r = vma->vm_private_data;

	kref_get(&r->refs);
}

static void rmtfs_vma_close(struct vm_area_struct *vma)
{
	struct rmtfs_uio *r = vma->vm_private_data;

	kref_put(&r->refs, rmtfs_last_ref);
}

static const struct vm_operations_struct rmtfs_vm_ops = {
	.open = rmtfs_vma_open,
	.close = rmtfs_vma_close,
};

static int rmtfs_mmap(struct uio_info *info, struct vm_area_struct *vma)
{
	struct rmtfs_uio *r = container_of(info, struct rmtfs_uio, info);
	size_t size = vma->vm_end - vma->vm_start;
	int ret;

	if (vma->vm_pgoff || size > info->mem[0].size || !(vma->vm_flags & VM_SHARED))
		return -EINVAL;
	vm_flags_set(vma, VM_DONTEXPAND | VM_DONTDUMP);
	vma->vm_page_prot = dma_pgprot(r->dev, vma->vm_page_prot, RMTFS_DMA_ATTRS);
	ret = remap_pfn_range(vma, vma->vm_start, PHYS_PFN(info->mem[0].addr),
			      size, vma->vm_page_prot);
	if (ret)
		return ret;
	vma->vm_ops = &rmtfs_vm_ops;
	vma->vm_private_data = r;
	rmtfs_vma_open(vma);
	return 0;
}

static int rmtfs_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct resource *res;
	struct rmtfs_uio *r;
	struct sg_table sgt;
	phys_addr_t base;
	size_t guard;
	u32 id;
	int ret;

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "rmtfs");
	if (!res || res->start || of_property_read_u32(np, "qcom,client-id", &id) || id != 1)
		return -ENODEV;
	if (!resource_size(res) || resource_size(res) > SIZE_MAX ||
	    !PAGE_ALIGNED(resource_size(res)))
		return -EINVAL;
	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;
	guard = of_property_read_bool(np, "qcom,guard-memory") ? SZ_4K : 0;
	if (guard && !PAGE_ALIGNED(guard))
		return -EINVAL;
	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return -ENOMEM;
	r->dev = get_device(dev);
	kref_init(&r->refs);
	INIT_DELAYED_WORK(&r->reclaim, rmtfs_reclaim);
	r->owners = BIT_ULL(QCOM_SCM_VMID_HLOS);
	if (check_add_overflow((size_t)resource_size(res), 2 * guard, &r->allocated)) {
		ret = -EOVERFLOW;
		goto put;
	}
	r->cpu = dma_alloc_attrs(dev, r->allocated, &r->dma, GFP_KERNEL, RMTFS_DMA_ATTRS);
	if (!r->cpu) {
		ret = -ENOMEM;
		goto put;
	}
	ret = dma_get_sgtable_attrs(dev, &sgt, r->cpu, r->dma, r->allocated, RMTFS_DMA_ATTRS);
	if (ret)
		goto put;
	ret = rmtfs_phys_range(&sgt, r->allocated, &base);
	sg_free_table(&sgt);
	if (ret)
		goto put;
	r->info.name = "rmtfs";
	r->info.version = "1.0";
	r->info.mmap = rmtfs_mmap;
	r->info.mem[0].addr = base + guard;
	r->info.mem[0].size = resource_size(res);
	r->info.mem[0].memtype = UIO_MEM_PHYS;
	ret = rmtfs_share(r, of_property_read_bool(np, "qcom,vm-nav-path"));
	if (ret)
		goto put;
	ret = uio_register_device(dev, &r->info);
	if (ret)
		goto put;
	platform_set_drvdata(pdev, r);
	return 0;

put:
	kref_put(&r->refs, rmtfs_last_ref);
	return dev_err_probe(dev, ret, "cannot publish RMTFS shared memory\n");
}

static void rmtfs_remove(struct platform_device *pdev)
{
	struct rmtfs_uio *r = platform_get_drvdata(pdev);

	uio_unregister_device(&r->info);
	kref_put(&r->refs, rmtfs_last_ref);
}

static const struct of_device_id rmtfs_match[] = {
	{ .compatible = "qcom,sharedmem-uio" },
	{}
};

static struct platform_driver rmtfs_driver = {
	.probe = rmtfs_probe,
	.remove = rmtfs_remove,
	.driver = {
		.name = "qcom-rmtfs-uio",
		.of_match_table = rmtfs_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(rmtfs_driver);
