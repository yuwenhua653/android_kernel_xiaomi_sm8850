// SPDX-License-Identifier: GPL-2.0-only
/* Nezha board temperature supplied by Xiaomi's calibrated userspace model. */
#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>
#include <linux/units.h>
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_CORE)
#include <mca/common/mca_event.h>
#endif
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_WIRED_STRATEGIES)
#include <mca/smartchg/smart_chg_class.h>
#endif

struct nezha_thermal {
	const char *board_sensor;
	struct thermal_zone_device *zone;
	struct device *message;
	atomic_t board_mc;
	atomic_t dynamic_tj;
	atomic_t sconfig;
};

static int board_get_temp(struct thermal_zone_device *zone, int *temp)
{
	struct nezha_thermal *board = thermal_zone_device_priv(zone);
	int sample = atomic_read(&board->board_mc);

	if (sample == THERMAL_TEMP_INVALID)
		return -EAGAIN;
	*temp = sample;
	return 0;
}

static const struct thermal_zone_device_ops board_ops = {
	.get_temp = board_get_temp,
};

static ssize_t board_sensor_show(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s", board->board_sensor);
}
static DEVICE_ATTR_RO(board_sensor);

static ssize_t board_sensor_temp_show(struct device *dev,
				      struct device_attribute *attr, char *buf)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);
	int sample = atomic_read(&board->board_mc);

	if (sample == THERMAL_TEMP_INVALID)
		return -ENODATA;
	return sysfs_emit(buf, "%d\n", sample);
}

static ssize_t board_sensor_temp_store(struct device *dev,
				       struct device_attribute *attr,
				       const char *buf, size_t count)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);
	int old, sample, ret;

	ret = kstrtoint(buf, 10, &sample);
	if (ret)
		return ret;
	if (sample < ABSOLUTE_ZERO_MILLICELSIUS)
		return -ERANGE;
	old = atomic_xchg(&board->board_mc, sample);
	if (old == THERMAL_TEMP_INVALID)
		thermal_zone_device_enable(board->zone);
	else if (old != sample)
		thermal_zone_device_update(board->zone, THERMAL_EVENT_UNSPECIFIED);
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_CORE)
	mca_event_block_notify(MCA_EVENT_TYPE_THERMAL_TEMP,
			       MCA_EVENT_THERMAL_BOARD_TEMP_CHANGE, &sample);
#endif
	return count;
}
static DEVICE_ATTR(board_sensor_temp, 0664, board_sensor_temp_show,
		   board_sensor_temp_store);

static ssize_t dynamic_tj_show(struct device *dev, struct device_attribute *attr,
			       char *buf)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&board->dynamic_tj));
}

static ssize_t dynamic_tj_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);
	int value, ret;

	ret = kstrtoint(buf, 10, &value);
	if (ret)
		return ret;
	atomic_set(&board->dynamic_tj, value);
	return count;
}
static DEVICE_ATTR(dynamic_tj, 0664, dynamic_tj_show, dynamic_tj_store);

static ssize_t sconfig_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&board->sconfig));
}

static ssize_t sconfig_store(struct device *dev, struct device_attribute *attr,
			     const char *buf, size_t count)
{
	struct nezha_thermal *board = dev_get_drvdata(dev);
	int value, ret;

	ret = kstrtoint(buf, 10, &value);
	if (ret)
		return ret;
	atomic_set(&board->sconfig, value);
#if IS_REACHABLE(CONFIG_XIAOMI_MCA_WIRED_STRATEGIES)
	mca_smartchg_set_scene(value);
#endif
	return count;
}
static DEVICE_ATTR(sconfig, 0664, sconfig_show, sconfig_store);

static struct attribute *board_attrs[] = {
	&dev_attr_sconfig.attr,
	&dev_attr_board_sensor.attr,
	&dev_attr_board_sensor_temp.attr,
	&dev_attr_dynamic_tj.attr,
	NULL,
};
ATTRIBUTE_GROUPS(board);

static int nezha_thermal_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nezha_thermal *board;
	int ret;

	board = devm_kzalloc(dev, sizeof(*board), GFP_KERNEL);
	if (!board)
		return -ENOMEM;
	ret = of_property_read_string(dev->of_node, "board-sensor",
				      &board->board_sensor);
	if (ret)
		return ret;
	atomic_set(&board->board_mc, THERMAL_TEMP_INVALID);
	atomic_set(&board->sconfig, -1);
	board->zone = thermal_tripless_zone_device_register("mi-board-skin",
							   board, &board_ops, NULL);
	if (IS_ERR(board->zone))
		return PTR_ERR(board->zone);
	/* Keep the original virtual sysfs path and its Android SELinux label. */
	board->message = device_create_with_groups(thermal_zone_device(board->zone)->class,
			NULL, 0, board, board_groups, "thermal_message");
	if (IS_ERR(board->message)) {
		ret = PTR_ERR(board->message);
		goto unregister_zone;
	}
	platform_set_drvdata(pdev, board);
	return 0;

unregister_zone:
	thermal_zone_device_unregister(board->zone);
	return ret;
}

static void nezha_thermal_remove(struct platform_device *pdev)
{
	struct nezha_thermal *board = platform_get_drvdata(pdev);

	device_unregister(board->message);
	thermal_zone_device_unregister(board->zone);
}

static const struct of_device_id nezha_thermal_match[] = {
	{ .compatible = "xiaomi,nezha-thermal-message" },
	{}
};
MODULE_DEVICE_TABLE(of, nezha_thermal_match);

static struct platform_driver nezha_thermal_driver = {
	.probe = nezha_thermal_probe,
	.remove = nezha_thermal_remove,
	.driver = {
		.name = "nezha-thermal-message",
		.of_match_table = nezha_thermal_match,
	},
};
module_platform_driver(nezha_thermal_driver);
MODULE_DESCRIPTION("Xiaomi Nezha board temperature interface");
MODULE_LICENSE("GPL");
