// SPDX-License-Identifier: GPL-2.0
/*
 * mca_vbat_ovp_monitor.c
 *
 * battery ovp software detection and protection driver
 *
 * Copyright (c) 2024-2024 Xiaomi Technologies Co., Ltd.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 */
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/err.h>
#include <linux/platform_device.h>
#include <mca/common/mca_parse_dts.h>
#include "inc/mca_vbat_ovp_monitor.h"
#include <mca/strategy/strategy_fg_class.h>
#include <mca/strategy/strategy_class.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/platform/platform_wireless_class.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_hwid.h>
#include "hwid.h"

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_vbat_ovp_mon"
#endif

#define FAST_HEARTBEAT_TIMER_MS 10000
#define NORMAL_HEARTBEAT_TIMER_MS 60000

static int mca_vbat_mon_get_vbat_ovp_status(struct mca_vbat_ovp_mon_dev *info)
{
	int ret, temp, mv, threshold, ffc;
	int online = 0;

	if (info->fg_type != MCA_FG_TYPE_SINGLE)
		return -EOPNOTSUPP;

	/* A wired connection is sufficient, including boards built without
	 * a wireless provider. No failed query can clear a latched fault.
	 */
	ret = platform_class_buckchg_ops_get_online(MAIN_BUCK_CHARGER, &online);
	if (ret)
		return ret;
	if (!online) {
		ret = platform_class_wireless_is_present(WIRELESS_ROLE_MASTER, &online);
		if (ret)
			return ret;
	}
	if (!online)
		return -ENOTCONN;
	ret = strategy_class_fg_ops_get_temperature(&temp);
	if (ret)
		return ret;
	/* Preserve the OEM high-temperature exclusion and any active trip. */
	if (temp >= 480)
		return -EAGAIN;
	ret = strategy_class_fg_ops_get_voltage(&mv);
	if (ret)
		return ret;
	if (mv <= 0)
		return -ENODATA;
	ffc = strategy_class_fg_get_fastcharge();
	if (ffc < 0)
		return ffc;
	threshold = ffc ? info->vbat_ovp_thr_ffr_mv : info->vbat_ovp_thr_nor_mv;
	if (info->batt_ovp_status)
		return (s64)mv > (s64)threshold - info->vbat_ovp_recharge_delta_mv;
	return (s64)mv > (s64)threshold + info->vbat_ovp_thr_hys_mv;
}

static void mca_vbat_ovp_monitor_workfunc(struct work_struct *work)
{
	struct mca_vbat_ovp_mon_dev *info = container_of(
		work, struct mca_vbat_ovp_mon_dev, monitor_vbat_ovp_work.work);
	int interval = NORMAL_HEARTBEAT_TIMER_MS;
	int status;

	if (READ_ONCE(info->stopping))
		return;
	status = mca_vbat_mon_get_vbat_ovp_status(info);
	if (status < 0) {
		/* A provider may be starting or recovering. Never publish a
		 * recovery until the measurement and power path are known.
		 */
		info->resync = true;
		if (info->batt_ovp_status || (status != -ENOTCONN && status != -EOPNOTSUPP))
			interval = FAST_HEARTBEAT_TIMER_MS;
	} else {
		if (status != info->batt_ovp_status || (status && info->resync)) {
			info->batt_ovp_status = status;
			mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
					       MCA_EVENT_VBAT_OVP_CHANGE, &info->batt_ovp_status);
		}
		info->resync = false;
		if (status)
			interval = FAST_HEARTBEAT_TIMER_MS;
	}
	if (!READ_ONCE(info->stopping))
		schedule_delayed_work(&info->monitor_vbat_ovp_work, msecs_to_jiffies(interval));
}

