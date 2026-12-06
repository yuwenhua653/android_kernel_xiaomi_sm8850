/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT_ULL(x) (UINT64_C(1) << (x))
#define QCOM_SCM_VMID_HLOS 3
#define QCOM_SCM_PERM_RWX 7
#define QCOM_SCM_PERM_RW 6
#define PAGE_SIZE 4096
#define IS_ALIGNED(n, x) (!((n) & ((x) - 1)))
#define le16_to_cpu(x) (x)
#define lockdep_assert_held(x) ((void)0)
enum {
	SMMU_PROXY_MAP,
	SMMU_PROXY_MAP_RESP,
	SMMU_PROXY_UNMAP,
	SMMU_PROXY_UNMAP_RESP,
	SMMU_PROXY_ERR_RESP
};
struct smmu_proxy_msg_hdr {
	u32 msg_type, msg_size;
};
struct smmu_proxy_resp_hdr {
	u32 msg_type, msg_size;
	int ret;
};
struct smmu_proxy_unmap_req {
	struct smmu_proxy_msg_hdr hdr;
	u32 hdl;
};
struct qcom_scm_vmperm {
	int vmid, perm;
};
struct gunyah_rm_mem_acl_entry {
	uint16_t vmid;
	unsigned char perms, reserved;
};
struct camera_buffer {
	uintptr_t pages;
	size_t len;
	struct gunyah_rm_mem_acl_entry acl[2];
	unsigned int count;
	u64 owners;
	u32 handle;
	bool parcel, unknown_handle, remote_map, granted, peripheral;
	void *backing;
};
static int grant_err, host_err, lend_err, rm_err, peer_err, grants, rm_calls;
static bool uncertain;
#define page_to_phys(x) (x)
static int host_sync;
#define qcom_camera_backing_returned(x) (++host_sync)
static int qcom_scm_assign_mem(uintptr_t pages, size_t len, u64 *owners,
			       struct qcom_scm_vmperm *perms, unsigned int n)
{
	u64 dst = 0;
	for (unsigned int i = 0; i < n; i++)
		dst |= BIT_ULL(perms[i].vmid);
	int err = dst == BIT_ULL(3) ? host_err : grant_err;
	grants++;
	if (!err)
		*owners = dst;
	return err;
}
static int gunyah_rm_lend_range(uintptr_t p, size_t len,
				struct gunyah_rm_mem_acl_entry *acl,
				unsigned int n, u32 *handle, bool *lost)
{
	assert(n == 2 && acl[0].vmid == 45 && acl[1].vmid == 49);
	*lost = uncertain;
	if (!lend_err)
		*handle = 42;
	return lend_err;
}
static int gunyah_rm_reclaim_range(u32 handle)
{
	assert(handle == 42);
	rm_calls++;
	return rm_err;
}
static int camera_exchange(void *msg, size_t len, u32 expected, void *resp,
			   bool *sent)
{
	struct smmu_proxy_unmap_req *req = msg;
	assert(req->hdl == 42 && req->hdr.msg_type == SMMU_PROXY_UNMAP &&
	       len == sizeof(*req));
	assert(expected == SMMU_PROXY_UNMAP_RESP);
	*sent = true;
	return peer_err;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct camera_buffer b = { .len = 0x200000,
				   .acl = { { 45, 6, 0 }, { 49, 6, 0 } },
				   .count = 2,
				   .owners = BIT_ULL(3) };
	struct smmu_proxy_resp_hdr hdr = { 1, 28, 0 };
	u64 remote = BIT_ULL(45) | BIT_ULL(49);
	assert(!camera_check_reply(&hdr, 28, 1, 28));
	assert(camera_check_reply(&hdr, 4, 1, 28) == -EBADMSG);
	hdr.msg_type = 3;
	assert(camera_check_reply(&hdr, 28, 1, 28) == -EBADMSG);
	hdr.msg_type = 4;
	hdr.msg_size = 12;
	hdr.ret = -1;
	assert(camera_check_reply(&hdr, 12, 1, 28) == -EREMOTEIO);
	assert(!camera_check_iova(0x100000, 0x200000, 0x200000));
	assert(camera_check_iova(0xff1, 0x200000, 0x200000) == -ERANGE);
	assert(camera_check_iova(UINT64_MAX - 4095, 8192, 8192) == -ERANGE);
	assert(camera_check_iova(4096, 8192, 4096) == -ERANGE);
	grant_err = -EPERM;
	assert(camera_lend(&b) == -EPERM && b.owners == BIT_ULL(3));
	grant_err = 0;
	lend_err = -EBUSY;
	assert(camera_lend(&b) == -EBUSY && b.owners == BIT_ULL(3) &&
	       !b.parcel);
	lend_err = 0;
	assert(!camera_lend(&b) && b.owners == remote && b.parcel);
	int done = grants;
	assert(!camera_lend(&b) && grants == done);
	b.remote_map = true;
	peer_err = rm_err = -EBUSY;
	assert(camera_reclaim(&b) == -EBUSY && b.remote_map && b.parcel &&
	       b.owners == remote);
	rm_err = 0;
	host_err = -EIO;
	assert(camera_reclaim(&b) == -EIO && !b.remote_map && !b.parcel &&
	       b.owners == remote);
	done = rm_calls;
	host_err = 0;
	assert(!camera_reclaim(&b) && b.owners == BIT_ULL(3) &&
	       rm_calls == done);
	lend_err = -EBADMSG;
	uncertain = true;
	assert(camera_lend(&b) == -EBADMSG && b.unknown_handle &&
	       b.owners == remote);
	assert(camera_reclaim(&b) == -EIO && b.owners == remote);
	struct camera_buffer legacy = { .len = 4096, .acl = {{ 13, 6, 0 }, { 42, 6, 0 }},
		.count = 2, .owners = BIT_ULL(3), .peripheral = true };
	uncertain = false;
	int before = rm_calls, sync = host_sync;
	assert(!camera_lend(&legacy) && legacy.granted && !legacy.parcel &&
	       legacy.owners == (BIT_ULL(13) | BIT_ULL(42)));
	assert(!camera_lend(&legacy) && !camera_reclaim(&legacy) && !legacy.granted);
	assert(rm_calls == before && host_sync == sync + 1);
	legacy.acl[0].vmid = 11;
	legacy.count = 1;
	assert(!camera_lend(&legacy) && legacy.owners == BIT_ULL(11));
	host_err = -EIO;
	assert(camera_reclaim(&legacy) == -EIO && legacy.granted && host_sync == sync + 1);
	host_err = 0;
	assert(!camera_reclaim(&legacy) && host_sync == sync + 2);
	puts("PASS legacy camera, CDSP and EVA ownership, cache handback and failed reclaim");
	puts("PASS CSF 2.5 packet bounds, IOVA extent, ACL rollback, busy reclaim, lost LEND reply");
}
