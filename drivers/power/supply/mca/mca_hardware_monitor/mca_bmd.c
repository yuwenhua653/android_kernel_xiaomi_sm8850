// SPDX-License-Identifier: GPL-2.0
/*
 * mca_bmd.c
 *
 * battery missing detection driver
 *
 * Copyright (c) 2023-2023 Xiaomi Technologies Co., Ltd.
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
#include <linux/mutex.h>
#include <linux/err.h>
#include <linux/iio/consumer.h>
#include <linux/platform_device.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_parse_dts.h>
#include <mca/common/mca_sysfs.h>
#include <mca/common/mca_charge_mievent.h>
#include <mca/strategy/strategy_class.h>
#include <mca/strategy/strategy_fg_class.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/platform/platform_wireless_class.h>
#include "inc/mca_bmd.h"

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_bmd"
#endif

#define BTB_OPEN_MAX_VOL 1900
#define BTB_OPEN_MIN_VOL 1700

#define MONITOR_HEARTBEAT_TIMER_MS 500
#define DELAY_REPORT_BMD_STS_MS 2500
#define BMD_ATTACHED_POLL_MS 5000
#define BMD_STARTUP_RETRIES 20

#define MCA_BMD_DUAL_FG 1

struct bmd_scheme_data {
	int scheme;
	struct iio_channel *channel;
	int gpio;
	bool cfg_failed;
};

struct mca_bmd_dev {
	struct device *dev;
	struct bmd_scheme_data bmd_scheme[MAX_BTB];
	struct delayed_work monitor_bmd_work;
	struct mutex lock;
	bool stopped;
	bool sysfs_ready;
	bool attached;
	bool poll_unplugged;
	bool replay;
	bool sampled;
	unsigned int retries;
	bool batt_missing;
	int fake_batt;
	int fg_type;
};

enum bmd_scheme {
	ADC_SCHEME,
	GPIO_SCHEME,
	INT_SCHEME,
	IIC_SCHEME,
	MAX_SCHEME,
};

/* The PMIC GPIO provider may register after the battery monitor. Never
 * sample an unrequested pin or a pin whose direction setup failed.
 */
static void mca_bmd_request_gpio(struct mca_bmd_dev *info, int index)
{
	struct bmd_scheme_data *btb = &info->bmd_scheme[index];
	int gpio, ret;

	gpio = of_get_named_gpio(info->dev->of_node, "btb_gpio", 0);
	if (gpio < 0)
		return;
	ret = devm_gpio_request_one(info->dev, gpio, GPIOF_IN, "btb_gpio");
	if (ret)
		return;
	btb->gpio = gpio;
	smp_store_release(&btb->cfg_failed, false);
}

static bool mca_bmd_get_btb_status(struct mca_bmd_dev *info, int index)
{
	int ret;
	int data = 0;
	bool bmd_online = false;

	if (!info || index < 0 || index >= MAX_BTB ||
	    smp_load_acquire(&info->bmd_scheme[index].cfg_failed))
		return false;

	switch (info->bmd_scheme[index].scheme) {
	case ADC_SCHEME:
		ret = iio_read_channel_processed(
			info->bmd_scheme[index].channel, &data);
		if (ret < 0) {
			mca_log_err(
				"Error in reading btb_adc_voltage channel\n");
			bmd_online = false;
		} else if (data > BTB_OPEN_MIN_VOL && data < BTB_OPEN_MAX_VOL) {
			bmd_online = false;
		} else {
			bmd_online = true;
		}
		break;
	case GPIO_SCHEME:
		data = gpio_get_value_cansleep(info->bmd_scheme[index].gpio);
		bmd_online = data == 0;
		break;
	case IIC_SCHEME:
		if (info->fg_type == MCA_BMD_DUAL_FG)
			ret = strategy_class_fg_dual_is_chip_ok(index);
		else
			ret = strategy_class_fg_is_chip_ok();
		bmd_online = ret > 0;
		break;
	default:
		bmd_online = false;
		break;
	}

	return bmd_online;
}

static int mca_bmd_get_status(int type, void *value, void *data)
{
	struct mca_bmd_dev *info = data;
	u32 *status = value;

	if (type != STRATEGY_STATUS_TYPE_BMD_BATT_MISSING || !status || !info)
		return -1;

	*status = READ_ONCE(info->batt_missing);
	return 0;
}

/* One writer for boot, cable changes and recovery. The first sample is
 * conservative until both the gauge and the connector confirm presence.
 * Publish before notifying: quick charge also queries this state directly.
 */
