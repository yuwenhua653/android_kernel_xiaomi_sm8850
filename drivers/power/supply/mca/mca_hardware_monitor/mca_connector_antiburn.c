// SPDX-License-Identifier: GPL-2.0
/*
 * mca_connector_antiburn.c
 *
 * connector antiburn driver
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
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/err.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>
#include <linux/ktime.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_parse_dts.h>
#include <mca/common/mca_sysfs.h>
#include <mca/common/mca_hwid.h>
#include <mca/common/mca_charge_mievent.h>
#include <mca/common/mca_charge_guard.h>
#include <mca/common/mca_workqueue.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/platform/platform_cp_class.h>
#include <mca/protocol/protocol_class.h>
#include <mca/protocol/protocol_pd_class.h>
#include <mca/strategy/strategy_class.h>
#include "inc/mca_connector_antiburn.h"

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_connector_antiburn"
#endif

#define CONNECTOR_ANTIBURN_WORK_INTERVAL_FAST 1000
#define CONNECTOR_ANTIBURN_WORK_INTERVAL_NORMAL 5000

#define CONNECTOR_ANTIBURN_TRIGGER_TEMP 65
#define CONNECTOR_ANTIBURN_RECHARGE_TEMP 55
#define CONNECTOR_ANTIBURN_TEMPERATURE_INCREASE_RATE 4
#define NTC_SCALE_TEMP 1000
#define COMBINED_SENSOR_BOARD_CONNECTOR_ANTIBURN_TRIGGER_TEMP 60
#define COMBINED_RATE_CONNECTOR_ANTIBURN_TRIGGER_TEMP 35
#define THERMAL_SENSOR_BOARD_TRIGGER_TEMP 50

#define VBUS_SENSE_DEFAULT_UV 6000000
#define VBUS_DISABLE_VOLT_UV 3600000
#define VBUS_UV_THRESHOLD 4100000
#define VBUS_DELAY_TIME 50
#define VBUS_SENSE_MAX_COUNT 5

static struct connector_antiburn *g_conn;
static DEFINE_MUTEX(connector_state_lock);
static int flag_restore;

static int connector_antiburn_blocked_locked(void)
{
	int blocked = 1;

	if (g_conn && !READ_ONCE(g_conn->sensor_fault) &&
	    !time_after(jiffies, READ_ONCE(g_conn->last_valid) +
		msecs_to_jiffies(CONNECTOR_ANTIBURN_WORK_INTERVAL_NORMAL +
				  CONNECTOR_ANTIBURN_WORK_INTERVAL_FAST))) {
		blocked = READ_ONCE(g_conn->triggered) ||
			max(READ_ONCE(g_conn->temperature[0]),
			    READ_ONCE(g_conn->temperature[1])) >= (int)g_conn->trigger_temp;
	}
	return blocked;
}

int connector_antiburn_is_triggered(void)
{
	int blocked;

	mutex_lock(&connector_state_lock);
	blocked = connector_antiburn_blocked_locked();
	mutex_unlock(&connector_state_lock);
	return blocked;
}
EXPORT_SYMBOL(connector_antiburn_is_triggered);

int connector_antiburn_check_sample(const struct myron_charge_temps *sample)
{
	int blocked;

	if (!sample)
		return -EINVAL;
	mutex_lock(&connector_state_lock);
	blocked = connector_antiburn_blocked_locked();
	if (!blocked)
		blocked = max(sample->connector, sample->connector2) /
			NTC_SCALE_TEMP >= (int)g_conn->trigger_temp;
	mutex_unlock(&connector_state_lock);
	return blocked ? -EAGAIN : 0;
}
EXPORT_SYMBOL_GPL(connector_antiburn_check_sample);

static void connector_temp_uevent(int temp)
{
	char event[MCA_EVENT_NOTIFY_SIZE] = { 0 };
	int len = 0;
	struct mca_event_notify_data event_data;

	mca_log_info("connector temp uevent notify\n");

	len = snprintf(event, MCA_EVENT_NOTIFY_SIZE,
		       "POWER_SUPPLY_CONNECTOR_TEMP=%d", temp);
	event_data.event = event;
	event_data.event_len = len;
	mca_event_report_uevent(&event_data);
}

static void adapter_reset_vsafe0V_uevent(int is_reset_vsafe0V)
{
	char event[MCA_EVENT_NOTIFY_SIZE] = { 0 };
	int len = 0;
	struct mca_event_notify_data event_data;

	mca_log_info("adapter vbus drop 0V notify\n");

	len = snprintf(event, MCA_EVENT_NOTIFY_SIZE,
		       "POWER_SUPPLY_ADAPTER_RESET_VSAFE0V=%d",
		       is_reset_vsafe0V);
	event_data.event = event;
	event_data.event_len = len;
	mca_event_report_uevent(&event_data);
}

static void connector_ntc_alarm_uevent(int ntc_alarm)
{
	char event[MCA_EVENT_NOTIFY_SIZE] = { 0 };
	int len = 0;
	struct mca_event_notify_data event_data;

	mca_log_info("ntc alarm notify\n");

	len = snprintf(event, MCA_EVENT_NOTIFY_SIZE,
		       "POWER_SUPPLY_NTC_ALARM=%d", ntc_alarm);
	event_data.event = event;
	event_data.event_len = len;
	mca_event_report_uevent(&event_data);
}

static int connector_antiburn_get_temperature(struct connector_antiburn *conn,
					      int index, int *temp)
{
	struct thermal_zone_device *tzd;
	int mc, ret;

	if (index < CONNECTOR_PROP_TEMP_1 || index >= CONNECTOR_PROP_TEMP_MAX || !temp)
		return -EINVAL;
	if (index == CONNECTOR_PROP_TEMP_2 && !conn->use_double_ntc)
		return -ENODEV;
	tzd = index == CONNECTOR_PROP_TEMP_1 ? conn->tzd_conn : conn->tzd_conn2;
	if (IS_ERR_OR_NULL(tzd))
		return -ENODEV;
	ret = thermal_zone_get_temp(tzd, &mc);
	if (ret)
		return ret;
	*temp = mc / NTC_SCALE_TEMP;
	return 0;
}

static int
connector_antiburn_get_temp_increase_rate(struct connector_antiburn *conn)
{
	static ktime_t last_time;
	static int last_connector_temp[CONNECTOR_PROP_TEMP_MAX];
	static bool first_boot_flag;
	ktime_t current_time, time_gap;
	int temp_gap, i;

	if (!first_boot_flag) {
		last_time = ktime_get();
		for (i = 0; i < CONNECTOR_PROP_TEMP_MAX; i++) {
			last_connector_temp[i] = conn->temperature[i];
			conn->temp_increase_rate[i] = 0;
		}
		first_boot_flag = true;
	}

	current_time = ktime_get();
	time_gap = ktime_to_ms(ktime_sub(current_time, last_time));
	if (time_gap < 1) {
		mca_log_err(
			"timestamp is error, time_gap is %lld, current time is %lld, last time is %lld\n",
			time_gap, current_time, last_time);
		return -1;
	}

	for (i = 0; i < CONNECTOR_PROP_TEMP_MAX; i++) {
		temp_gap = conn->temperature[i] - last_connector_temp[i];
		conn->temp_increase_rate[i] = temp_gap * 1000 / time_gap;
		last_connector_temp[i] = conn->temperature[i];
		if (conn->temp_increase_rate[i] >
			    conn->max_temp_increase_rate &&
		    flag_restore) {
			conn->temp_increase_rate[i] = 0;
			flag_restore = 0;
			mca_log_info(
				"temp_gap is %d, current temp is %d, last temp is %d, temp increase rate is %d, index is %d\n",
				temp_gap, conn->temperature[i],
				conn->temperature[i],
				conn->temp_increase_rate[i], i);
		}
	}

	last_time = current_time;
	return 0;
}

static void
connector_antiburn_ensure_vbus_sense5V(struct connector_antiburn *conn)
{
	int i;
	int bus_volt = 0;
	int real_type = XM_CHARGER_TYPE_UNKNOW;
	unsigned int data;

	for (i = 0; i < VBUS_SENSE_MAX_COUNT; i++) {
		protocol_class_get_adapter_type(ADAPTER_PROTOCOL_PD,
						&real_type);
		mca_log_err("real_type is %d, bus_volt is %d\n", real_type,
			    bus_volt);
		switch (real_type) {
		case XM_CHARGER_TYPE_HVDCP2:
		case XM_CHARGER_TYPE_HVDCP3:
		case XM_CHARGER_TYPE_HVDCP3_B:
		case XM_CHARGER_TYPE_HVDCP3P5:
			platform_class_buckchg_ops_get_bus_volt(
				MAIN_BUCK_CHARGER, &bus_volt);
			if (bus_volt < VBUS_SENSE_DEFAULT_UV)
				return;
			msleep(200);
			break;
		case XM_CHARGER_TYPE_PD:
		case XM_CHARGER_TYPE_PD_VERIFY:
		case XM_CHARGER_TYPE_PPS:
			protocol_class_pd_request_vdm_cmd(
				TYPEC_PORT_0, USBPD_UVDM_RESET_VSAFE0V, &data,
				0);
			msleep(200);
			platform_class_buckchg_ops_get_bus_volt(
				MAIN_BUCK_CHARGER, &bus_volt);
			if (bus_volt < VBUS_SENSE_DEFAULT_UV) {
				if (bus_volt < VBUS_DISABLE_VOLT_UV) {
					conn->is_reset_vsafe0V = 1;
					adapter_reset_vsafe0V_uevent(
						conn->is_reset_vsafe0V);
				}
				return;
			}
			break;
		default:
			return;
		}
	}
}

static void connector_antiburn_check_status(struct connector_antiburn *conn)
{
	int connector_temp;
	int temp_increase_rate;
	int bus_volt = 0;
	int real_type = XM_CHARGER_TYPE_UNKNOW;
	unsigned int data;

	connector_temp = max(conn->temperature[0], conn->temperature[1]);
	/* rate of whichever sensor is currently the hotter one */
	temp_increase_rate = (conn->temperature[0] < conn->temperature[1]) ?
				     conn->temp_increase_rate[1] :
				     conn->temp_increase_rate[0];

	protocol_class_pd_get_otg_plugin_status(TYPEC_PORT_0,
						&conn->otg_plugin_status);
	platform_class_buckchg_ops_get_online(MAIN_BUCK_CHARGER,
					      &conn->usb_online);
	protocol_class_pd_get_cid_status(TYPEC_PORT_0, &conn->cid_status);

	mca_log_info(
		"connector_temp:%d triggered:%d, cid_status:%d, otg_plugin_status: %d, usb_online:%d\n",
		connector_temp, conn->triggered, conn->cid_status,
		conn->otg_plugin_status, conn->usb_online);

	if ((connector_temp >= conn->trigger_temp ||
	     (connector_temp >= conn->comb_sensorboard_con_trigger_temp &&
	      conn->thermal_board_temp <= conn->max_thermal_board_temp) ||
	     (connector_temp >= conn->comb_rate_conn_trigger_temp &&
	      temp_increase_rate >= conn->max_temp_increase_rate)) &&
	    !conn->triggered && !conn->disable_antiburn &&
	    (conn->cid_status || conn->usb_online)) {
		mca_log_err(
			"triggering antiburn conn->usb_online is %d, conn->otg_plugin_status is %d\n",
			conn->usb_online, conn->otg_plugin_status);
		mca_log_err(
			"usb_online: %d, otg_plugin_status: %d, conn_therm: %d/%d, temp_increase_rate: %d, thermal_board_temp: %d\n",
			conn->usb_online, conn->otg_plugin_status,
			conn->temperature[0], conn->temperature[1],
			temp_increase_rate, conn->thermal_board_temp);
		conn->triggered = 1;
		conn->ntc_alarm = 1;
		connector_temp_uevent(connector_temp * 10);
		connector_ntc_alarm_uevent(conn->ntc_alarm);

		protocol_class_get_adapter_type(ADAPTER_PROTOCOL_PD,
						&real_type);
		if (real_type == XM_CHARGER_TYPE_PD ||
		    real_type == XM_CHARGER_TYPE_PD_VERIFY ||
		    real_type == XM_CHARGER_TYPE_PPS) {
			protocol_class_pd_request_vdm_cmd(
				TYPEC_PORT_0, USBPD_UVDM_RESET_VSAFE0V, &data,
				0);
			msleep(VBUS_DELAY_TIME);
			mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
					       MCA_EVENT_CONN_ANTIBURN_CHANGE,
					       NULL);
			mca_charge_mievent_report(
				CHARGE_DFX_ANTI_BURN_TRIGGERED, &connector_temp,
				1);
			msleep(200);
			connector_antiburn_ensure_vbus_sense5V(conn);
			platform_class_buckchg_ops_get_bus_volt(
				MAIN_BUCK_CHARGER, &bus_volt);
			if (bus_volt < VBUS_DISABLE_VOLT_UV) {
				conn->is_reset_vsafe0V = 1;
				adapter_reset_vsafe0V_uevent(
					conn->is_reset_vsafe0V);
			}
		} else {
			mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
					       MCA_EVENT_CONN_ANTIBURN_CHANGE,
					       NULL);
			mca_charge_mievent_report(
				CHARGE_DFX_ANTI_BURN_TRIGGERED, &connector_temp,
				1);
			msleep(200);
			connector_antiburn_ensure_vbus_sense5V(conn);
		}

		if (conn->otg_plugin_status)
			platform_class_buckchg_ops_set_boost_enable(
				MAIN_BUCK_CHARGER,
				(conn->en_src << 16) |
					(conn->otg_boost_src << 8));

		if (conn->support_hw_antiburn) {
			gpiod_direction_output_raw(
				gpio_to_desc(conn->mos_ctrl_gpio), 1);
			mca_log_err("triggering hw anti burn\n");
			msleep(VBUS_DELAY_TIME);
			platform_class_buckchg_ops_get_bus_volt(
				MAIN_BUCK_CHARGER, &bus_volt);
			if (bus_volt >= VBUS_UV_THRESHOLD)
				mca_charge_mievent_report(
					CHARGE_DFX_ANTIBURN_ERR, NULL, 0);
		}
	} else if (connector_temp < conn->recharge_temp &&
		   temp_increase_rate < conn->max_temp_increase_rate &&
		   conn->triggered && !conn->otg_plugin_status &&
		   !conn->cid_status) {
		conn->triggered = 0;
		conn->is_reset_vsafe0V = 0;
		mca_log_err(
			"recovery antiburn conn->usb_online is %d, conn->otg_plugin_status is %d, conn->cid_status is %d\n",
			conn->usb_online, conn->otg_plugin_status,
			conn->cid_status);
		connector_temp_uevent(connector_temp * 10);
		adapter_reset_vsafe0V_uevent(conn->is_reset_vsafe0V);
		if (conn->support_hw_antiburn) {
			gpiod_direction_output_raw(
				gpio_to_desc(conn->mos_ctrl_gpio), 0);
			mca_log_err("close hw anti burn\n");
		}
		mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
				       MCA_EVENT_CONN_ANTIBURN_CHANGE, NULL);
		mca_charge_mievent_set_state(MIEVENT_STATE_END,
					     CHARGE_DFX_ANTI_BURN_TRIGGERED);
	}

	if (conn->ntc_alarm == 1 && conn->cid_status == 0) {
		conn->ntc_alarm = 0;
		connector_temp_uevent(connector_temp * 10);
		connector_ntc_alarm_uevent(conn->ntc_alarm);
	}

	if (conn->otg_plugin_status || conn->usb_online == 1)
		conn->monitor_interval = CONNECTOR_ANTIBURN_WORK_INTERVAL_FAST;
	else
		conn->monitor_interval =
			CONNECTOR_ANTIBURN_WORK_INTERVAL_NORMAL;
}

