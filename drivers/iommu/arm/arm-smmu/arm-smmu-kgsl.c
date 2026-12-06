// SPDX-License-Identifier: GPL-2.0-only
/*
 * SM8850 KGSL. Use a separate S1 domain for the GMU-requested secure
 * context switch record. As in the Qualcomm page table allocator, the
 * walker may read table pages but only CP_PIXEL owns the data pages.
 */
#include <linux/err.h>
#include <linux/firmware/qcom/qcom_scm.h>
#include <linux/mm.h>
#include <linux/platform_device.h>
#include <linux/qcom-smmu-context.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <asm/cacheflush.h>
#include <dt-bindings/firmware/qcom,scm.h>

#include "arm-smmu.h"
#include "arm-smmu-qcom.h"

#define PIXEL		BIT_ULL(QCOM_SCM_VMID_CP_PIXEL)
#define HLOS		BIT_ULL(QCOM_SCM_VMID_HLOS)

struct qcom_kgsl_csw {
	struct list_head pages;
	struct iommu_domain *domain;
	unsigned long iova;
	size_t mapped;
};

static int kgsl_assign(struct page *page, size_t size, bool table)
{
	struct qcom_scm_vmperm perms[] = {
		{ QCOM_SCM_VMID_HLOS, QCOM_SCM_PERM_RW },
		{ QCOM_SCM_VMID_CP_PIXEL, table ? QCOM_SCM_PERM_READ : QCOM_SCM_PERM_RW },
	};
	u64 owners = HLOS;
	int ret;

	/* No dirty HLOS cache lines may survive the transfer. */
#if defined(CONFIG_ARM64) && !defined(MODULE)
	dcache_clean_inval_poc((unsigned long)page_address(page),
			       (unsigned long)page_address(page) + size);
#else
	return -EOPNOTSUPP;
#endif

	ret = qcom_scm_assign_mem(page_to_phys(page), size, &owners,
				  table ? perms : &perms[1], table ? 2 : 1);
	if (ret || owners != (table ? HLOS | PIXEL : PIXEL)) {
		/* The owner is uncertain. Do not put these pages back in the buddy. */
		pr_err("myron: KGSL SCM assign %s failed %d, withholding %zu bytes\n",
		       table ? "pgtable" : "CSW", ret, size);
		return -EADDRNOTAVAIL;
	}
	return 0;
}

static void kgsl_reclaim(struct page *page, unsigned int order, bool table)
{
	struct qcom_scm_vmperm perms = { QCOM_SCM_VMID_HLOS, QCOM_SCM_PERM_RWX };
	size_t size = PAGE_SIZE << order;
	u64 owners = table ? HLOS | PIXEL : PIXEL;
	int ret;

	ret = qcom_scm_assign_mem(page_to_phys(page), size, &owners, &perms, 1);
	if (ret || owners != HLOS) {
		pr_err("myron: KGSL SCM reclaim failed %d, withholding %zu bytes\n",
		       ret, size);
		return;
	}
	memset(page_address(page), 0, size);
	__free_pages(page, order);
}

/* The three-level 4K GPU domain uses single-page LPAE tables. */
static void *kgsl_pt_alloc(void *cookie, size_t size, gfp_t gfp)
{
	struct page *page;

	if (!size || size > PAGE_SIZE || !gfpflags_allow_blocking(gfp))
		return NULL;

	page = alloc_page(gfp | __GFP_ZERO);
	if (!page || kgsl_assign(page, PAGE_SIZE, true))
		return NULL;
	return page_address(page);
}

struct kgsl_pt_release {
	struct work_struct work;
	struct page *page;
};

static void kgsl_pt_reclaim(struct work_struct *work)
{
	struct kgsl_pt_release *r = container_of(work, struct kgsl_pt_release, work);

	kgsl_reclaim(r->page, 0, true);
	kfree(r);
}

static void kgsl_pt_free(void *cookie, void *ptr, size_t size)
{
	struct kgsl_pt_release *r;

	/* io-pgtable can free from an atomic context. SCM calls may sleep. */
	r = kmalloc(sizeof(*r), GFP_ATOMIC);
	if (!r) {
		pr_err_ratelimited("myron: KGSL cannot queue reclaim, withholding table page\n");
		return;
	}
	r->page = virt_to_page(ptr);
	INIT_WORK(&r->work, kgsl_pt_reclaim);
	schedule_work(&r->work);
}

/* Called only for the dedicated KGSL child on the Adreno QSMMU. */
int qcom_kgsl_init_secure(struct arm_smmu_domain *d, struct io_pgtable_cfg *cfg,
			  struct device *dev)
{
	struct iommu_fwspec *spec = dev_iommu_fwspec_get(dev);

