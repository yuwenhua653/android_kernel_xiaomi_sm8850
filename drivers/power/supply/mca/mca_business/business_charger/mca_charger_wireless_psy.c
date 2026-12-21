// SPDX-License-Identifier: GPL-2.0
/*
 * mca_charger_wireless_psy.c
 *
 * mca_charger_wireless_psy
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
#include "inc/mca_charger_wireless_psy.h"
#include <mca/strategy/strategy_fg_class.h>
#include <mca/platform/platform_wireless_class.h>
#include <linux/overflow.h>
#include <linux/thermal.h>
#include <mca/strategy/strategy_wireless_class.h>

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_charger_wireless_psy"
#endif

static enum power_supply_property wireless_psy_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX,
};

static int wireless_psy_get_prop(struct power_supply *psy,
				 enum power_supply_property psp,
				 union power_supply_propval *val)
{
	struct wireless_psy_info *info = power_supply_get_drvdata(psy);
	const bool myron = IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON);
	const bool nezha = IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA);
	int sample = 0, scale = 1, ret;

	switch (psp) {
	case POWER_SUPPLY_PROP_PRESENT:
		ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_BASIC_WIRELESS,
						   STRATEGY_STATUS_TYPE_ONLINE, &sample);
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = READ_ONCE(info->online);
		return 0;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		if (!myron && !nezha) {
			if (psp == POWER_SUPPLY_PROP_VOLTAGE_NOW)
				return strategy_class_fg_ops_get_voltage(&val->intval);
			return strategy_class_fg_ops_get_current(&val->intval);
		}
		if (nezha && !READ_ONCE(info->online))
			return -ENODATA;
		if (psp == POWER_SUPPLY_PROP_VOLTAGE_NOW)
			ret = platform_class_wireless_get_vout(WIRELESS_ROLE_MASTER, &sample);
		else
			ret = platform_class_wireless_get_iout(WIRELESS_ROLE_MASTER, &sample);
		if (!ret && sample < 0)
			return -ERANGE;
		scale = 1000; /* RX mV/mA to power_supply uV/uA */
		break;
	case POWER_SUPPLY_PROP_TEMP:
		if (!myron)
			return -ENODATA;
		ret = platform_class_wireless_get_temp(WIRELESS_ROLE_MASTER, &sample);
		scale = 10; /* Celsius to tenths of a degree */
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_MAX:
	case POWER_SUPPLY_PROP_CURRENT_MAX:
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX:
		return -ENODATA;
	default:
		return myron ? -EINVAL : -ENODATA;
	}

	if (ret)
		return myron ? -ENODATA : ret;
	if (check_mul_overflow(sample, scale, &sample))
		return -ERANGE;
	val->intval = sample;
	return 0;
}

static int wireless_psy_set_prop(struct power_supply *psy,
				 enum power_supply_property psp,
				 const union power_supply_propval *val)
{
	int rc = 0;
	struct wireless_psy_info *info = power_supply_get_drvdata(psy);

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		WRITE_ONCE(info->online, val->intval);
		break;
	default:
		mca_log_err("Set prop %d is not supported in wireless psy\n",
			    psp);
		rc = -EINVAL;
		break;
	}

	if (rc < 0) {
		mca_log_err("Couldn't set prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}

	return 0;
}

static int wireless_psy_prop_is_writeable(struct power_supply *psy,
					  enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		return 1;
	default:
		break;
	}

	return 0;
}

static struct power_supply_desc _wireless_psy_desc = {
	.name = "wireless",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = wireless_psy_props,
	.num_properties = ARRAY_SIZE(wireless_psy_props),
	.get_property = wireless_psy_get_prop,
	.set_property = wireless_psy_set_prop,
	.property_is_writeable = wireless_psy_prop_is_writeable,
};

/*
 * power_supply registers an enabled, tripless zone before the RX is ready.
 * SC96281 has no die temperature without power good. Park the zone between
 * sessions so thermal_core does not exhaust its error retries while idle.
 * Enabling it runs get_temp synchronously: never do this from the getter.
 * The MCA receiver's own overtemperature protection reads the IC directly.
 */
static void wireless_psy_sync_thermal(struct wireless_psy_info *info, bool online)
{
#if IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON) && defined(CONFIG_THERMAL)
	struct thermal_zone_device *tz = info->wireless_psy->tzd;
	int ret;

	if (IS_ERR_OR_NULL(tz))
		return;
	ret = online ? thermal_zone_device_enable(tz) : thermal_zone_device_disable(tz);
	if (ret)
		dev_warn_ratelimited(info->dev, "wireless thermal online=%d rc=%d\n",
				     online, ret);
#endif
}

void business_charger_update_wireless_psy(struct wireless_psy_info *info)
{
	struct power_supply *battery;

	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON))
		wireless_psy_sync_thermal(info, READ_ONCE(info->online));
	power_supply_changed(info->wireless_psy);
	battery = power_supply_get_by_name("battery");
	if (battery) {
		power_supply_changed(battery);
		power_supply_put(battery);
	}
}

static int charger_wireless_psy_init(struct wireless_psy_info *info)
{
	struct power_supply_config wireless_cfg = {};
	int rc = 0;

	wireless_cfg.drv_data = info;
	wireless_cfg.of_node = info->dev->of_node;
	info->wireless_psy = devm_power_supply_register(
		info->dev, &_wireless_psy_desc, &wireless_cfg);
	if (IS_ERR(info->wireless_psy)) {
		mca_log_err("Couldn't register wireless power supply\n");
		return PTR_ERR(info->wireless_psy);
	}
	info->wireless_psy_desc = &_wireless_psy_desc;
	/* The charger event thread samples actual presence on startup. */
	wireless_psy_sync_thermal(info, false);
	mca_log_err("wls psy success\n");

	return rc;
}

struct wireless_psy_info *business_charger_wireless_psy_init(struct device *dev)
{
	struct wireless_psy_info *info;
	int rc = 0;

	info = devm_kzalloc(dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return ERR_PTR(-ENOMEM);

	info->dev = dev;
	rc = charger_wireless_psy_init(info);
	if (rc < 0) {
		mca_log_err("Couldn't init wireless psy rc=%d\n", rc);
		return ERR_PTR(rc);
	}

	return info;
}