static void connector_antiburn_monitor_workfunc(struct work_struct *work)
{
	struct connector_antiburn *conn = container_of(
		work, struct connector_antiburn, monitor_work.work);
	struct myron_charge_temps sample;
	int ret;
	bool was_fault = READ_ONCE(conn->sensor_fault);

	ret = myron_adc5_get_protection_temps(&sample);
	if (ret) {
		WRITE_ONCE(conn->sensor_fault, true);
		/* Sensor loss is a protection fault, never a cached normal value. */
		platform_class_buckchg_ops_set_chg(MAIN_BUCK_CHARGER, false);
		platform_class_cp_set_charging_enable(CP_ROLE_MASTER, false);
		if (!was_fault)
			mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
				MCA_EVENT_CONN_ANTIBURN_CHANGE, NULL);
		goto again;
	}
	WRITE_ONCE(conn->temperature[0], sample.connector / NTC_SCALE_TEMP);
	WRITE_ONCE(conn->temperature[1], sample.connector2 / NTC_SCALE_TEMP);
	if (was_fault)
		flag_restore = 1;
	connector_antiburn_get_temp_increase_rate(conn);
	connector_antiburn_check_status(conn);
	WRITE_ONCE(conn->last_valid, jiffies);
	WRITE_ONCE(conn->sensor_fault, false);
	if (was_fault)
		mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO,
			MCA_EVENT_CONN_ANTIBURN_CHANGE, NULL);

