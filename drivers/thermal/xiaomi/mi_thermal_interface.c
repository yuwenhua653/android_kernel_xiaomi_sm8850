// SPDX-License-Identifier: GPL-2.0-only
/*
 * Publish Myron's calibrated board temperature to MCA and the thermal HAL.
 * The scalar ABI is documented in android/myron-native/thermal-board-bridge.md.
 * Publish panel transitions and validated Power HAL requests to mi_thermald.
 */
#include <linux/device.h>
#include <linux/err.h>
#include <linux/kstrtox.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/sched.h>
#include <linux/pid.h>
#include <linux/ratelimit.h>
#include <linux/slab.h>
#include <linux/thermal.h>
#include <linux/jiffies.h>
#include <linux/workqueue.h>

#include <mca/common/mca_event.h>
#include <mca/smartchg/smart_chg_class.h>

#include "mi_thermal_screen.h"

struct mi_board_thermal {
	struct mutex lock;
	struct thermal_zone_device *zone;
	const char *sensor_name;
	int temperature;
	bool valid;
	bool started;
};

static struct mi_board_thermal board_thermal;
static struct device *thermal_message;

/* The Android skin sensor must not report a fabricated value before the first write. */
static int mi_board_get_temp(struct thermal_zone_device *zone, int *temp)
{
	struct mi_board_thermal *board = thermal_zone_device_priv(zone);

	/* No polling until a sample arrives. Sysfs converts this to -ENODATA. */
	mutex_lock(&board->lock);
	*temp = board->valid && board->temperature > THERMAL_TEMP_INVALID ?
		board->temperature : THERMAL_TEMP_INVALID;
	mutex_unlock(&board->lock);
	return 0;
}

static const struct thermal_zone_device_ops mi_board_ops = {
	.get_temp = mi_board_get_temp,
};

static ssize_t board_sensor_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct mi_board_thermal *board = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", board->sensor_name);
}
static DEVICE_ATTR_RO(board_sensor);

static ssize_t board_sensor_temp_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	struct mi_board_thermal *board = dev_get_drvdata(dev);
	ssize_t ret;

	mutex_lock(&board->lock);
	ret = board->valid ? sysfs_emit(buf, "%d\n", board->temperature) :
			     -ENODATA;
	mutex_unlock(&board->lock);
	return ret;
}

static ssize_t board_sensor_temp_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct mi_board_thermal *board = dev_get_drvdata(dev);
	bool first, changed;
	int temperature, ret;

	/* Preserve signed milli-Celsius, without scaling or fabricating a sample. */
	ret = kstrtoint(buf, 10, &temperature);
	if (ret)
		return ret;

	/* Serialize updates and their blocking notifications in the same order. */
	mutex_lock(&board->lock);
	first = !board->started && temperature > THERMAL_TEMP_INVALID;
	if (first)
		board->started = true;
	changed = first || board->temperature != temperature;
	board->temperature = temperature;
	board->valid = true;
	mca_event_block_notify(MCA_EVENT_TYPE_THERMAL_TEMP,
			       MCA_EVENT_THERMAL_BOARD_TEMP_CHANGE, &temperature);
	mutex_unlock(&board->lock);

	/* Thermal core calls get_temp synchronously. Never hold board->lock here. */
	if (board->zone && changed && temperature > THERMAL_TEMP_INVALID) {
		if (first)
			thermal_zone_device_enable(board->zone);
		else
			thermal_zone_device_update(board->zone, THERMAL_EVENT_UNSPECIFIED);
	}
	return count;
}
static DEVICE_ATTR_RW(board_sensor_temp);

/* Values shared by the Myron Power HAL and MCA smart_chg_scene_type. */
static DEFINE_MUTEX(mi_scene_lock);
static int mi_scene;
/*
 * Power HAL remains the only source of camera and game scenes, and the
 * only input to MCA. Context can only replace NORMAL for mi_thermald.
 * An optional system observer refreshes a nonzero context every 40 s.
 * Never leave a stale override behind if the observer dies or is removed.
 */
#define MI_CONTEXT_TTL (90 * HZ)
static int mi_power_scene;
static int mi_context_scene;
static unsigned long mi_context_deadline;
static unsigned int mi_scene_seq;
static bool mi_scene_read_pending;

static bool mi_update_context_locked(int context)
{
	int next = mi_power_scene ? mi_power_scene : context;

	mi_context_scene = context;
	if (next == mi_scene)
		return false;
	mi_scene = next;
	mi_scene_seq++;
	mi_scene_read_pending = true;
	return true;
}

static void mi_context_expire(struct work_struct *work)
{
	unsigned long now;
	bool notify = false;

	mutex_lock(&mi_scene_lock);
	now = jiffies;
	if (mi_context_scene) {
		/* A refresh may have arrived while this callback waited. */
		if (time_before(now, mi_context_deadline))
			mod_delayed_work(system_wq, to_delayed_work(work),
					 mi_context_deadline - now);
		else
			notify = mi_update_context_locked(0);
	}
	mutex_unlock(&mi_scene_lock);
	if (notify)
		sysfs_notify(&thermal_message->kobj, NULL, "sconfig");
}
static DECLARE_DELAYED_WORK(mi_context_work, mi_context_expire);

