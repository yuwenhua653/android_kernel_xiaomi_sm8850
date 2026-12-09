// SPDX-License-Identifier: GPL-2.0-only
/*
 * The Canoe camera RSC has three independent DRVs, each with two banks
 * containing only a wake and a sleep TCS. CPAS owns the channel switch.
 * Registering the interconnect or caching a vote must not touch camera MMIO.
 */
#include <linux/bitfield.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <soc/qcom/rpmh.h>
#include <dt-bindings/soc/qcom,rpmh-rsc.h>

#include "rpmh-internal.h"

#define CAM_DRVS		3
#define TCS_BASE		0x520
#define TCS_STRIDE		0x150
#define CMD_STRIDE		0x18
#define CMD_WAIT		0x20
#define CMD_ENABLE		0x2c
#define CMD_MSGID		0x34
#define CMD_ADDR		0x38
#define CMD_DATA		0x3c
#define RSC_VERSION		0x00
#define RSC_CONFIG		0x0c
#define CHANNEL_COMPLETE	0x494
#define CHANNEL_UPDATE		0x498
#define CHANNEL_BUSY		0x49c
#define CHANNEL_ENABLE		0x4a0
#define CLEAR_COMPLETION		BIT(31)
#define MSGID_WRITE		(BIT(16) | 8)
#define MSGID_RESPONSE		BIT(8)
#define SWITCH_TIMEOUT_US	100

struct cam_rsc_drv {
	struct device *dev;
	void __iomem *base;
	unsigned int id;
	unsigned int count;
	struct tcs_cmd wake[MAX_RPMH_PAYLOAD];
	struct tcs_cmd sleep[MAX_RPMH_PAYLOAD];
	/* A timed-out switch may still be in flight. Never reuse its bank. */
	int pending_channel;
	bool geometry_reported;
};

struct cam_rsc {
	struct cam_rsc_drv drv[CAM_DRVS];
};

static DEFINE_MUTEX(cam_rsc_lock);
static struct cam_rsc *camera_rsc;

static struct cam_rsc_drv *cam_rsc_lookup(const struct device *dev)
{
	unsigned int i;

	lockdep_assert_held(&cam_rsc_lock);
	if (camera_rsc && dev)
		for (i = 0; i < CAM_DRVS; i++)
			if (camera_rsc->drv[i].dev == dev)
				return &camera_rsc->drv[i];
	return NULL;
}

/* Return a referenced DRV. The consumer releases it with put_device(). */
const struct device *rpmh_get_device(const char *name, u32 id)
{
	if (!name || strcmp(name, "cam_rsc") || id >= CAM_DRVS)
		return ERR_PTR(-ENODEV);

	guard(mutex)(&cam_rsc_lock);
	if (!camera_rsc)
		return ERR_PTR(-EPROBE_DEFER);
	return get_device(camera_rsc->drv[id].dev);
}
EXPORT_SYMBOL_GPL(rpmh_get_device);

/* Replace both complete sets together, including explicit zero bandwidth votes. */
int rpmh_rsc_cache_channel(const struct device *dev, const struct tcs_cmd *wake,
			   const struct tcs_cmd *sleep, size_t count)
{
	struct cam_rsc_drv *drv;
	size_t i;

	if (!wake || !sleep || !count || count > MAX_RPMH_PAYLOAD)
		return -EINVAL;
	for (i = 0; i < count; i++)
		if (!wake[i].addr || wake[i].addr != sleep[i].addr)
			return -EINVAL;

	guard(mutex)(&cam_rsc_lock);
	drv = cam_rsc_lookup(dev);
	if (!drv)
		return -EPROBE_DEFER;
	memcpy(drv->wake, wake, count * sizeof(*wake));
	memcpy(drv->sleep, sleep, count * sizeof(*sleep));
	drv->count = count;
	return 0;
}
EXPORT_SYMBOL_GPL(rpmh_rsc_cache_channel);

