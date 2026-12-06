// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define KERNEL_VERSION(a, b, c) ((a) * 65536 + (b) * 256 + (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(6, 18, 32)
#define EPROBE_DEFER 517
#define IS_ERR_OR_NULL(p) (!(p) || (uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((long)(p))
#define IOMMU_READ 1
#define IOMMU_WRITE 2
#define IOMMU_CACHE 4
#define GFP_KERNEL 1
#define HWFNC_ERR(...) ((void)0)
#define HWFNC_DBG_INIT(...) ((void)0)
#define dev_err(...) ((void)0)

struct device { void *of_node; };
struct iommu_domain { int id; };
struct hw_fence_driver_data {
	struct device *dev;
	struct { unsigned long start; } res;
	size_t size;
	bool uses_dynamic_allocation, has_soccp;
	void *io_mem_base;
	struct iommu_domain *soccp_domain;
	unsigned long soccp_iova;
};

static struct iommu_domain domain, *supplier;
static int property_error, map_error, maps, frees, static_unmaps;
static u32 iova = 0xd4e23000;
static size_t unmapped, last_iova;
static int of_property_read_u32(void *node, const char *key, u32 *value)
{
	if (!property_error)
		*value = iova;
	return property_error;
}
static struct iommu_domain *iommu_get_domain_for_dev(struct device *dev) { return supplier; }
static int iommu_map(struct iommu_domain *d, unsigned long va, unsigned long pa, size_t sz,
		     int flags, int gfp)
{
	assert(d == &domain && pa == 0x200000 && sz == 8192);
	assert(flags == (IOMMU_READ | IOMMU_WRITE | IOMMU_CACHE) && gfp == GFP_KERNEL);
	last_iova = va;
	maps++;
	return map_error;
}
static size_t iommu_unmap(struct iommu_domain *d, unsigned long va, size_t sz)
{
	assert(d == &domain && va == last_iova && sz == 8192);
	return unmapped;
}
static void free_pages_exact(void *base, size_t size) { assert(base && size == 8192); frees++; }
static void memunmap(void *base) { assert(base); static_unmaps++; }

/* DRIVER FUNCTIONS */

int main(void)
{
	struct device dev = {0};
	struct hw_fence_driver_data data = {
		.dev = &dev, .res.start = 0x200000, .size = 8192, .has_soccp = true,
		.uses_dynamic_allocation = true, .io_mem_base = &dev,
	};
	assert(_init_soccp_mem(NULL) == -EINVAL);
	assert(_init_soccp_mem(&data) == -EPROBE_DEFER && !maps);
	supplier = (void *)-ENODEV;
	assert(_init_soccp_mem(&data) == -ENODEV && !maps);
	supplier = &domain;
	property_error = -ENOENT;
	assert(_init_soccp_mem(&data) == -EINVAL && !maps);
	property_error = 0;
	map_error = -EBUSY;
	assert(_init_soccp_mem(&data) == -EBUSY && !data.soccp_domain);
	map_error = 0;
	assert(!_init_soccp_mem(&data) && data.soccp_domain == &domain && last_iova == iova);
	unmapped = 4096;
	hw_fence_utils_release_mem(&data);
	assert(!frees && data.io_mem_base);
	/* A separate complete mapping can release its backing pages. */
	data.soccp_domain = NULL;
	assert(!_init_soccp_mem(&data));
	unmapped = 8192;
	hw_fence_utils_release_mem(&data);
	hw_fence_utils_release_mem(&data);
	assert(frees == 1 && !data.soccp_domain && !data.io_mem_base);
	data.uses_dynamic_allocation = false;
	data.io_mem_base = &dev;
	property_error = -ENOENT;
	assert(!_init_soccp_mem(&data) && last_iova == data.res.start);
	hw_fence_utils_release_mem(&data);
	assert(static_unmaps == 1 && frees == 1);
	puts("PASS SOCCP fence IOMMU: missing supplier, fixed IOVA, failed/rejected mapping, partial unmap retention and teardown");
	return 0;
}