static void mca_bmd_monitor_workfunc(struct work_struct *work)
{
	struct mca_bmd_dev *info =
		container_of(work, struct mca_bmd_dev, monitor_bmd_work.work);
	bool online[MAX_BTB], missing, changed, report_missing, report_fake;
	bool dual = info->fg_type == MCA_BMD_DUAL_FG;
	int fake, master, i;
	unsigned int delay = 0;

	mutex_lock(&info->lock);
	if (info->stopped) {
		mutex_unlock(&info->lock);
		return;
	}
	for (i = 0; i < MAX_BTB; i++) {
		if (info->bmd_scheme[i].scheme == GPIO_SCHEME &&
		    info->bmd_scheme[i].cfg_failed &&
		    (info->retries || info->attached))
			mca_bmd_request_gpio(info, i);
		online[i] = mca_bmd_get_btb_status(info, i);
	}

	master = online[MASTER_BTB];
	missing = !master || !online[SLAVE_BTB];
	fake = dual ? missing : (!master && !online[SLAVE_BTB]);
	changed = !info->sampled || info->batt_missing != missing;
	report_missing = info->replay || changed;
	report_fake = info->fake_batt != fake || (dual && info->replay);
	WRITE_ONCE(info->batt_missing, missing);
	info->fake_batt = fake;
	info->sampled = true;
	info->replay = false;

	if (missing && info->retries) {
		info->retries--;
		delay = MONITOR_HEARTBEAT_TIMER_MS;
	} else if (info->attached) {
		delay = BMD_ATTACHED_POLL_MS;
	} else if (info->poll_unplugged) {
		delay = MONITOR_HEARTBEAT_TIMER_MS;
	}
	if (delay)
		schedule_delayed_work(&info->monitor_bmd_work, msecs_to_jiffies(delay));
	mutex_unlock(&info->lock);

	if (report_missing)
		mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
				       MCA_EVENT_BATT_BTB_CHANGE, &missing);
	if (changed) {
		if (!missing)
			mca_charge_mievent_set_state(MIEVENT_STATE_END,
				dual ? CHARGE_DFX_DUAL_BATTERY_MISSING :
				       CHARGE_DFX_BATTERY_MISSING);
		else if (dual)
			mca_charge_mievent_report(CHARGE_DFX_DUAL_BATTERY_MISSING,
						  &master, 1);
		else
			mca_charge_mievent_report(CHARGE_DFX_BATTERY_MISSING, NULL, 0);
	}
	if (report_fake)
		mca_event_block_notify(MCA_EVENT_TYPE_BATTERY_INFO,
				       MCA_EVENT_BATTERY_FAKE_POWER, &fake);
}

static int mca_bmd_process_event(int event, int value, void *data)
{
	struct mca_bmd_dev *info = data;
	bool attached;

	if (!info)
		return -EINVAL;

	switch (event) {
	case MCA_EVENT_BMD_RESAMPLE:
		/* A newly registered consumer needs a sample, not a cable event. */
		mutex_lock(&info->lock);
		if (!info->stopped) {
			info->replay = true;
			mod_delayed_work(system_wq, &info->monitor_bmd_work, 0);
		}
		mutex_unlock(&info->lock);
		return 0;
	case MCA_EVENT_USB_CONNECT:
	case MCA_EVENT_WIRELESS_CONNECT:
		attached = true;
		break;
	case MCA_EVENT_USB_DISCONNECT:
	case MCA_EVENT_WIRELESS_DISCONNECT:
		attached = false;
		break;
	default:
		return 0;
	}

	mutex_lock(&info->lock);
	if (!info->stopped) {
		info->attached = attached;
		info->poll_unplugged = !attached;
		info->retries = BMD_STARTUP_RETRIES;
		info->replay = true;
		mod_delayed_work(system_wq, &info->monitor_bmd_work, 0);
	}
	mutex_unlock(&info->lock);
	return 0;
}

static int mca_bmd_parse_dt(struct mca_bmd_dev *info)
{
	struct device_node *node = info->dev->of_node;
	int ret;
	int val[MAX_BTB] = { 0 };
	int i;

	if (!node) {
		mca_log_err("device tree info missing\n");
		return -1;
	}

	ret = mca_parse_dts_u32_array(node, "btb_bmd_scheme", val, MAX_BTB);
	if (ret < 0) {
		mca_log_err("parse btb_bmd_scheme failed\n");
		return ret;
	}

	for (i = 0; i < MAX_BTB; i++) {
		info->bmd_scheme[i].scheme = val[i];
		switch (info->bmd_scheme[i].scheme) {
		case ADC_SCHEME:
			info->bmd_scheme[i].channel =
				devm_iio_channel_get(info->dev, "btb_adc");
			if (IS_ERR(info->bmd_scheme[i].channel))
				return PTR_ERR(info->bmd_scheme[i].channel);
			break;
		case GPIO_SCHEME:
			info->bmd_scheme[i].cfg_failed = true;
			mca_bmd_request_gpio(info, i);
			break;
		case INT_SCHEME:
		case IIC_SCHEME:
			info->bmd_scheme[i].cfg_failed = false;
			break;
		default:
			break;
		}
	}

	mca_parse_dts_u32(node, "fg_type", &info->fg_type, 0);
	return 0;
}

enum btb_attr_list {
	BTB_PROP_MASTER,
	BTB_PROP_SLAVE,
	BTB_PROP_MISSING,
};

static ssize_t btb_sysfs_show(struct device *dev, struct device_attribute *attr,
			      char *buf);

