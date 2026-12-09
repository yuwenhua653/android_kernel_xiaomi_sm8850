// SPDX-License-Identifier: GPL-2.0
/* Myron SMEM battery information. Derived from the pinned Xiaomi MCA source.
 * The Myron stock ABI exports one int(void) getter and owns a 36-byte item.
 * The returned qcom_smem_get mapping is borrowed and must never be kfree'd.
 */
#include <linux/module.h>
#include <linux/types.h>
#include <linux/err.h>
#include <linux/compiler.h>
#include <linux/mutex.h>
#include <linux/soc/qcom/smem.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_smem.h>

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_smem"
#endif
#define SMEM_ID_VENDOR_BATTERY_INFO 0x51
struct mca_smem_battery_info {
 u32 reserved[8];
 u32 zero_speed_start_mode;
};
static struct mca_smem_battery_info *batt_info;
static DEFINE_MUTEX(batt_info_lock);

/* Called with batt_info_lock held. Failed acquisition remains retryable. */
static int mca_qcom_smem_acquire(void)
{
 struct mca_smem_battery_info *info;
 size_t size = 0;
 int ret;
 ret = qcom_smem_alloc(QCOM_SMEM_HOST_ANY, SMEM_ID_VENDOR_BATTERY_INFO,
                       sizeof(*info));
 if (ret < 0 && ret != -EEXIST)
  return ret;
 info = qcom_smem_get(QCOM_SMEM_HOST_ANY, SMEM_ID_VENDOR_BATTERY_INFO, &size);
 if (IS_ERR(info))
  return PTR_ERR(info);
 if (!info)
  return -ENODEV;
 if (size < sizeof(*info))
  return -EINVAL;
 WRITE_ONCE(batt_info, info);
 return 0;
}

int mca_qcom_smem_is_zero_speed(void)
{
 int ret = 0;

 /* MCA callers run in sleepable policy/worker context. Keep the borrowed
  * mapping unpublished until its size is checked, and retry on later reads
  * if the SMEM provider has not probed yet. Missing data must remain an
  * error so callers retain their ordinary thermal/current limits.
  */
 mutex_lock(&batt_info_lock);
 if (!batt_info)
  ret = mca_qcom_smem_acquire();
 if (!ret)
  ret = READ_ONCE(batt_info->zero_speed_start_mode);
 mutex_unlock(&batt_info_lock);
 return ret;
}
EXPORT_SYMBOL(mca_qcom_smem_is_zero_speed);

static int __init mca_qcom_smem_init(void)
{
 /* module_init has no deferred-probe retry mechanism. */
 return 0;
}
module_init(mca_qcom_smem_init);
static void __exit mca_qcom_smem_exit(void)
{
 WRITE_ONCE(batt_info, NULL);
}
module_exit(mca_qcom_smem_exit);
MODULE_DESCRIPTION("mca get smem info");
MODULE_AUTHOR("liuliang10@xiaomi.com");
MODULE_LICENSE("GPL v2");
