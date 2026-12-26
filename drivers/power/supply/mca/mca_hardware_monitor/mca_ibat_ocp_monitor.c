// SPDX-License-Identifier: GPL-2.0
/*
 * mca_vbat_ovp_monitor.c
 *
 * battery ocp software detection and protection driver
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
#include "inc/mca_ibat_ocp_monitor.h"
#include <mca/strategy/strategy_fg_class.h>
#include <mca/strategy/strategy_class.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/platform/platform_wireless_class.h>
#include <mca/platform/platform_fg_ic_ops.h>
#include <mca/platform/platform_loadsw_class.h>
#include <mca/common/mca_charge_mievent.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_event.h>

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_ibat_ocp_mon"
#endif

#define FAST_HEARTBEAT_TIMER_MS 10000
#define NORMAL_HEARTBEAT_TIMER_MS 60000

static int mca_ibat_mon_get_ibat_ocp_flag(struct mca_ibat_ocp_mon_dev *info)
{
	int ret, master, slave;
	int flags = 0;

	ret = platform_fg_ops_get_curr(FG_IC_MASTER, &master);
	if (ret)
		return ret;
	ret = platform_fg_ops_get_curr(FG_IC_SLAVE, &slave);
	if (ret)
		return ret;
	if (abs((s64)master) > info->ocp_threshold[FG_IC_MASTER])
		flags |= 2;
	if (abs((s64)slave) > info->ocp_threshold[FG_IC_SLAVE])
		flags |= 1;
	return flags;
}

static int mca_ibat_mon_get_ibat_ocp_status(struct mca_ibat_ocp_mon_dev *info)
{
	bool present = true;
	int online = 0;
	int ret;

	/* The parallel-pack monitor remains disabled in the Myron DT. */
	if (info->fg_type != MCA_FG_TYPE_PARALLEL)
		return -EOPNOTSUPP;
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
	ret = platform_class_loadsw_get_present(LOADSW_ROLE_MASTER, &present);
	if (!present)
		mca_charge_mievent_report(CHARGE_DFX_LOAD_SWITCH_I2C_ERR, NULL, 0);
	if (ret)
		return ret;
	ret = strategy_class_fg_get_fastcharge();
	if (ret <= 0)
		return ret;
	return mca_ibat_mon_get_ibat_ocp_flag(info);
}

static void mca_ibat_ocp_monitor_workfunc(struct work_struct *work)
{
	struct mca_ibat_ocp_mon_dev *info = container_of(
		work, struct mca_ibat_ocp_mon_dev, monitor_ibat_ocp_work.work);
	int interval = NORMAL_HEARTBEAT_TIMER_MS;
	int status;

	if (READ_ONCE(info->stopping))
		return;
	status = mca_ibat_mon_get_ibat_ocp_status(info);
	if (status < 0) {
		/* A provider may be starting or recovering. Never publish a
		 * recovery until the measurement and power path are known.
		 */
		info->resync = true;
		if (info->batt_ocp_status || (status != -ENOTCONN && status != -EOPNOTSUPP))
			interval = FAST_HEARTBEAT_TIMER_MS;
	} else {
		if (status != info->batt_ocp_status || (status && info->resync)) {
			info->batt_ocp_status = status;
			mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
					       MCA_EVENT_IBAT_OCP_CHANGE, &info->batt_ocp_status);
		}
		info->resync = false;
		if (status)
			interval = FAST_HEARTBEAT_TIMER_MS;
	}
	if (!READ_ONCE(info->stopping))
		schedule_delayed_work(&info->monitor_ibat_ocp_work, msecs_to_jiffies(interval));
}

static int mca_ibat_ocp_mon_parse_dt(struct mca_ibat_ocp_mon_dev *info)
{
	struct device_node *np = info->dev->of_node;
	int ret = 0, ret2 = 0;

	if (!np) {
		mca_log_err("device tree info missing\n");
		return -1;
	}

	ret = mca_parse_dts_u32(np, "fg_type", &info->fg_type,
				MCA_FG_TYPE_SINGLE);
	if (ret)
		mca_log_err("parse fg_type failed\n");

	ret2 = mca_parse_dts_u32_array(np, "ocp_threshold", info->ocp_threshold,
				       2);
	if (ret2 || ret) {
		info->ocp_threshold[FG_IC_MASTER] = OCP_THRESHOLD_MAINT;
		info->ocp_threshold[FG_IC_SLAVE] = OCP_THRESHOLD_FLIP;
		mca_log_err("parse ocp_threshold failed, use default value\n");
		mca_log_info("ocp_threshold : %d %d\n", info->ocp_threshold[0],
			     info->ocp_threshold[1]);
		return -1;
	}

	mca_log_info("ocp_threshold : %d %d\n", info->ocp_threshold[0],
		     info->ocp_threshold[1]);

	return 0;
}

static int mca_ibat_ocp_mon_probe(struct platform_device *pdev)
{
	struct mca_ibat_ocp_mon_dev *info;
	int ret;

	info = devm_kzalloc(&pdev->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->dev = &pdev->dev;
	platform_set_drvdata(pdev, info);
	ret = mca_ibat_ocp_mon_parse_dt(info);
	if (ret) {
		mca_log_err("parse dt faile\n");
		return -1;
	}

	info->batt_ocp_status = 0;
	INIT_DELAYED_WORK(&info->monitor_ibat_ocp_work,
			  mca_ibat_ocp_monitor_workfunc);
	schedule_delayed_work(&info->monitor_ibat_ocp_work,
			      msecs_to_jiffies(NORMAL_HEARTBEAT_TIMER_MS));
	mca_log_err("%s success\n", __func__);
	return 0;
}

static void mca_ibat_ocp_mon_stop(struct platform_device *pdev)
{
	struct mca_ibat_ocp_mon_dev *info = platform_get_drvdata(pdev);

	WRITE_ONCE(info->stopping, true);
	cancel_delayed_work_sync(&info->monitor_ibat_ocp_work);
}

static const struct of_device_id match_table[] = {
	{ .compatible = "mca,ibat_ocp_monitor" },
	{},
};

static struct platform_driver mca_ibat_ocp_mon_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "mca_ibat_ocp_monitor",
		.of_match_table = match_table,
	},
	.probe = mca_ibat_ocp_mon_probe,
	.remove = mca_ibat_ocp_mon_stop,
	.shutdown = mca_ibat_ocp_mon_stop,
};

static int __init mca_ibat_ocp_mon_init(void)
{
	return platform_driver_register(&mca_ibat_ocp_mon_driver);
}
module_init(mca_ibat_ocp_mon_init);

static void __exit mca_ibat_ocp_mon_exit(void)
{
	platform_driver_unregister(&mca_ibat_ocp_mon_driver);
}
module_exit(mca_ibat_ocp_mon_exit);

MODULE_DESCRIPTION("battery ocp software protection");
MODULE_AUTHOR("yinshunan@xiaomi.com");
MODULE_LICENSE("GPL v2");