again:
	if (!READ_ONCE(conn->stopping))
		mca_queue_delayed_work(&conn->monitor_work,
				       msecs_to_jiffies(conn->monitor_interval));
}

static int
connector_antiburn_mos_ctrl_gpio_init(struct connector_antiburn *conn)
{
	int ret;

	conn->mos_ctrl_gpio =
		of_get_named_gpio(conn->dev->of_node, "mos-ctrl-gpio", 0);
	if (conn->mos_ctrl_gpio < 0) {
		mca_log_err("failed to parse mos ctrl gpio\n");
		return conn->mos_ctrl_gpio;
	}

	ret = devm_gpio_request_one(conn->dev, conn->mos_ctrl_gpio,
				    GPIOF_OUT_INIT_LOW, "mos-ctrl-gpio");
	if (ret) {
		mca_log_err(
			"unable to request antiburn mos ctrl gpio ret is %d\n",
			ret);
		return ret;
	}

	return 0;
}

static int connector_antiburn_gpio_init(struct connector_antiburn *conn)
{
	mca_log_info("Hw antiburn init gpio\n");

	if (!conn->support_hw_antiburn) {
		mca_log_info("No gpio config\n");
		return 0;
	}

	return connector_antiburn_mos_ctrl_gpio_init(conn);
}

