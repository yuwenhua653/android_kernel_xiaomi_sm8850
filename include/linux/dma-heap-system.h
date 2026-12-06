/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_DMA_HEAP_SYSTEM_H
#define _LINUX_DMA_HEAP_SYSTEM_H

#include <linux/kconfig.h>
#include <linux/types.h>

struct dma_buf;

#if IS_REACHABLE(CONFIG_DMABUF_HEAPS_SYSTEM)
bool dma_heap_is_system_buffer(const struct dma_buf *buf);
#else
static inline bool dma_heap_is_system_buffer(const struct dma_buf *buf)
{
	return false;
}
#endif
#endif
