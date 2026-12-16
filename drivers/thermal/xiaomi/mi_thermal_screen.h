/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MI_THERMAL_SCREEN_H
#define _MI_THERMAL_SCREEN_H

#include <linux/atomic.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/jiffies.h>
#include <linux/of.h>
#include <linux/soc/qcom/panel_event_notifier.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>
#include <drm/drm_panel.h>

#define MI_SCREEN_MAX_ATTEMPTS 30
#define MI_SCREEN_RETRY_MS 1000

/*
 * QCOM does not replay the current mode on registration. Keep Xiaomi's
 * initial ABI value of 0, but distinguish it internally so the first late
 * event wakes pollers even when the panel is blank or in low power mode.
 */
static atomic_t mi_screen_state = ATOMIC_INIT(-1);
static struct device *mi_screen_dev;
static struct delayed_work mi_screen_work;
static unsigned int mi_screen_attempts;
static bool mi_screen_stopping;
static void *mi_screen_cookie;

static ssize_t screen_state_show(struct device *dev,
				 struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&mi_screen_state) > 0);
}
static DEVICE_ATTR_RO(screen_state);

static void mi_screen_event(enum panel_event_notifier_tag tag,
			    struct panel_event_notification *event, void *data)
{
	struct device *dev = data;
	int state;

	if (tag != PANEL_EVENT_NOTIFICATION_PRIMARY || !dev || !event ||
	    event->notif_data.early_trigger)
		return;

	switch (event->notif_type) {
	case DRM_PANEL_EVENT_UNBLANK:
		state = 1;
		break;
	case DRM_PANEL_EVENT_BLANK:
	case DRM_PANEL_EVENT_BLANK_LP:
		state = 0;
		break;
	default:
		return;
	}

	if (atomic_xchg(&mi_screen_state, state) != state)
		sysfs_notify(&dev->kobj, NULL, "screen_state");
}

static struct drm_panel *mi_screen_find_panel(void)
{
	struct device_node *screen, *node;
	struct drm_panel *panel;
	int count, i, err = -ENODEV;

	screen = of_find_node_by_path("/soc/thermal-screen");
	if (!screen)
		return ERR_PTR(-ENODEV);

	if (!of_device_is_available(screen))
		goto out;

	count = of_count_phandle_with_args(screen, "panel", NULL);
	for (i = 0; i < count; i++) {
		node = of_parse_phandle(screen, "panel", i);
		if (!node)
			continue;
		panel = of_drm_find_panel(node);
		of_node_put(node);
		if (!IS_ERR_OR_NULL(panel)) {
			of_node_put(screen);
			return panel;
		}
		if (PTR_ERR(panel) == -EPROBE_DEFER)
			err = -EPROBE_DEFER;
	}
out:
	of_node_put(screen);
	return ERR_PTR(err);
}

static void mi_screen_bind(struct work_struct *work)
{
	struct drm_panel *panel;
	void *cookie;

	if (READ_ONCE(mi_screen_stopping))
		return;

	mi_screen_attempts++;
	panel = mi_screen_find_panel();
	if (IS_ERR(panel)) {
		if (PTR_ERR(panel) == -EPROBE_DEFER &&
		    mi_screen_attempts < MI_SCREEN_MAX_ATTEMPTS &&
		    !READ_ONCE(mi_screen_stopping)) {
			schedule_delayed_work(&mi_screen_work,
					      msecs_to_jiffies(MI_SCREEN_RETRY_MS));
			return;
		}
		dev_warn(mi_screen_dev, "thermal panel unavailable: %ld\n",
			 PTR_ERR(panel));
		return;
	}

	cookie = panel_event_notifier_register(PANEL_EVENT_NOTIFICATION_PRIMARY,
			PANEL_EVENT_NOTIFIER_CLIENT_THERMAL, panel,
			mi_screen_event, mi_screen_dev);
	if (IS_ERR_OR_NULL(cookie)) {
		dev_warn(mi_screen_dev, "thermal panel registration failed: %ld\n",
			 cookie ? PTR_ERR(cookie) : -ENODEV);
		return;
	}
	mi_screen_cookie = cookie;
}

static void mi_screen_start(struct device *dev)
{
	/* A notification can arrive before register() returns. */
	atomic_set(&mi_screen_state, -1);
	mi_screen_dev = dev;
	mi_screen_attempts = 0;
	WRITE_ONCE(mi_screen_stopping, false);
	INIT_DELAYED_WORK(&mi_screen_work, mi_screen_bind);
	mi_screen_bind(&mi_screen_work.work);
}

static void mi_screen_stop(void)
{
	WRITE_ONCE(mi_screen_stopping, true);
	cancel_delayed_work_sync(&mi_screen_work);
	/* The notifier's SRCU grace period finishes before device_unregister(). */
	if (mi_screen_cookie) {
		panel_event_notifier_unregister(mi_screen_cookie);
		mi_screen_cookie = NULL;
	}
	mi_screen_dev = NULL;
}

#endif /* _MI_THERMAL_SCREEN_H */