static void connector_antiburn_parse_dt(struct connector_antiburn *conn)
{
	struct device_node *np = conn->dev->of_node;

	mca_parse_dts_u32(np, "trigger_temp", &conn->trigger_temp,
			  CONNECTOR_ANTIBURN_TRIGGER_TEMP);
	mca_parse_dts_u32(np, "recharge_temp", &conn->recharge_temp,
			  CONNECTOR_ANTIBURN_RECHARGE_TEMP);
	mca_parse_dts_u32(np, "support_soft_antiburn",
			  &conn->support_soft_antiburn, 1);
	mca_parse_dts_u32(np, "support_hw_antiburn", &conn->support_hw_antiburn,
			  1);
	mca_parse_dts_u32(np, "use_double_ntc", &conn->use_double_ntc, 0);
	mca_parse_dts_u32(np, "antiburn_otg_detect", &conn->otg_detect_en, 1);
	mca_parse_dts_u32(np, "monitor_interval", &conn->monitor_interval,
			  CONNECTOR_ANTIBURN_WORK_INTERVAL_FAST);
	mca_parse_dts_u32(np, "max_temp_increase_rate",
			  &conn->max_temp_increase_rate,
			  CONNECTOR_ANTIBURN_TEMPERATURE_INCREASE_RATE);
	mca_parse_dts_string(np, "thermal-zone-name", &conn->thermal_zone_name);
	mca_parse_dts_string(np, "thermal-zone-name2",
			     &conn->thermal_zone_name2);
	mca_parse_dts_u32(
		np, "comb_sensorboard_con_trigger_temp",
		&conn->comb_sensorboard_con_trigger_temp,
		COMBINED_SENSOR_BOARD_CONNECTOR_ANTIBURN_TRIGGER_TEMP);
	mca_parse_dts_u32(np, "comb_rate_conn_trigger_temp",
			  &conn->comb_rate_conn_trigger_temp,
			  COMBINED_RATE_CONNECTOR_ANTIBURN_TRIGGER_TEMP);
	mca_parse_dts_u32(np, "max_thermal_board_temp",
			  &conn->max_thermal_board_temp,
			  THERMAL_SENSOR_BOARD_TRIGGER_TEMP);
	mca_parse_dts_u32(np, "otg_boost_src", &conn->otg_boost_src,
			  EXTERNAL_BOOST);
	mca_parse_dts_u32(np, "en_src", &conn->en_src, OTG_EN_BOOST);
	conn->support_base_flip =
		of_property_read_bool(np, "support-base-flip");
}

