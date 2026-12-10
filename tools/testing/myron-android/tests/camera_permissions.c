/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint16_t u16;
#define CANOE_VMID_CP_NON_PIXEL 11
#define CANOE_VMID_CP_PIXEL 10
#define CANOE_VMID_CP_CAMERA 13
#define CANOE_VMID_CP_CAMERA_PREVIEW 29
#define CANOE_VMID_CP_CDSP 42
#define GUNYAH_RM_ACL_R 4
#define GUNYAH_RM_ACL_W 2
#define cpu_to_le16(x) (x)
#define le16_to_cpu(x) (x)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
enum { QCOM_CAM_TRUSTED, QCOM_CAM_LEGACY, QCOM_CAM_CDSP, QCOM_CAM_EVA, QCOM_CAM_PREVIEW, QCOM_CAM_EVA_PIXEL, QCOM_CAM_HOST };
struct csf_version { unsigned arch_ver, max_ver, min_ver; };
struct camera_loan { int region; u16 vmids[2]; unsigned count; };
struct camera_buffer { bool peripheral; unsigned count; struct { u16 vmid; unsigned perms; } acl[2]; };
static u16 trusted_vmid = 45, oem_vmid = 49;
/* DRIVER FUNCTIONS */
int main(void)
{
	struct csf_version ver = {2, 5, 1};
	struct camera_buffer b = {};
	struct camera_loan preview = {QCOM_CAM_PREVIEW, {13, 29}, 2};
	assert(!camera_set_acl(&b, &preview, &ver) && camera_preview_buffer(&b));
	assert(b.acl[0].perms == 6 && b.acl[1].perms == 4);
	preview.count = 1;
	assert(camera_set_acl(&b, &preview, &ver) == -EACCES);
	preview.vmids[0] = 29;
	assert(!camera_set_acl(&b, &preview, &ver) && b.acl[0].perms == 4);
	assert(camera_preview_buffer(&b));
	b.acl[0].perms = 6;
	assert(!camera_preview_buffer(&b));
	b = (struct camera_buffer){};
	struct camera_loan trusted = {QCOM_CAM_TRUSTED, {45, 49}, 2};
	assert(!camera_set_acl(&b, &trusted, &ver) && !camera_preview_buffer(&b));
	assert(b.acl[0].perms == 6 && b.acl[1].perms == 6);
	ver.min_ver = 0;
	assert(camera_set_acl(&b, &trusted, &ver) == -EACCES);
	ver.arch_ver = 3;
	assert(camera_set_acl(&b, &trusted, &ver) == -EOPNOTSUPP);
	b = (struct camera_buffer){};
	struct camera_loan eva = {.region = QCOM_CAM_EVA_PIXEL};
	assert(!camera_set_acl(&b, &eva, &ver));
	assert(b.peripheral && b.count == 1 && b.acl[0].vmid == 10 && b.acl[0].perms == 6);
	eva.region = QCOM_CAM_EVA;
	assert(!camera_set_acl(&b, &eva, &ver));
	assert(b.count == 1 && b.acl[0].vmid == 11 && b.acl[0].perms == 6);
	puts("PASS ROM preview read-only permission, paired camera writer and separate CSF 2.5 ACLs");
}