static int cam_rsc_check_capacity(struct cam_rsc_drv *drv)
{
	u32 version = readl(drv->base + RSC_VERSION);
	u32 config, ntcs, ncpt;

	/* Canoe/Canoep qcom,hw-channel selects this layout in the native
	 * driver independently of the generic RSC revision. Probe already
	 * validates the two-channel DT topology and register geometry.
	 */
	config = readl(drv->base + RSC_CONFIG);
	ntcs = (config >> (6 * drv->id)) & 0x3f;
	ncpt = FIELD_GET(GENMASK(31, 27), config);

	/* Native capacity is checked per channel: one wake and one sleep
	 * TCS. The separate mapped-resource check bounds all four bank slots.
	 */
	if (ntcs < 2 || drv->count > ncpt ||
	    CMD_DATA + (drv->count - 1) * CMD_STRIDE + sizeof(u32) > TCS_STRIDE) {
		dev_err_ratelimited(drv->dev,
			"RSC capacity: version=%#x config=%#x drv=%u votes=%u\n",
			version, config, drv->id, drv->count);
		return -ENOSPC;
	}
	if (!drv->geometry_reported) {
		dev_info(drv->dev,
			 "RSC hw-channel: version=%#x config=%#x drv=%u tcs/ch=%u ncpt=%u\n",
			 version, config, drv->id, ntcs, ncpt);
		drv->geometry_reported = true;
	}
	return 0;
}

static void cam_rsc_write_tcs(void __iomem *tcs, const struct tcs_cmd *cmds, size_t n)
{
	u32 wait = 0;
	size_t i;

	writel(0, tcs + CMD_ENABLE);
	for (i = 0; i < n; i++) {
		void __iomem *slot = tcs + i * CMD_STRIDE;
		u32 msg = MSGID_WRITE;

		if (cmds[i].wait) {
			wait |= BIT(i);
			msg |= MSGID_RESPONSE;
		}
		writel_relaxed(msg, slot + CMD_MSGID);
		writel_relaxed(cmds[i].addr, slot + CMD_ADDR);
		writel_relaxed(cmds[i].data, slot + CMD_DATA);
	}
	writel_relaxed(wait, tcs + CMD_WAIT);
	writel(GENMASK(n - 1, 0), tcs + CMD_ENABLE);
}

static int cam_rsc_ack(struct cam_rsc_drv *drv)
{
	u32 status;
	int ret;

	if (drv->pending_channel < 0)
		return 0;
	ret = readl_poll_timeout_atomic(drv->base + CHANNEL_COMPLETE, status,
			status & BIT(drv->pending_channel * 2), 1, SWITCH_TIMEOUT_US);
	if (ret)
		return ret;
	writel(CLEAR_COMPLETION, drv->base + CHANNEL_COMPLETE);
	drv->pending_channel = -1;
	return 0;
}

enum cam_rsc_action { CAM_START, CAM_UPDATE, CAM_STOP };

static int cam_rsc_apply(struct cam_rsc_drv *drv, enum cam_rsc_action action)
{
	void __iomem *wake;
	u32 busy, selected, enabled;
	unsigned int channel;
	int ret;

	if (!drv->count)
		return -ENODATA;
	ret = cam_rsc_check_capacity(drv);
	if (ret)
		return ret;

	ret = cam_rsc_ack(drv);
	if (ret)
		return ret;
	enabled = readl(drv->base + CHANNEL_ENABLE);
	if (enabled > 1)
		return -EIO;
	if (!enabled && action == CAM_STOP)
		return 0;
	if (!enabled && action == CAM_UPDATE)
		return -EAGAIN;

	selected = readl(drv->base + CHANNEL_UPDATE);
	ret = readl_poll_timeout_atomic(drv->base + CHANNEL_BUSY, busy,
					busy == selected, 1, SWITCH_TIMEOUT_US);
	if (ret)
		return ret;
	if (!enabled) {
		if (busy)
			return -EBUSY;
		channel = 0;
	} else {
		if (busy != BIT(0) && busy != BIT(1))
			return -EBUSY;
		channel = busy == BIT(0) ? 1 : 0;
	}

	wake = drv->base + TCS_BASE + channel * 2 * TCS_STRIDE;
	cam_rsc_write_tcs(wake, drv->wake, drv->count);
	cam_rsc_write_tcs(wake + TCS_STRIDE, drv->sleep, drv->count);
	writel(CLEAR_COMPLETION, drv->base + CHANNEL_COMPLETE);
	/* Drain the clear before requesting a fresh wake acknowledgement. */
	ret = readl_poll_timeout_atomic(drv->base + CHANNEL_COMPLETE, selected,
					!(selected & BIT(channel * 2)), 1, SWITCH_TIMEOUT_US);
	if (ret)
		return ret;
	if (!enabled)
		writel(1, drv->base + CHANNEL_ENABLE);
	drv->pending_channel = channel;
	writel(BIT(channel), drv->base + CHANNEL_UPDATE);
	ret = cam_rsc_ack(drv);
	if (!ret && action == CAM_STOP) {
		writel(0, drv->base + CHANNEL_UPDATE);
		writel(0, drv->base + CHANNEL_ENABLE);
	}
	return ret;
}

