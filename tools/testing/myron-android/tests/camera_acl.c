/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
typedef uint16_t u16;
#define swap(a, b) do { u16 tmp = (a); (a) = (b); (b) = tmp; } while (0)
#define CANOE_VMID_CP_CAMERA 13
#define CANOE_VMID_CP_CAMERA_PREVIEW 29
#define CANOE_VMID_CP_CDSP 42
#define CANOE_VMID_CP_NON_PIXEL 11
enum { QCOM_CAM_TRUSTED, QCOM_CAM_LEGACY, QCOM_CAM_CDSP, QCOM_CAM_EVA, QCOM_CAM_PREVIEW };
/* DRIVER FUNCTIONS */
int main(void)
{
	u16 ids[2] = {49,45};
	assert(camera_region_for_acl(ids, 2, 45, 49) == QCOM_CAM_TRUSTED && ids[0] == 45);
	assert(camera_region_for_acl(ids, 1, 45, 49) == QCOM_CAM_TRUSTED);
	ids[0] = 42; ids[1] = 13;
	assert(camera_region_for_acl(ids, 2, 45, 49) == QCOM_CAM_CDSP && ids[0] == 13);
	assert(camera_region_for_acl(ids, 1, 45, 49) == QCOM_CAM_LEGACY);
	ids[0] = 29; ids[1] = 13;
	assert(camera_region_for_acl(ids, 2, 45, 49) == QCOM_CAM_PREVIEW && ids[0] == 13);
	ids[0] = 29;
	assert(camera_region_for_acl(ids, 1, 45, 49) == QCOM_CAM_PREVIEW);
	ids[0] = 11;
	assert(camera_region_for_acl(ids, 1, 45, 49) == QCOM_CAM_EVA);
	ids[0] = 3; ids[1] = 45;
	assert(camera_region_for_acl(ids, 2, 45, 49) == -EACCES);
	ids[0] = ids[1] = 45;
	assert(camera_region_for_acl(ids, 2, 45, 49) == -EACCES);
	assert(camera_region_for_acl(ids, 3, 45, 49) == -EINVAL);
	puts("PASS camera UAPI VM ACLs, order, duplicate and host refusal");
}