static ssize_t antiburn_sysfs_show(struct device *dev,
				   struct device_attribute *attr, char *buf);
static ssize_t antiburn_sysfs_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count);

struct mca_sysfs_attr_info antiburn_sysfs_field_tbl[] = {
	mca_sysfs_attr_rw(antiburn_sysfs, 0664, CONNECTOR_PROP_TEMP_1,
			  connector_temp_1),
	mca_sysfs_attr_rw(antiburn_sysfs, 0664, CONNECTOR_PROP_TEMP_2,
			  connector_temp_2),
	mca_sysfs_attr_rw(antiburn_sysfs, 0664, CONNECTOR_PROP_RESET_VSAFE0V,
			  reset_vsafe0V),
	mca_sysfs_attr_rw(antiburn_sysfs, 0664, CONNECTOR_PROP_NTC_ALARM,
			  ntc_alarm),
	mca_sysfs_attr_rw(antiburn_sysfs, 0664, CONNECTOR_PROP_MOS_CTRL,
			  mos_ctrl),
};

#define ANTIBURN_SYSFS_ATTRS_SIZE ARRAY_SIZE(antiburn_sysfs_field_tbl)

static struct attribute *antiburn_sysfs_attrs[ANTIBURN_SYSFS_ATTRS_SIZE + 1];

