// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef uint64_t u64;
typedef uint64_t dma_addr_t;
#define U32_MAX UINT32_MAX
#define DMA_BIT_MASK(n) ((1ULL << (n))-1)
#define min_t(t,a,b) ((t)(a)<(t)(b)?(t)(a):(t)(b))
struct mhi_controller {
	bool tme_supported_image;
	u64 iova_start, iova_stop;
};
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
	const u64 lo = 0x88000000ULL, size = 0x28000000ULL;
	struct mhi_controller c = {
		.tme_supported_image = true, .iova_start = lo,
		.iova_stop = lo+size-1,
	};
	assert(cnss_dma_window_mask(DMA_BIT_MASK(36),lo,size,true) == DMA_BIT_MASK(32));
	assert(cnss_dma_window_mask(DMA_BIT_MASK(36),lo,size,false) == DMA_BIT_MASK(36));
	assert(cnss_dma_window_mask(DMA_BIT_MASK(36),1ULL<<32,size,true) == DMA_BIT_MASK(36));
	assert(mhi_boot_dma_in_window(&c,lo,1));
	assert(mhi_boot_dma_in_window(&c,c.iova_stop,1));
	assert(!mhi_boot_dma_in_window(&c,c.iova_stop,2));
	assert(!mhi_boot_dma_in_window(&c,lo-1,1));
	assert(!mhi_boot_dma_in_window(&c,1ULL<<32,1));
	assert(!mhi_boot_dma_in_window(&c,lo,SIZE_MAX));
	assert(!mhi_boot_dma_in_window(&c,lo,0));
	c.tme_supported_image = false;
	assert(mhi_boot_dma_in_window(&c,1ULL<<32,1));
	puts("PASS Peach 32-bit DMA aperture, inclusive bounds and overflow rejection without changing other controllers");
	return 0;
}