static int cam_rsc_vote(const struct device *dev, enum cam_rsc_action action)
{
	struct cam_rsc_drv *drv;

	guard(mutex)(&cam_rsc_lock);
	drv = cam_rsc_lookup(dev);
	return drv ? cam_rsc_apply(drv, action) : -ENODEV;
}

int rpmh_drv_start(const struct device *dev)
{
	return cam_rsc_vote(dev, CAM_START);
}
EXPORT_SYMBOL_GPL(rpmh_drv_start);

int rpmh_drv_stop(const struct device *dev)
{
	return cam_rsc_vote(dev, CAM_STOP);
}
EXPORT_SYMBOL_GPL(rpmh_drv_stop);

int rpmh_write_sleep_and_wake_no_child(const struct device *dev)
{
	return cam_rsc_vote(dev, CAM_UPDATE);
}
EXPORT_SYMBOL_GPL(rpmh_write_sleep_and_wake_no_child);

static int cam_rsc_check_child(struct device_node *np)
{
	static const u32 expected[] = {
		ACTIVE_TCS, 0, WAKE_TCS, 1, SLEEP_TCS, 1, CONTROL_TCS, 0, FAST_PATH_TCS, 0,
	};
	u32 data[ARRAY_SIZE(expected)], offset, stride;
	unsigned int channels = 0, voters = 0;

	if (of_property_read_u32(np, "qcom,tcs-offset", &offset) || offset != TCS_BASE ||
	    of_property_read_u32(np, "qcom,tcs-distance", &stride) || stride != TCS_STRIDE)
		return -EINVAL;

	for_each_available_child_of_node_scoped(np, child) {
		if (of_device_is_compatible(child, "qcom,bcm-voter") &&
		    of_property_read_bool(child, "qcom,no-amc")) {
			voters++;
			continue;
		}
		if (!of_node_name_eq(child, "channel") ||
		    of_property_count_u32_elems(child, "qcom,tcs-config") != ARRAY_SIZE(data) ||
		    of_property_read_u32_array(child, "qcom,tcs-config", data, ARRAY_SIZE(data)) ||
		    memcmp(data, expected, sizeof(data)))
			return -EINVAL;
		channels++;
	}
	return channels == 2 && voters == 1 ? 0 : -EINVAL;
}

static void cam_rsc_remove_drv(void *data)
{
	of_platform_device_destroy(data, NULL);
}

static void cam_rsc_unpublish(void *data)
{
	guard(mutex)(&cam_rsc_lock);
	if (camera_rsc == data)
		camera_rsc = NULL;
}

int rpmh_rsc_probe_camera(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct cam_rsc *rsc;
	u32 count, id;
	int ret, i;

	if (of_property_read_u32(dev->of_node, "qcom,drv-count", &count) || count != CAM_DRVS)
		return -EINVAL;
	rsc = devm_kzalloc(dev, sizeof(*rsc), GFP_KERNEL);
	if (!rsc)
		return -ENOMEM;

	for_each_available_child_of_node_scoped(dev->of_node, child) {
		struct platform_device *logical;
		struct cam_rsc_drv *drv;
		struct resource *res;
		char name[12];

		if (of_property_read_u32(child, "qcom,drv-id", &id) || id >= CAM_DRVS ||
		    !of_node_name_eq(child, "drv") || rsc->drv[id].dev)
			return -EINVAL;
		ret = cam_rsc_check_child(child);
		if (ret)
			return ret;
		drv = &rsc->drv[id];
		snprintf(name, sizeof(name), "drv-%u", id);
		res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
		if (!res || resource_size(res) < TCS_BASE + 4 * TCS_STRIDE)
			return -EINVAL;
		drv->base = devm_ioremap_resource(dev, res);
		if (IS_ERR(drv->base))
			return PTR_ERR(drv->base);
		logical = of_platform_device_create(child, NULL, dev);
		if (!logical)
			return -ENODEV;
		drv->dev = &logical->dev;
		drv->id = id;
		drv->pending_channel = -1;
		ret = devm_add_action_or_reset(dev, cam_rsc_remove_drv, drv->dev);
		if (ret)
			return ret;
	}
	for (i = 0; i < CAM_DRVS; i++) {
		if (!rsc->drv[i].dev)
			return -EINVAL;
		ret = of_platform_populate(rsc->drv[i].dev->of_node, NULL, NULL, rsc->drv[i].dev);
		if (ret)
			return ret;
	}

	scoped_guard(mutex, &cam_rsc_lock) {
		if (camera_rsc)
			return -EBUSY;
		camera_rsc = rsc;
	}
	return devm_add_action_or_reset(dev, cam_rsc_unpublish, rsc);
}
