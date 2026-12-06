/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_CAMERA_DMABUF_H
#define _LINUX_QCOM_CAMERA_DMABUF_H

#include <linux/types.h>

struct dma_buf;
struct page;

#define QCOM_CAMERA_DMABUF_NATIVE 1
#define DMA_ATTR_QTI_SMMU_PROXY_MAP (1UL << 18)

struct dma_buf *qcom_camera_alloc_protected(size_t len);
bool qcom_camera_can_proxy(struct dma_buf *buf);
struct page *qcom_camera_alloc_pages(size_t len);
void qcom_camera_free_pages(struct page *pages, size_t len);

#endif