static ssize_t context_scene_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	bool notify;
	int context;

	if (!count || memchr(buf, '\0', count) || kstrtoint(buf, 10, &context))
		return -EINVAL;
	/* Phone, navigation, video and video chat. Never accept test,
	 * redirect, charging or performance profiles from this observer.
	 */
	if (context != 0 && context != 5 && context != 10 &&
	    context != 11 && context != 14)
		return -EINVAL;

	mutex_lock(&mi_scene_lock);
	notify = mi_update_context_locked(context);
	if (context) {
		mi_context_deadline = jiffies + MI_CONTEXT_TTL;
		mod_delayed_work(system_wq, &mi_context_work, MI_CONTEXT_TTL);
	} else {
		cancel_delayed_work(&mi_context_work);
	}
	mutex_unlock(&mi_scene_lock);
	/* VFS notifies context_scene; the daemon watches sconfig instead. */
	if (notify)
		sysfs_notify(&dev->kobj, NULL, "sconfig");
	return count;
}
static DEVICE_ATTR_WO(context_scene);

static ssize_t sconfig_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	int scene;

	mutex_lock(&mi_scene_lock);
	scene = mi_scene;
	if (mi_scene_read_pending) {
		/* Correlate with pidof mi_thermald. A read is not a policy ACK. */
		dev_info_ratelimited(dev, "myron_scene read seq=%u value=%d pid=%d\n",
				     mi_scene_seq, scene, task_tgid_nr(current));
		mi_scene_read_pending = false;
	}
	mutex_unlock(&mi_scene_lock);
	return sysfs_emit(buf, "%d\n", scene);
}

static ssize_t sconfig_store(struct device *dev,
			     struct device_attribute *attr,
			     const char *buf, size_t count)
{
	int scene, mca = -ENODEV;

	/* Never forward arbitrary profile IDs or MCA's test/redirect range. */
	if (!count || memchr(buf, '\0', count) || kstrtoint(buf, 10, &scene))
		return -EINVAL;
	if (scene != 0 && scene != 15 && scene != 19)
		return -EINVAL;

	mutex_lock(&mi_scene_lock);
	if (mi_power_scene != scene) {
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_WIRED_STRATEGIES)
		mca_smartchg_set_scene(scene);
#endif
		mi_power_scene = scene;
	}
	mi_scene = mi_power_scene ? mi_power_scene : mi_context_scene;
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_WIRED_STRATEGIES)
	mca = mca_smartchg_get_scene();
#endif
	mi_scene_seq++;
	mi_scene_read_pending = true;
	dev_info_ratelimited(dev, "myron_scene request seq=%u value=%d mca=%d pid=%d\n",
			     mi_scene_seq, mi_scene, mca, task_tgid_nr(current));
	mutex_unlock(&mi_scene_lock);
	/* The VFS write already delivers IN_MODIFY to mi_thermald. */
	return count;
}
static DEVICE_ATTR(sconfig, 0664, sconfig_show, sconfig_store);

static struct attribute *mi_board_thermal_attrs[] = {
	&dev_attr_sconfig.attr,
	&dev_attr_context_scene.attr,
	&dev_attr_screen_state.attr,
	&dev_attr_board_sensor.attr,
	&dev_attr_board_sensor_temp.attr,
	NULL,
};
ATTRIBUTE_GROUPS(mi_board_thermal);

static int __init mi_board_thermal_init(void)
{
	struct device_node *node;
	const char *name;
	int ret;

	/* Enabled only by Myron's native fragment; the node supplies the label. */
	node = of_find_node_by_path("/soc/thermal-message");
	if (!node)
		return -ENODEV;
	if (!of_device_is_available(node)) {
		of_node_put(node);
		return -ENODEV;
	}
	ret = of_property_read_string(node, "board-sensor", &name);
	if (!ret && !*name)
		ret = -EINVAL;
	if (!ret) {
		board_thermal.sensor_name = kstrdup(name, GFP_KERNEL);
		if (!board_thermal.sensor_name)
			ret = -ENOMEM;
	}
	of_node_put(node);
	if (ret)
		return ret;

	mutex_init(&board_thermal.lock);
	/* Leave the existing MCA publisher usable if zone registration fails. */
	board_thermal.zone = thermal_tripless_zone_device_register("mi-board-skin",
						&board_thermal, &mi_board_ops, NULL);
	if (IS_ERR(board_thermal.zone)) {
		pr_warn("Myron skin zone unavailable: %pe\n", board_thermal.zone);
		board_thermal.zone = NULL;
	}
	thermal_message = thermal_auxiliary_device_create("thermal_message",
							 &board_thermal,
							 mi_board_thermal_groups);
	if (IS_ERR(thermal_message)) {
		ret = PTR_ERR(thermal_message);
		if (board_thermal.zone)
			thermal_zone_device_unregister(board_thermal.zone);
		kfree(board_thermal.sensor_name);
		return ret;
	}
	mi_screen_start(thermal_message);
	return 0;
}

static void __exit mi_board_thermal_exit(void)
{
	/* Removing sysfs drains active show/store calls before freeing their data. */
	/* Drain context writers before cancelling work that can rearm itself. */
	device_remove_file(thermal_message, &dev_attr_context_scene);
	cancel_delayed_work_sync(&mi_context_work);
	mi_screen_stop();
	device_unregister(thermal_message);
	if (board_thermal.zone)
		thermal_zone_device_unregister(board_thermal.zone);
	kfree(board_thermal.sensor_name);
}
module_init(mi_board_thermal_init);
module_exit(mi_board_thermal_exit);

MODULE_DESCRIPTION("Myron board temperature, screen and thermal scene interface");
MODULE_LICENSE("GPL");
