// SPDX-License-Identifier: GPL-2.0
/*
 * mca_charger_usb_psy.c
 *
 * mc charger usb psy driver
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
#include <linux/slab.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/delay.h>
#include <linux/sched.h>
#include <linux/debugfs.h>
#include <linux/init.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <mca/common/mca_log.h>
#include <mca/strategy/strategy_class.h>
#include <mca/protocol/protocol_class.h>
#include <mca/platform/platform_buckchg_class.h>
#include "inc/mca_charger_usb_psy.h"

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "charger_usb_psy"
#endif

static enum power_supply_property usb_psy_props[] = {
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_TYPE,
	POWER_SUPPLY_PROP_USB_TYPE,
};

static int usb_psy_limit_ua(int ma)
{
	if (ma < 0 || ma > 15000)
		return -ENODATA;
	return ma * 1000;
}

static int usb_psy_get_prop(struct power_supply *psy,
			    enum power_supply_property psp,
			    union power_supply_propval *val)
{
	int rc = 0;
	int sample = 0;
	struct usb_psy_info *info = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_PRESENT:
		rc = mca_strategy_func_get_status(
			STRATEGY_FUNC_TYPE_BUCK_CHARGE,
			STRATEGY_STATUS_TYPE_ONLINE, &sample);
		if (rc || (sample != 0 && sample != 1))
			return -ENODATA;
		info->present = sample;
		val->intval = sample;
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		rc = mca_strategy_func_get_status(
			STRATEGY_FUNC_TYPE_BUCK_CHARGE,
			STRATEGY_STATUS_TYPE_ONLINE, &sample);
		if (rc || (sample != 0 && sample != 1))
			return -ENODATA;
		info->online = sample;
		val->intval = sample;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		rc = platform_class_buckchg_ops_get_bus_volt(MAIN_BUCK_CHARGER,
							      &sample);
		if (rc >= 0)
			val->intval = sample;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		rc = platform_class_buckchg_ops_get_bus_curr(MAIN_BUCK_CHARGER,
							      &sample);
		if (rc >= 0)
			val->intval = sample;
		break;
	case POWER_SUPPLY_PROP_CURRENT_MAX:
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
		/* Live bus readings and the PMIC ICL are not adapter ratings. */
		return -ENODATA;
	case POWER_SUPPLY_PROP_TYPE:
		val->intval = READ_ONCE(psy->desc->type);
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = READ_ONCE(info->usb_type);
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		if (mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_BUCK_CHARGE,
						 STRATEGY_STATUS_TYPE_ONLINE, &sample) ||
		    sample != 1)
			return -ENODATA;
		rc = platform_class_buckchg_ops_get_input_curr_lmt(
			MAIN_BUCK_CHARGER, &sample);
		if (rc)
			return -ENODATA;
		rc = usb_psy_limit_ua(sample);
		if (rc < 0)
			return rc;
		val->intval = rc;
		rc = 0;
		break;
	default:
		mca_log_err("Get prop %d is not supported in usb\n", psp);
		rc = -EINVAL;
		break;
	}

	if (rc < 0) {
		mca_log_err("Couldn't get prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}

	return 0;
}

static int usb_psy_set_prop(struct power_supply *psy,
			    enum power_supply_property psp,
			    const union power_supply_propval *pval)
{
	int rc = 0;

	switch (psp) {
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		rc = mca_strategy_func_set_config(
			STRATEGY_FUNC_TYPE_BUCK_CHARGE,
			STRATEGY_CONFIG_INPUT_CURRENT_LIMIT, pval->intval);
		break;
	default:
		mca_log_err("set prop %d is not supported in usb\n", psp);
		rc = -EINVAL;
		break;
	}

	if (rc < 0) {
		mca_log_err("Couldn't set prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}

	return 0;
}

static int usb_psy_prop_is_writeable(struct power_supply *psy,
				     enum power_supply_property prop)
{
	switch (prop) {
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		return 1;
	default:
		break;
	}

	return 0;
}

static struct power_supply_desc _usb_psy_desc = {
	.name = "usb",
	/* Android discovers chargers at boot, before type negotiation. */
	.type = POWER_SUPPLY_TYPE_USB,
	.usb_types = BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) | BIT(POWER_SUPPLY_USB_TYPE_SDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_DCP) | BIT(POWER_SUPPLY_USB_TYPE_CDP) |
		     BIT(POWER_SUPPLY_USB_TYPE_ACA) | BIT(POWER_SUPPLY_USB_TYPE_C) |
		     BIT(POWER_SUPPLY_USB_TYPE_PD) | BIT(POWER_SUPPLY_USB_TYPE_PD_PPS),
	.properties = usb_psy_props,
	.num_properties = ARRAY_SIZE(usb_psy_props),
	.get_property = usb_psy_get_prop,
	.set_property = usb_psy_set_prop,
	.property_is_writeable = usb_psy_prop_is_writeable,
};

static int usb_psy_classify(int real_type, int *usb_type)
{
	switch (real_type) {
	case XM_CHARGER_TYPE_SDP:
		*usb_type = POWER_SUPPLY_USB_TYPE_SDP;
		return POWER_SUPPLY_TYPE_USB;
	case XM_CHARGER_TYPE_CDP:
		*usb_type = POWER_SUPPLY_USB_TYPE_CDP;
		return POWER_SUPPLY_TYPE_USB_CDP;
	case XM_CHARGER_TYPE_DCP:
	case XM_CHARGER_TYPE_HVDCP2:
	case XM_CHARGER_TYPE_HVDCP3:
	case XM_CHARGER_TYPE_HVDCP3_B:
	case XM_CHARGER_TYPE_HVDCP3P5:
	case XM_CHARGER_TYPE_OCP:
		*usb_type = POWER_SUPPLY_USB_TYPE_DCP;
		return POWER_SUPPLY_TYPE_USB_DCP;
	case XM_CHARGER_TYPE_TYPEC:
		*usb_type = POWER_SUPPLY_USB_TYPE_C;
		return POWER_SUPPLY_TYPE_USB_TYPE_C;
	case XM_CHARGER_TYPE_PD:
	case XM_CHARGER_TYPE_PD_VERIFY:
		*usb_type = POWER_SUPPLY_USB_TYPE_PD;
		return POWER_SUPPLY_TYPE_USB_PD;
	case XM_CHARGER_TYPE_PPS:
		*usb_type = POWER_SUPPLY_USB_TYPE_PD_PPS;
		return POWER_SUPPLY_TYPE_USB_PD;
	case XM_CHARGER_TYPE_ACA:
		*usb_type = POWER_SUPPLY_USB_TYPE_ACA;
		return POWER_SUPPLY_TYPE_USB_ACA;
	default:
		*usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		return POWER_SUPPLY_TYPE_USB;
	}
}

void business_usb_psy_event_process(struct usb_psy_info *info)
{
	struct power_supply *battery;

	if (!info)
		return;

	/* battery.STATUS also depends on USB ONLINE when the type is unchanged. */
	power_supply_changed(info->usb_psy);
	battery = power_supply_get_by_name("battery");
	if (battery) {
		power_supply_changed(battery);
		power_supply_put(battery);
	}
}

void business_charger_update_usb_psy(int real_type, struct usb_psy_info *info)
{
	int usb_type, type = usb_psy_classify(real_type, &usb_type);

	WRITE_ONCE(info->usb_type, usb_type);
	WRITE_ONCE(info->usb_psy_desc->type, type);
	business_usb_psy_event_process(info);
}

static int charger_usb_psy_init(struct usb_psy_info *info)
{
	struct power_supply_config usb_cfg = {};
	int rc = 0;

	_usb_psy_desc.type = POWER_SUPPLY_TYPE_USB;
	info->usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	usb_cfg.drv_data = info;
	usb_cfg.fwnode = dev_fwnode(info->dev);
	info->usb_psy =
		power_supply_register(info->dev, &_usb_psy_desc, &usb_cfg);
	if (IS_ERR(info->usb_psy)) {
		mca_log_err("Couldn't register usb power supply\n");
		return PTR_ERR(info->usb_psy);
	}
	info->usb_psy_desc = &_usb_psy_desc;

	return rc;
}

struct usb_psy_info *business_charger_usb_psy_init(struct device *dev)
{
	struct usb_psy_info *info;
	int rc = 0;

	info = devm_kzalloc(dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return NULL;

	info->dev = dev;
	rc = charger_usb_psy_init(info);
	if (rc < 0) {
		pr_err("Couldn't init usb psy rc=%d\n", rc);
		return NULL;
	}


	mca_log_err("usb psy success\n");
	return info;
}

void business_charger_usb_psy_deinit(struct usb_psy_info *info)
{
	if (!info || IS_ERR_OR_NULL(info->usb_psy))
		return;

	power_supply_unregister(info->usb_psy);
	info->usb_psy = NULL;
}
