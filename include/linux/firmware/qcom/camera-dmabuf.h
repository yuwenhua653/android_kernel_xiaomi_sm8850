/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_CAMERA_DMABUF_H
#define _LINUX_QCOM_CAMERA_DMABUF_H

#include <linux/types.h>

struct dma_buf;
struct page;

#define QCOM_CAMERA_DMABUF_NATIVE 1
#define DMA_ATTR_QTI_SMMU_PROXY_MAP (1UL << 18)

enum qcom_camera_region { QCOM_CAM_TRUSTED, QCOM_CAM_LEGACY, QCOM_CAM_CDSP, QCOM_CAM_EVA, QCOM_CAM_PREVIEW,
	QCOM_CAM_EVA_PIXEL, QCOM_CAM_HOST };
enum qcom_camera_heap_op { QCOM_HEAP_QUERY, QCOM_HEAP_LEND, QCOM_HEAP_RECLAIM,
	QCOM_HEAP_PIN, QCOM_HEAP_UNPIN };
typedef int (*qcom_camera_heap_fn)(struct dma_buf **backing, struct dma_buf **secure, void *data);
struct dma_buf *qcom_camera_alloc_protected(size_t len);
struct dma_buf *qcom_camera_alloc_legacy(size_t len, enum qcom_camera_region region);
enum qcom_camera_display_usage { QCOM_CAM_DISPLAY_TRUSTED, QCOM_CAM_DISPLAY_PREVIEW };
int qcom_camera_display_usage(struct dma_buf *buf);
bool qcom_camera_can_proxy(struct dma_buf *buf);
int qcom_camera_prepare_import(struct dma_buf *buf, bool proxy);
bool qcom_camera_is_protected(struct dma_buf *buf);
/* The caller holds a dma_buf reference throughout pin/attach/unpin. A successful
 * pin freezes ownership until attach has pinned the backing; unpin on every
 * post-pin exit path. Unknown exporters are rejected, never classified as host.
 */
int qcom_camera_eva_pin(struct dma_buf *buf, enum qcom_camera_region *region);
void qcom_camera_eva_unpin(struct dma_buf *buf);
void qcom_camera_backing_returned(struct dma_buf *backing);
struct dma_buf *qcom_camera_cma_backing(struct dma_buf *current_buf, size_t len, bool display,
					struct page **first);
struct dma_buf *qcom_camera_wrap_heap(struct dma_buf *backing, const char *name, u32 flags);
bool qcom_camera_heap_host_buffer(const struct dma_buf *buf);
int qcom_camera_heap_transaction(struct dma_buf *buf, enum qcom_camera_heap_op op,
				 qcom_camera_heap_fn fn, void *data);
#endif
