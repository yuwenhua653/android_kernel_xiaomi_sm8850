/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64, phys_addr_t;
typedef uint32_t __le32;
#define SZ_64 64u
#define ALIGN(v, n) (((v) + (n) - 1) & -(size_t)(n))
#define BIT_ULL(b) (UINT64_C(1) << (b))
#define BITS_PER_TYPE(t) (8 * sizeof(t))
#define hweight64 __builtin_popcountll
#define cpu_to_le64(x) (x)
#define cpu_to_le32(x) (x)
#define GFP_KERNEL 0
#define EPROBE_DEFER 517
#define dev_err(...) ((void)0)
#define __free(x)
struct qcom_scm_vmperm {
	int vmid, perm;
};
struct qcom_scm_current_perm_info {
	uint32_t vmid, perm;
	uint64_t ctx;
	uint32_t ctx_size;
};
struct qcom_scm_mem_map_info {
	uint64_t mem_addr, mem_size;
};
static struct {
	void *dev, *mempool;
} scm, *__scm = &scm;
static unsigned char storage[4096] __attribute__((aligned(64)));
static u64 from, to;
static int status, calls;
static void *qcom_tzmem_alloc(void *pool, size_t size, int flags)
{
	assert(size <= sizeof(storage));
	memset(storage, 0, sizeof(storage));
	return storage;
}
#define qcom_tzmem_to_phys(p) ((uintptr_t)(p))
static int __qcom_scm_assign_mem(void *dev, uintptr_t base, size_t bytes,
				 uintptr_t src, size_t ns, uintptr_t dst,
				 size_t nd)
{
	struct qcom_scm_mem_map_info *map = (void *)base;
	struct qcom_scm_current_perm_info *perms = (void *)dst;
	uint32_t *ids = (void *)src;
	calls++;
	assert(map->mem_addr == 0x18000000 && map->mem_size == 0x200000);
	assert(bytes == sizeof(*map));
	from = to = 0;
	for (size_t i = 0; i < ns / sizeof(*ids); i++)
		from |= BIT_ULL(ids[i]);
	for (size_t i = 0; i < nd / sizeof(*perms); i++)
		to |= BIT_ULL(perms[i].vmid);
	return status;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct qcom_scm_vmperm remote[] = { { 45, 6 }, { 49, 6 } },
			       host = { 3, 7 }, invalid = { -1, 6 };
	u64 owners = BIT_ULL(3), peers = BIT_ULL(45) | BIT_ULL(49);
	assert(!qcom_scm_assign_mem(0x18000000, 0x200000, &owners, remote, 2));
	assert(owners == peers && from == BIT_ULL(3) && to == peers);
	status = -EBUSY;
	assert(qcom_scm_assign_mem(0x18000000, 0x200000, &owners, &host, 1) ==
	       status);
	assert(owners == peers && from == peers && to == BIT_ULL(3));
	status = 0;
	assert(!qcom_scm_assign_mem(0x18000000, 0x200000, &owners, &host, 1) &&
	       owners == BIT_ULL(3));
	assert(qcom_scm_assign_mem(0, 1, &owners, &invalid, 1) == -EINVAL);
	invalid.vmid = 64;
	assert(qcom_scm_assign_mem(0, 1, &owners, &invalid, 1) == -EINVAL &&
	       calls == 3);
	invalid.vmid = 63;
	assert(!qcom_scm_assign_mem(0x18000000, 0x200000, &owners, &invalid,
				    1) &&
	       owners == BIT_ULL(63));
	puts("PASS actual SCM request: TVM 45 + OEM 49 round trip, rejected reclaim, VMID boundaries");
}