static const struct attribute_group antiburn_sysfs_attr_group = {
	.attrs = antiburn_sysfs_attrs,
};

static ssize_t antiburn_sysfs_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct mca_sysfs_attr_info *attr_info;
	ssize_t count = 0;
	struct connector_antiburn *conn = dev_get_drvdata(dev);
	int temp;

	attr_info = mca_sysfs_lookup_attr(attr->attr.name,
					  antiburn_sysfs_field_tbl,
					  ANTIBURN_SYSFS_ATTRS_SIZE);
	if (!attr_info)
		return -1;

	if (!conn) {
		mca_log_err("%s dev_driverdata is null\n", __func__);
		return -1;
	}
	switch (attr_info->sysfs_attr_name) {
	case CONNECTOR_PROP_TEMP_1:
	case CONNECTOR_PROP_TEMP_2:
		count = connector_antiburn_get_temperature(conn, attr_info->sysfs_attr_name, &temp);
		if (count < 0)
			return count;
		count = scnprintf(buf, PAGE_SIZE, "%d\n", temp * 10);
		break;
	case CONNECTOR_PROP_RESET_VSAFE0V:
		temp = conn->is_reset_vsafe0V;
		count = scnprintf(buf, PAGE_SIZE, "%d\n", temp);
		break;
	case CONNECTOR_PROP_NTC_ALARM:
		temp = conn->ntc_alarm;
		count = scnprintf(buf, PAGE_SIZE, "%d\n", temp);
		break;
	case CONNECTOR_PROP_MOS_CTRL:
		if (!conn->support_hw_antiburn) {
			mca_log_err("not support_hw_antiburn\n");
			return 0;
		}
		temp = gpiod_get_raw_value(gpio_to_desc(conn->mos_ctrl_gpio));
		mca_log_err("show mos_ctrl:%d\n", temp);
		count = scnprintf(buf, PAGE_SIZE, "%d\n", temp);
		break;
	default:
		break;
	}
	return count;
}

static ssize_t antiburn_sysfs_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	/* Sensor substitution and direct protection GPIO control are not
	 * part of the native charging qualification interface. */
	return -EOPNOTSUPP;
}

static int antiburn_sysfs_create_group(struct device *dev)
{
	mca_sysfs_init_attrs(antiburn_sysfs_attrs, antiburn_sysfs_field_tbl,
			     ANTIBURN_SYSFS_ATTRS_SIZE);
	return mca_sysfs_create_link_group(SYSFS_DEV_5, "connector", dev,
					   &antiburn_sysfs_attr_group);
}