	if (!IS_ENABLED(CONFIG_ARM64_4K_PAGES) || !IS_BUILTIN(CONFIG_ARM_SMMU) ||
	    !spec || spec->num_ids != 1 || spec->ids[0] != 2 ||
	    d->domain.type != IOMMU_DOMAIN_UNMANAGED || d->cfg.cbndx < 2 ||
	    d->stage != ARM_SMMU_DOMAIN_S1 || d->cfg.fmt != ARM_SMMU_CTX_FMT_AARCH64 ||
	    !(cfg->pgsize_bitmap & SZ_4K) || cfg->ias < 33 || cfg->ias > 39)
		return -EINVAL;
	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;

	cfg->alloc = kgsl_pt_alloc;
	cfg->free = kgsl_pt_free;
	return 0;
}

void qcom_kgsl_csw_free(struct qcom_kgsl_csw *csw)
{
	struct page *page, *next;

	if (IS_ERR_OR_NULL(csw))
		return;
	if (csw->mapped && iommu_unmap(csw->domain, csw->iova, csw->mapped) != csw->mapped) {
		pr_err("myron: KGSL incomplete CSW unmap, keeping memory protected\n");
		return;
	}
	list_for_each_entry_safe(page, next, &csw->pages, lru) {
		list_del(&page->lru);
		kgsl_reclaim(page, compound_order(page), false);
	}
	kfree(csw);
}
EXPORT_SYMBOL_GPL(qcom_kgsl_csw_free);

/* Caller owns the attached domain and serializes this one private record. */
struct qcom_kgsl_csw *qcom_kgsl_csw_alloc(struct iommu_domain *domain,
					  unsigned long iova, size_t size)
{
	struct arm_smmu_domain *d;
	struct qcom_kgsl_csw *csw;
	struct io_pgtable *pt;
	unsigned int max_order = get_order(SZ_1M);
	int ret;

	if (!size || size > SZ_256M || !IS_ALIGNED(size, PAGE_SIZE) ||
	    (iova != SZ_4G && iova != SZ_4G - SZ_256M))
		return ERR_PTR(-EINVAL);

	/* Check the domain provider before container_of, then require the
	 * exact allocator installed for SID 2. A DMA/default domain cannot
	 * be used even if it happens to occupy the same context bank.
	 */
	if (IS_ERR_OR_NULL(domain) || domain->type != IOMMU_DOMAIN_UNMANAGED ||
	    qcom_iommu_get_context_bank_nr(domain) < 2)
		return ERR_PTR(-EOPNOTSUPP);
	d = container_of(domain, struct arm_smmu_domain, domain);
	if (!d->pgtbl_ops)
		return ERR_PTR(-ENODEV);
	pt = io_pgtable_ops_to_pgtable(d->pgtbl_ops);
	if (pt->cfg.alloc != kgsl_pt_alloc || pt->cfg.free != kgsl_pt_free ||
	    !qcom_scm_is_available())
		return ERR_PTR(-EOPNOTSUPP);

	csw = kzalloc(sizeof(*csw), GFP_KERNEL);
	if (!csw)
		return ERR_PTR(-ENOMEM);
	INIT_LIST_HEAD(&csw->pages);
	csw->domain = domain;
	csw->iova = iova;
	while (csw->mapped < size) {
		unsigned int order = min_t(unsigned int, max_order,
				ilog2((size - csw->mapped) >> PAGE_SHIFT));
		struct page *page;
		size_t len;

		page = alloc_pages(GFP_KERNEL | __GFP_COMP | __GFP_ZERO |
				   __GFP_NOWARN | __GFP_NORETRY, order);
		if (!page) {
			if (order) {
				max_order = order - 1;
				continue;
			}
			ret = -ENOMEM;
			goto fail;
		}
		len = PAGE_SIZE << order;
		ret = kgsl_assign(page, len, false);
		if (ret)
			goto fail;
		list_add_tail(&page->lru, &csw->pages);
		ret = iommu_map(domain, iova + csw->mapped, page_to_phys(page),
				len, IOMMU_READ | IOMMU_WRITE | IOMMU_PRIV |
				IOMMU_NOEXEC, GFP_KERNEL);
		if (ret)
			goto fail;
		csw->mapped += len;
	}
	return csw;
fail:
	pr_err("myron: KGSL secure CSW failed after %zu of %zu bytes: %d\n",
	       csw->mapped, size, ret);
	qcom_kgsl_csw_free(csw);
	return ERR_PTR(ret < 0 ? ret : -EIO);
}
EXPORT_SYMBOL_GPL(qcom_kgsl_csw_alloc);
