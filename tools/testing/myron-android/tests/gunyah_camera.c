/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16, __le16;
typedef uint32_t u32, __le32;
typedef uint64_t u64, phys_addr_t;
#define BIT(n) (1u << (n))
#define PAGE_ALIGNED(x) (!((x) & 4095))
#define U32_MAX UINT32_MAX
#define GUNYAH_RM_RPC_MEM_LEND 0x51000012
#define GUNYAH_RM_MEM_TYPE_NORMAL 0
#define GUNYAH_RESOURCE_TYPE_MSGQ_TX 2
#define GUNYAH_RESOURCE_TYPE_MSGQ_RX 3
#define cpu_to_le16(x) (x)
#define cpu_to_le32(x) (x)
#define cpu_to_le64(x) (x)
#define le32_to_cpu(x) (x)
#define le64_to_cpu(x) (x)
#define __free(x)
#define kfree(x) ((void)0)
struct gunyah_rm {
	int unused;
};
struct gunyah_rm_mem_acl_entry {
	u16 vmid;
	u8 perms, reserved;
};
struct gunyah_rm_mem_share_req_header {
	u8 mem_type, pad, flags, pad1;
	u32 label;
};
struct gunyah_rm_mem_share_req_acl_section {
	u16 n_entries, pad;
	struct gunyah_rm_mem_acl_entry entries[];
};
struct gunyah_rm_mem_entry {
	u64 phys_addr, size;
} __attribute__((packed));
struct gunyah_rm_mem_share_req_mem_section {
	u16 n_entries, pad;
	struct gunyah_rm_mem_entry entries[];
} __attribute__((packed));
struct gunyah_msgq_pair {
	u64 tx, rx;
};
struct gunyah_rm_hyp_resource {
	u8 type;
	u32 resource_label;
	u64 cap_id;
};
struct gunyah_rm_hyp_resources {
	u32 n_entries;
	struct gunyah_rm_hyp_resource entries[4];
};
static struct gunyah_rm rm;
static bool available = true;
static struct gunyah_rm_hyp_resources res;
static u32 reply;
static size_t response = 4;
static int failure, calls;
static struct gunyah_rm *gunyah_rm_default(void)
{
	return available ? &rm : NULL;
}
static int gunyah_rm_get_hyp_resources(struct gunyah_rm *r, u16 vmid,
				       struct gunyah_rm_hyp_resources **o)
{
	assert(r == &rm && vmid == 45);
	*o = &res;
	return 0;
}
static int gunyah_rm_call_checked(struct gunyah_rm *r, u32 msg, void *req,
				  size_t len, void **buf, size_t *n, bool *u)
{
	u8 *b = req;
	size_t count = b[8];
	assert(r == &rm && msg == GUNYAH_RM_RPC_MEM_LEND);
	assert(count == 1 || count == 2);
	assert(len == 36 + 4 * count && b[0] == 0 && b[12] == 45 && b[14] == 6);
	if (count == 2)
		assert(b[16] == 49 && b[18] == 6);
	assert(b[12 + 4 * count] == 1);
	u64 pa, size;
	memcpy(&pa, b + 16 + 4 * count, 8);
	memcpy(&size, b + 24 + 4 * count, 8);
	assert(pa == 0x2200000 && size == 0x200000 && !b[len - 4]);
	calls++;
	*buf = &reply;
	*n = response;
	*u = failure == -EIO;
	return failure;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct gunyah_rm_mem_acl_entry vm[] = { { 45, 6, 0 }, { 49, 6, 0 } };
	struct gunyah_msgq_pair pair = {};
	u32 h = 0;
	bool uncertain = true;
	res = (struct gunyah_rm_hyp_resources){
		3, { { 2, 1, 77 }, { 3, 0x10a, 205 }, { 2, 0x10a, 209 } }
	};
	assert(!gunyah_rm_get_msgq_pair(45, 0x10a, &pair) && pair.tx == 209 &&
	       pair.rx == 205);
	res.n_entries = 2;
	assert(gunyah_rm_get_msgq_pair(45, 0x10a, &pair) == -ENXIO);
	res.n_entries = 4;
	res.entries[3] = res.entries[2];
	assert(gunyah_rm_get_msgq_pair(45, 0x10a, &pair) == -EEXIST);
	reply = 55;
	assert(!gunyah_rm_lend_range(0x2200000, 0x200000, vm, 1, &h,
				     &uncertain) &&
	       h == 55 && !uncertain);
	assert(!gunyah_rm_lend_range(0x2200000, 0x200000, vm, 2, &h,
				     &uncertain));
	response = 2;
	assert(gunyah_rm_lend_range(0x2200000, 0x200000, vm, 2, &h,
				    &uncertain) == -EBADMSG &&
	       uncertain);
	response = 4;
	failure = -EPERM;
	assert(gunyah_rm_lend_range(0x2200000, 0x200000, vm, 2, &h,
				    &uncertain) == -EPERM &&
	       !uncertain);
	failure = -EIO;
	assert(gunyah_rm_lend_range(0x2200000, 0x200000, vm, 2, &h,
				    &uncertain) == -EIO &&
	       uncertain);
	assert(gunyah_rm_lend_range(1, 4096, vm, 2, &h, &uncertain) ==
		       -EINVAL &&
	       !uncertain && calls == 5);
	available = false;
	assert(gunyah_rm_get_msgq_pair(45, 0x10a, &pair) == -ENODEV);
	puts("PASS live RM queue label, missing/duplicate resources, actual one/two-VM LEND wire bytes and reply errors");
}