static int connector_antiburn_thermal_notifier_event(struct notifier_block *nb,
						     unsigned long chg_event,
						     void *val)
{
	struct connector_antiburn *conn =
		container_of(nb, struct connector_antiburn, thermal_board_nb);

	switch (chg_event) {
	case MCA_EVENT_THERMAL_BOARD_TEMP_CHANGE:
		conn->thermal_board_temp = *(int *)val / NTC_SCALE_TEMP;
		mca_log_info("get thermal_board_temp: %d\n",
			     conn->thermal_board_temp);
		break;
	default:
		mca_log_info(
			"not supported thermal board notifier event: %lu\n",
			chg_event);
		break;
	}
	return NOTIFY_DONE;
}

static int connector_antiburn_debug_notifier_cb(struct notifier_block *nb,
						unsigned long chg_event,
						void *val)
{
	switch (chg_event) {
	case MCA_EVENT_DEBUG_CTRL_DOUBLE85:
	case MCA_EVENT_DEBUG_CTRL_REMOVE_TEMP_LIMIT:
	case MCA_EVENT_DEBUG_CTRL_MEMORY_TEST:
		mca_log_info("ignoring debug temperature-limit override %lu\n", chg_event);
		break;
	default:
		break;
	}
	return NOTIFY_DONE;
}

static int connector_antiburn_dump_log_head(void *data, char *buf, int size)
{
	return snprintf(buf, size, "port_temp port_temp1 shell_temp ");
}

static int connector_antiburn_dump_log_context(void *data, char *buf, int size)
{
	struct connector_antiburn *conn = (struct connector_antiburn *)data;
	int temp1;
	int temp2 = -1;

	if (!data)
		return snprintf(buf, size, "%-10d%-11d%-11d", -1, -1, -1);

	if (connector_antiburn_get_temperature(conn, CONNECTOR_PROP_TEMP_1, &temp1))
		temp1 = -1;
	if (conn->use_double_ntc)
		if (connector_antiburn_get_temperature(conn, CONNECTOR_PROP_TEMP_2, &temp2))
			temp2 = -1;

	return snprintf(buf, size, "%-10d%-11d%-11d", temp1, temp2,
			conn->thermal_board_temp);
}

static struct mca_log_charge_log_ops __maybe_unused g_connector_antiburn_log_ops = {
	.dump_log_head = connector_antiburn_dump_log_head,
	.dump_log_context = connector_antiburn_dump_log_context,
};

