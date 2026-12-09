/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#define __init
#define __exit
#define EPROBE_DEFER 517
#define QCOM_SMEM_HOST_ANY UINT32_MAX
#define SMEM_ID_VENDOR_BATTERY_INFO 0x51
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
typedef uint32_t u32;
/* DRIVER TYPES */
static struct mca_smem_battery_info *batt_info, storage;
static int batt_info_lock, alloc_result, alloc_calls, get_calls;
static size_t item_size;
static void *get_result;
static void mutex_lock(int *lock) { assert(!(*lock)++); }
static void mutex_unlock(int *lock) { assert(--(*lock) == 0); }
static int qcom_smem_alloc(unsigned host, unsigned item, size_t size)
{
 assert(batt_info_lock && host == QCOM_SMEM_HOST_ANY);
 assert(item == 0x51 && size == 36);
 alloc_calls++;
 return alloc_result;
}
static void *qcom_smem_get(unsigned host, unsigned item, size_t *size)
{
 assert(batt_info_lock && host == QCOM_SMEM_HOST_ANY && item == 0x51);
 get_calls++;
 *size = item_size;
 return get_result;
}
/* DRIVER FUNCTIONS */
int main(void)
{
 alloc_result = -EPROBE_DEFER;
 assert(!mca_qcom_smem_init() && !alloc_calls);
 assert(mca_qcom_smem_is_zero_speed() == -EPROBE_DEFER);
 assert(!batt_info && !get_calls && !batt_info_lock);
 alloc_result = -ENOMEM;
 assert(mca_qcom_smem_is_zero_speed() == -ENOMEM);
 assert(!batt_info && !get_calls);
 alloc_result = -EEXIST;
 get_result = ERR_PTR(-EIO);
 assert(mca_qcom_smem_is_zero_speed() == -EIO);
 assert(!batt_info && !batt_info_lock);
 get_result = NULL;
 assert(mca_qcom_smem_is_zero_speed() == -ENODEV);
 get_result = &storage;
 item_size = sizeof(storage) - 1;
 assert(mca_qcom_smem_is_zero_speed() == -EINVAL && !batt_info);
 item_size = sizeof(storage);
 storage.zero_speed_start_mode = 1;
 assert(mca_qcom_smem_is_zero_speed() == 1 && batt_info == &storage);
 int saved_alloc = alloc_calls, saved_get = get_calls;
 storage.zero_speed_start_mode = 0;
 assert(mca_qcom_smem_is_zero_speed() == 0);
 assert(alloc_calls == saved_alloc && get_calls == saved_get && !batt_info_lock);
 mca_qcom_smem_exit();
 assert(!batt_info);
 alloc_result = 0;
 item_size += 4;
 storage.zero_speed_start_mode = 2;
 assert(mca_qcom_smem_is_zero_speed() == 2);
 mca_qcom_smem_exit();
 puts("PASS SMEM absent provider, original errors, undersized item, EEXIST, retry, live borrowed mapping and release");
}