struct mca_sysfs_attr_info btb_sysfs_field_tbl[] = {
	mca_sysfs_attr_ro(btb_sysfs, 0440, BTB_PROP_MASTER, btb_master_status),
	mca_sysfs_attr_ro(btb_sysfs, 0440, BTB_PROP_SLAVE, btb_slave_status),
	mca_sysfs_attr_ro(btb_sysfs, 0440, BTB_PROP_MISSING,
			  btb_missing_status),
};

#define BTB_SYSFS_ATTRS_SIZE ARRAY_SIZE(btb_sysfs_field_tbl)

static struct attribute *btb_sysfs_attrs[BTB_SYSFS_ATTRS_SIZE + 1];

static const struct attribute_group btb_sysfs_attr_group = {
	.attrs = btb_sysfs_attrs,
};

static ssize_t btb_sysfs_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct mca_sysfs_attr_info *attr_info;
	ssize_t count = 0;
	struct mca_bmd_dev *info = dev_get_drvdata(dev);
	bool btb_online = 0;

	attr_info = mca_sysfs_lookup_attr(attr->attr.name, btb_sysfs_field_tbl,
					  BTB_SYSFS_ATTRS_SIZE);
	if (!attr_info)
		return -1;

	switch (attr_info->sysfs_attr_name) {
	case BTB_PROP_MASTER:
		btb_online = mca_bmd_get_btb_status(info, MASTER_BTB);
		count = scnprintf(buf, PAGE_SIZE, "%d\n", btb_online);
		break;
	case BTB_PROP_SLAVE:
		btb_online = mca_bmd_get_btb_status(info, SLAVE_BTB);
		count = scnprintf(buf, PAGE_SIZE, "%d\n", btb_online);
		break;
	case BTB_PROP_MISSING:
		count = scnprintf(buf, PAGE_SIZE, "%d\n", READ_ONCE(info->batt_missing));
		break;
	default:
		break;
	}

	return count;
}

static int btb_sysfs_create_group(struct device *dev)
{
	mca_sysfs_init_attrs(btb_sysfs_attrs, btb_sysfs_field_tbl,
			     BTB_SYSFS_ATTRS_SIZE);
	return mca_sysfs_create_link_group(SYSFS_DEV_5, "bmd", dev,
					   &btb_sysfs_attr_group);
}

static int mca_bmd_probe(struct platform_device *pdev)
{
	struct mca_bmd_dev *info;
	int ret;
	int online = 0;
	int present = 0;

	info = devm_kzalloc(&pdev->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->dev = &pdev->dev;
	platform_set_drvdata(pdev, info);
	mutex_init(&info->lock);
	INIT_DELAYED_WORK(&info->monitor_bmd_work, mca_bmd_monitor_workfunc);
	info->batt_missing = true;
	info->replay = true;
	info->retries = BMD_STARTUP_RETRIES;

	ret = mca_bmd_parse_dt(info);
	if (ret)
		return ret;

	platform_class_buckchg_ops_get_online(MAIN_BUCK_CHARGER, &online);
	platform_class_wireless_is_present(WIRELESS_ROLE_MASTER, &present);
	info->attached = online > 0 || present > 0;
	ret = mca_strategy_ops_register(STRATEGY_FUNC_TYPE_BMD,
					mca_bmd_process_event, mca_bmd_get_status,
					NULL, info);
	if (ret)
		return ret;
	info->sysfs_ready = !btb_sysfs_create_group(info->dev);
	schedule_delayed_work(&info->monitor_bmd_work,
			      msecs_to_jiffies(DELAY_REPORT_BMD_STS_MS));
	return 0;
}

static void mca_bmd_stop(struct platform_device *pdev)
{
	struct mca_bmd_dev *info = platform_get_drvdata(pdev);

	mutex_lock(&info->lock);
	if (info->stopped) {
		mutex_unlock(&info->lock);
		return;
	}
	info->stopped = true;
	mutex_unlock(&info->lock);
	mca_strategy_ops_unregister(STRATEGY_FUNC_TYPE_BMD, info);
	cancel_delayed_work_sync(&info->monitor_bmd_work);
	if (info->sysfs_ready)
		mca_sysfs_remove_link_group(SYSFS_DEV_5, "bmd", info->dev,
					    &btb_sysfs_attr_group);
}

static const struct of_device_id match_table[] = {
	{ .compatible = "mca,bmd" },
	{},
};

static struct platform_driver mca_bmd_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "mca_bmd",
		.of_match_table = match_table,
	},
	.probe = mca_bmd_probe,
	.remove = mca_bmd_stop,
	.shutdown = mca_bmd_stop,
};

static int __init mca_bmd_init(void)
{
	return platform_driver_register(&mca_bmd_driver);
}
module_init(mca_bmd_init);

static void __exit mca_bmd_exit(void)
{
	platform_driver_unregister(&mca_bmd_driver);
}
module_exit(mca_bmd_exit);

MODULE_DESCRIPTION("battery missing detection");
MODULE_AUTHOR("lvxiaofeng@xiaomi.com");
MODULE_LICENSE("GPL v2");