static int connector_antiburn_probe(struct platform_device *pdev)
{
	struct connector_antiburn *conn;
	static int probe_cnt;
	const struct mca_hwid *hwid = mca_get_hwid_info();
	int ret = 0;

	mca_log_info("probe_cnt = %d\n", ++probe_cnt);

	if (hwid == NULL)
		return -ENOMEM;

	if (hwid->platform_version == 1 && hwid->major_version == 0 &&
	    hwid->minor_version == 1) {
		mca_log_err("Do not support antiburn in %s P%d.%d\n",
			    hwid->product_name, hwid->major_version,
			    hwid->minor_version);
		return 0;
	}

	if (mca_charge_require_thermal())
		return -EPROBE_DEFER;

	conn = devm_kzalloc(&pdev->dev, sizeof(*conn), GFP_KERNEL);
	if (!conn) {
		mca_log_err("out of memory\n");
		return -ENOMEM;
	}
	conn->dev = &pdev->dev;
	conn->mos_ctrl_gpio = -EINVAL;
	conn->sensor_fault = true;
	platform_set_drvdata(pdev, conn);

	connector_antiburn_parse_dt(conn);
	if (!conn->use_double_ntc || !conn->thermal_zone_name ||
	    !conn->thermal_zone_name2 ||
	    strcmp(conn->thermal_zone_name, "conn_therm") ||
	    strcmp(conn->thermal_zone_name2, "conn_therm2"))
		goto err;

	if (hwid->platform_version == 1 &&
	    (hwid->major_version == 0 ||
	     (hwid->major_version == 1 && hwid->minor_version == 0))) {
		conn->otg_boost_src = EXTERNAL_BOOST;
		mca_log_err("start to use external boost in O2\n");
	}

	conn->tzd_conn = thermal_zone_get_zone_by_name(conn->thermal_zone_name);
	if (IS_ERR(conn->tzd_conn)) {
		mca_log_err("thermal zone get conn_therm failed\n");
		goto err;
	}
	if (conn->use_double_ntc) {
		conn->tzd_conn2 =
			thermal_zone_get_zone_by_name(conn->thermal_zone_name2);
		if (IS_ERR(conn->tzd_conn2)) {
			mca_log_err("thermal zone get conn_therm2 failed\n");
			goto err;
		}
	}
	ret = connector_antiburn_gpio_init(conn);
	if (ret) {
		mca_log_err("connector_antiburn_gpio_init failed, err is %d\n",
			    ret);
		goto err;
	}

	conn->thermal_board_nb.notifier_call =
		connector_antiburn_thermal_notifier_event;
	ret = mca_event_block_notify_register(MCA_EVENT_TYPE_THERMAL_TEMP,
					&conn->thermal_board_nb);
	if (ret)
		goto err;
	conn->debug_nb.notifier_call = connector_antiburn_debug_notifier_cb;
	ret = mca_event_block_notify_register(MCA_EVENT_TYPE_SUBPMIC_INFO,
					&conn->debug_nb);
	if (ret) {
		mca_event_block_notify_unregister(MCA_EVENT_TYPE_THERMAL_TEMP,
						 &conn->thermal_board_nb);
		goto err;
	}

	INIT_DELAYED_WORK(&conn->monitor_work,
			  connector_antiburn_monitor_workfunc);
	conn->triggered = 0;
	mutex_lock(&connector_state_lock);
	g_conn = conn;
	mutex_unlock(&connector_state_lock);
	conn->disable_antiburn = 0;
	/* The legacy log registry has no draining unregister contract. */
	conn->sysfs_created = !antiburn_sysfs_create_group(conn->dev);
	mca_queue_delayed_work(&conn->monitor_work,
			       msecs_to_jiffies(conn->monitor_interval));
	mca_log_err("probe OK\n");
	return 0;
err:
	platform_set_drvdata(pdev, NULL);
	return -EPROBE_DEFER;
}

static const struct of_device_id match_table[] = {
	{ .compatible = "xiaomi,connector_antiburn" },
	{},
};

static void connector_antiburn_remove(struct platform_device *pdev)
{
	struct connector_antiburn *conn = platform_get_drvdata(pdev);

	if (!conn)
		return;
	mutex_lock(&connector_state_lock);
	if (g_conn == conn)
		g_conn = NULL;
	WRITE_ONCE(conn->stopping, true);
	mutex_unlock(&connector_state_lock);
	cancel_delayed_work_sync(&conn->monitor_work);
	if (conn->sysfs_created)
		mca_sysfs_remove_link_group(SYSFS_DEV_5, "connector", conn->dev,
					   &antiburn_sysfs_attr_group);
	mca_event_block_notify_unregister(MCA_EVENT_TYPE_SUBPMIC_INFO, &conn->debug_nb);

	mca_event_block_notify_unregister(MCA_EVENT_TYPE_THERMAL_TEMP,
					  &conn->thermal_board_nb);
	platform_set_drvdata(pdev, NULL);
	return;
}

static void connector_antiburn_shutdown(struct platform_device *pdev)
{
}

static struct platform_driver connector_antiburn_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "connector_antiburn",
		.of_match_table = match_table,
		.suppress_bind_attrs = true,
	},
	.probe = connector_antiburn_probe,
	.remove = connector_antiburn_remove,
	.shutdown = connector_antiburn_shutdown,
};

static int __init connector_antiburn_init(void)
{
	return platform_driver_register(&connector_antiburn_driver);
}
module_init(connector_antiburn_init);

static void __exit connector_antiburn_exit(void)
{
	platform_driver_unregister(&connector_antiburn_driver);
}
module_exit(connector_antiburn_exit);

MODULE_DESCRIPTION("Connector antiburn");
MODULE_AUTHOR("muxinyi1@xiaomi.com");
MODULE_LICENSE("GPL v2");
