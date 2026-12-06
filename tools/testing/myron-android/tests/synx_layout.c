// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define SYNX_GLOBAL_MAX_OBJS 4096
#define IS_ALIGNED(x, a) (!((x) & ((a) - 1)))
struct global_region_info { void *virt_base; u32 size, custom_value; };
struct synx_global_coredata { uint64_t fields[6]; };

/* DRIVER FUNCTIONS */

int main(void)
{
	uint64_t base;
	const u32 header = 520;
	struct global_region_info mem = {&base, header + 4096 * 48, 48};
	u32 stride = 0;
	assert(!synx_global_layout(&mem, &stride) && stride == 48);
	mem.size--;
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	mem.size = 256 * 1024 - 4096;
	mem.custom_value = 56;
	assert(!synx_global_layout(&mem, &stride) && stride == 56);
	mem.custom_value = 0;
	assert(!synx_global_layout(&mem, &stride) && stride == sizeof(struct synx_global_coredata));
	mem.custom_value = 40;
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	mem.custom_value = 49;
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	mem.custom_value = UINT32_MAX - 7;
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	mem.custom_value = 48;
	mem.virt_base = (void *)((uintptr_t)&base + 1);
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	mem.virt_base = NULL;
	assert(synx_global_layout(&mem, &stride) == -EINVAL);
	puts("PASS SYNX shared-memory layout: P11U stride, exact boundary, extent, alignment and firmware overrides");
	return 0;
}