static int mca_vbat_ovp_mon_parse_dt(struct mca_vbat_ovp_mon_dev *info)
{
	struct device_node *np = info->dev->of_node;
	int ret = 0;
	const struct mca_hwid *hwid = mca_get_hwid_info();

	if (!np) {
		mca_log_err("device tree info missing\n");
		return -1;
	}

	info->support_global_fv =
		of_property_read_bool(np, "support_global_fv");
	ret = mca_parse_dts_u32(np, "vbat_ovp_threshold_ffc",
				&info->vbat_ovp_threshold_ffc_mv,
				VBAT_OVP_THR_FFC_DEFAULT_MV);
	ret |= mca_parse_dts_u32(np, "vbat_ovp_threshold_normal",
				 &info->vbat_ovp_threshold_normal_mv,
				 VBAT_OVP_THR_NORMAL_DEFAULT_UV);
	(void)mca_parse_dts_u32(np, "vbat_ovp_threshold_ffc_gl",
				&info->vbat_ovp_threshold_ffc_gl_mv,
				VBAT_OVP_THR_FFC_GL_DEFAULT_MV);
	(void)mca_parse_dts_u32(np, "vbat_ovp_threshold_normal_gl",
				&info->vbat_ovp_threshold_normal_gl_mv,
				VBAT_OVP_THR_NORMAL_GL_DEFAULT_UV);
	ret |= mca_parse_dts_u32(np, "vbat_ovp_threshold_hys",
				 &info->vbat_ovp_thr_hys_mv,
				 VBAT_OVP_THR_DEFAULT_HYS_MV);
	ret |= mca_parse_dts_u32(np, "vbat_ovp_recharge_delta",
				 &info->vbat_ovp_recharge_delta_mv,
				 VBAT_OVP_RECHARGE_DELTA_MV);
	ret |= mca_parse_dts_u32(np, "fg_type", &info->fg_type,
				 MCA_FG_TYPE_SINGLE);

	if (hwid && info->support_global_fv &&
	    hwid->country_version != CountryCN) {
		info->vbat_ovp_thr_ffr_mv = info->vbat_ovp_threshold_ffc_gl_mv;
		info->vbat_ovp_thr_nor_mv =
			info->vbat_ovp_threshold_normal_gl_mv;
	} else {
		info->vbat_ovp_thr_ffr_mv = info->vbat_ovp_threshold_ffc_mv;
		info->vbat_ovp_thr_nor_mv = info->vbat_ovp_threshold_normal_mv;
	}

	return ret;
}

static int mca_vbat_ovp_mon_probe(struct platform_device *pdev)
{
	struct mca_vbat_ovp_mon_dev *info;
	int ret;

	info = devm_kzalloc(&pdev->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->dev = &pdev->dev;
	platform_set_drvdata(pdev, info);
	ret = mca_vbat_ovp_mon_parse_dt(info);
	if (ret) {
		mca_log_err("parse dt faile\n");
		return -1;
	}

	info->batt_ovp_status = 0;
	INIT_DELAYED_WORK(&info->monitor_vbat_ovp_work,
			  mca_vbat_ovp_monitor_workfunc);
	schedule_delayed_work(&info->monitor_vbat_ovp_work,
			      msecs_to_jiffies(NORMAL_HEARTBEAT_TIMER_MS));
	mca_log_err("%s success\n", __func__);
	return 0;
}

static void mca_vbat_ovp_mon_stop(struct platform_device *pdev)
{
	struct mca_vbat_ovp_mon_dev *info = platform_get_drvdata(pdev);

	WRITE_ONCE(info->stopping, true);
	cancel_delayed_work_sync(&info->monitor_vbat_ovp_work);
}

static const struct of_device_id match_table[] = {
	{ .compatible = "mca,vbat_ovp_monitor" },
	{},
};

static struct platform_driver mca_vbat_ovp_mon_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "mca_vbat_ovp_monitor",
		.of_match_table = match_table,
	},
	.probe = mca_vbat_ovp_mon_probe,
	.remove = mca_vbat_ovp_mon_stop,
	.shutdown = mca_vbat_ovp_mon_stop,
};

static int __init mca_vbat_ovp_mon_init(void)
{
	return platform_driver_register(&mca_vbat_ovp_mon_driver);
}
module_init(mca_vbat_ovp_mon_init);

static void __exit mca_vbat_ovp_mon_exit(void)
{
	platform_driver_unregister(&mca_vbat_ovp_mon_driver);
}
module_exit(mca_vbat_ovp_mon_exit);

MODULE_DESCRIPTION("battery ovp software protection");
MODULE_AUTHOR("jiangfei1@xiaomi.com");
MODULE_LICENSE("GPL v2");
