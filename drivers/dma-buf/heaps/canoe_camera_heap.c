// SPDX-License-Identifier: GPL-2.0-only
/* Qualcomm gralloc allocates first and lends its fd before publishing it. */
#include <linux/dma-buf.h>
#include <linux/firmware/qcom/camera-dmabuf.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>

struct canoe_heap_buffer {
	struct mutex lock;
	struct dma_buf *backing;
	struct dma_buf *secure;
	unsigned int attachments;
	unsigned int import_pins;
	bool host_used;
};

static struct dma_buf *host_backing(struct dma_buf *buf)
{
	struct canoe_heap_buffer *b = buf->priv;
	struct dma_buf *backing = ERR_PTR(-EACCES);

	mutex_lock(&b->lock);
	if (!b->secure) {
		/* Even a closed userspace mapping may have left long-term pins. */
		b->host_used = true;
		backing = b->backing;
	}
	mutex_unlock(&b->lock);
	return backing;
}

static int canoe_attach(struct dma_buf *buf, struct dma_buf_attachment *a)
{
	struct canoe_heap_buffer *b = buf->priv;
	struct dma_buf_attachment *inner;
	struct dma_buf *backing;

	mutex_lock(&b->lock);
	backing = b->secure ?: b->backing;
	inner = dma_buf_attach(backing, a->dev);
	if (!IS_ERR(inner)) {
		a->priv = inner;
		b->attachments++;
		if (!b->secure)
			b->host_used = true;
	}
	mutex_unlock(&b->lock);
	return PTR_ERR_OR_ZERO(inner);
}

static void canoe_detach(struct dma_buf *buf, struct dma_buf_attachment *a)
{
	struct dma_buf_attachment *inner = a->priv;
	struct canoe_heap_buffer *b = buf->priv;

	mutex_lock(&b->lock);
	dma_buf_detach(inner->dmabuf, inner);
	b->attachments--;
	mutex_unlock(&b->lock);
}

static struct sg_table *canoe_map(struct dma_buf_attachment *a, enum dma_data_direction dir)
{
	struct dma_buf_attachment *inner = a->priv;
	struct canoe_heap_buffer *b = a->dmabuf->priv;

	/* The active attachment pins this choice until detach. */
	if ((a->dma_map_attrs & DMA_ATTR_QTI_SMMU_PROXY_MAP) && !b->secure)
		return ERR_PTR(-EACCES);
	inner->dma_map_attrs = a->dma_map_attrs;
	return dma_buf_map_attachment_unlocked(inner, dir);
}

static void canoe_unmap(struct dma_buf_attachment *a, struct sg_table *sg,
			enum dma_data_direction dir)
{
	dma_buf_unmap_attachment_unlocked(a->priv, sg, dir);
}

static int canoe_begin(struct dma_buf *buf, enum dma_data_direction dir)
{
	struct dma_buf *backing = host_backing(buf);

	return IS_ERR(backing) ? PTR_ERR(backing) : dma_buf_begin_cpu_access(backing, dir);
}

static int canoe_end(struct dma_buf *buf, enum dma_data_direction dir)
{
	struct dma_buf *backing = host_backing(buf);

	return IS_ERR(backing) ? PTR_ERR(backing) : dma_buf_end_cpu_access(backing, dir);
}

static int canoe_mmap(struct dma_buf *buf, struct vm_area_struct *vma)
{
	struct dma_buf *backing = host_backing(buf);

	return IS_ERR(backing) ? PTR_ERR(backing) : dma_buf_mmap(backing, vma, vma->vm_pgoff);
}

static int canoe_vmap(struct dma_buf *buf, struct iosys_map *map)
{
	struct dma_buf *backing = host_backing(buf);

	return IS_ERR(backing) ? PTR_ERR(backing) : dma_buf_vmap_unlocked(backing, map);
}

static void canoe_vunmap(struct dma_buf *buf, struct iosys_map *map)
{
	struct canoe_heap_buffer *b = buf->priv;

	dma_buf_vunmap_unlocked(b->backing, map);
}

static void canoe_release(struct dma_buf *buf)
{
	struct canoe_heap_buffer *b = buf->priv;

	if (b->secure)
		dma_buf_put(b->secure);
	dma_buf_put(b->backing);
	kfree(b);
}

static const struct dma_buf_ops canoe_ops = {
	.attach = canoe_attach, .detach = canoe_detach,
	.map_dma_buf = canoe_map, .unmap_dma_buf = canoe_unmap,
	.begin_cpu_access = canoe_begin, .end_cpu_access = canoe_end,
	.mmap = canoe_mmap, .vmap = canoe_vmap, .vunmap = canoe_vunmap,
	.release = canoe_release,
};

/* Consume the allocator's private reference even on failure. */
struct dma_buf *qcom_camera_wrap_heap(struct dma_buf *backing, const char *name, u32 flags)
{
	DEFINE_DMA_BUF_EXPORT_INFO(info);
	struct canoe_heap_buffer *b;
	struct dma_buf *buf = ERR_PTR(-ENOMEM);

	if (IS_ERR(backing))
		return backing;
	b = kzalloc(sizeof(*b), GFP_KERNEL);
	if (b) {
		mutex_init(&b->lock);
		b->backing = backing;
		info.exp_name = name;
		info.ops = &canoe_ops;
		info.size = backing->size;
		info.flags = flags;
		info.priv = b;
		buf = dma_buf_export(&info);
	}
	if (IS_ERR(buf)) {
		kfree(b);
		dma_buf_put(backing);
	}
	return buf;
}
EXPORT_SYMBOL_GPL(qcom_camera_wrap_heap);

/* Classifying an fd as ordinary for KGSL or DRM commits it to HLOS.
 * Otherwise a concurrent LEND could race that driver's permission check.
 */
bool qcom_camera_heap_host_buffer(const struct dma_buf *buf)
{
	struct canoe_heap_buffer *b;
	bool host;

	if (!buf || buf->ops != &canoe_ops)
		return false;
	b = buf->priv;
	mutex_lock(&b->lock);
	host = !b->secure;
	if (host)
		b->host_used = true;
	mutex_unlock(&b->lock);
	return host;
}
EXPORT_SYMBOL_GPL(qcom_camera_heap_host_buffer);

int qcom_camera_heap_transaction(struct dma_buf *buf, enum qcom_camera_heap_op op,
				 qcom_camera_heap_fn fn, void *data)
{
	struct canoe_heap_buffer *b;
	int ret;

	if (!buf || buf->ops != &canoe_ops)
		return -EXDEV;
	b = buf->priv;
	mutex_lock(&b->lock);
	if (op == QCOM_HEAP_LEND && (b->host_used || b->secure || b->attachments || b->import_pins))
		ret = -EBUSY;
	else if (op == QCOM_HEAP_RECLAIM && (b->attachments || b->import_pins))
		ret = -EBUSY;
	else if (op == QCOM_HEAP_UNPIN) {
		ret = b->import_pins ? 0 : -EINVAL;
		if (!ret)
			b->import_pins--;
	} else if (op == QCOM_HEAP_PIN && b->import_pins == UINT_MAX) {
		ret = -EOVERFLOW;
	} else if (!fn) {
		ret = -EINVAL;
	} else {
		ret = fn(&b->backing, &b->secure, data);
		if (!ret && op == QCOM_HEAP_PIN)
			b->import_pins++;
	}
	mutex_unlock(&b->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_camera_heap_transaction);

MODULE_IMPORT_NS("DMA_BUF");
MODULE_LICENSE("GPL");
