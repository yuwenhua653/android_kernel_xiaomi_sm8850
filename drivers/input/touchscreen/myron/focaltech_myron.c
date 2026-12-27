// SPDX-License-Identifier: GPL-2.0-only
/*
 * Myron FT3683 SPI touchscreen, direct IC-computed (TIC) contacts.
 * Protocol references: MeowArchMobile_sm8650AB_Touch cb907533e92d,
 * MiCode/vendor_xiaomi_proprietary_touch-driver c286ab85f498 (GPLv2).
 * Ported from myron/native-kbuild 23e07c3b630e to ACK 6.18.
 * Optional P11U screen-off contact notifications. No firmware commands.
 */
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/input.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/pm.h>
#include <linux/pm_wakeup.h>
#include <linux/pid.h>
#include <linux/sched.h>
#include <linux/soc/qcom/panel_event_notifier.h>
#include <linux/sysfs.h>
#include <linux/property.h>
#include <linux/regulator/consumer.h>
#include <linux/slab.h>
#include <linux/spi/spi.h>
#include <linux/workqueue.h>

#include "fts_myron_frame.h"

#define FTS_DATA_OFFSET 7
#define FTS_FRAME_LEN (FTS_MYRON_REPORT_LEN + FTS_DATA_OFFSET + 2)
#define FTS_REG_REPORT 0x01
#define FTS_REG_CHIP_H 0xa3
#define FTS_REG_CHIP_L 0x9f
#define FTS_REG_TIC 0x9e
#define FTS_RETRY_DELAY_MS 250
#define FTS_OFFLINE_DELAY_MS 1000

/* Only an explicit module-load option permits gesture-mode transactions.
 * The default still uses the original TIC-only sleep path.
 */
static bool screen_off_fod;
module_param(screen_off_fod, bool, 0444);
MODULE_PARM_DESC(screen_off_fod, "Opt in to P11U off-screen fingerprint touch reporting");

struct fts_myron;
static int fts_read(struct fts_myron *ts, u8 reg, u8 *dest, size_t len);
static int fts_write_byte(struct fts_myron *ts, u8 reg, u8 value);
#include "fts_myron_fod.h"

struct fts_myron {
	struct spi_device *spi;
	struct input_dev *input;
	struct gpio_desc *reset;
	struct regulator *avdd, *iovdd;
	struct pinctrl *pinctrl;
	struct pinctrl_state *pins_active;
	struct mutex lock;
	struct delayed_work recover;
	struct fts_myron_geometry geometry;
	u8 *tx, *rx, *report;
	bool irq_enabled, suspended, stopping;
	u16 active, chip_id;
	u32 valid_frames, faults, recoveries;
	u32 sequences, ends, non_touch;
	unsigned int stray;
	struct fts_fod_state fod;
	struct class *touch_class;
	struct device *touch_dev;
	struct delayed_work panel_work, mode_work, release_work;
	unsigned long release_at;
	unsigned int panel_tries;
	void *panel_cookie;
	struct pid *requester, *sensor;
	bool display_off, fod_ready, restore_pending, rearm_pending;
	bool own_wakeup, retry_pins;
	u32 fod_faults;
};

/* All controller I/O and input reporting run under ts->lock after probe. */
static int fts_transfer(struct fts_myron *ts, size_t len)
{
	struct spi_transfer transfer = {
		.tx_buf = ts->tx,
		.rx_buf = ts->rx,
		.len = len,
	};
	int ret;

	ret = spi_sync_transfer(ts->spi, &transfer, 1);
	/* CS must remain high between every attempt, including failed ones. */
	usleep_range(150, 200);
	if (ret) {
		usleep_range(2000, 2100);
		return ret;
	}
	return (ts->rx[3] & 0xa0) ? -EIO : 0;
}

static int fts_read(struct fts_myron *ts, u8 reg, u8 *dest, size_t len)
{
	size_t total = FTS_DATA_OFFSET + len + 2;
	unsigned int attempt;
	u16 crc;
	int ret = -EINVAL;

	if (!len || total > FTS_FRAME_LEN)
		return -EINVAL;
	for (attempt = 0; attempt < 3; attempt++) {
		memset(ts->tx, 0, total);
		memset(ts->rx, 0, total);
		ts->tx[0] = reg;
		ts->tx[1] = 0xa0;
		ts->tx[2] = len >> 8;
		ts->tx[3] = len;
		ret = fts_transfer(ts, total);
		if (ret)
			continue;
		crc = ts->rx[FTS_DATA_OFFSET + len] |
		      ((u16)ts->rx[FTS_DATA_OFFSET + len + 1] << 8);
		if (crc != fts_myron_crc(ts->rx + FTS_DATA_OFFSET, len)) {
			ret = -EBADMSG;
			continue;
		}
		memcpy(dest, ts->rx + FTS_DATA_OFFSET, len);
		return 0;
	}
	return ret;
}

/* No raw register interface. TIC is the only write outside a verified
 * screen-off transaction. Never send power-mode, reset or ATTN commands.
 */
static int fts_write_byte(struct fts_myron *ts, u8 reg, u8 value)
{
	unsigned int attempt;
	int ret = -EIO;

	if (reg != FTS_REG_TIC &&
	    (!ts->fod_ready || (reg != FTS_FOD_MODE && reg != FTS_FOD_TAPS &&
				reg != FTS_FOD_CF)))
		return -EPERM;
	for (attempt = 0; attempt < 3; attempt++) {
		memset(ts->tx, 0, 8);
		memset(ts->rx, 0, 8);
		ts->tx[0] = reg;
		ts->tx[3] = 1;
		ts->tx[FTS_DATA_OFFSET] = value;
		ret = fts_transfer(ts, 8);
		if (!ret)
			return 0;
	}
	return ret;
}

static int fts_identify(struct fts_myron *ts)
{
	u8 high, low;
	int ret;

	ret = fts_read(ts, FTS_REG_CHIP_H, &high, 1);
	if (ret)
		return ret;
	ret = fts_read(ts, FTS_REG_CHIP_L, &low, 1);
	if (ret)
		return ret;
	/* Stock type 0x92 primary application ID and its explicit CID alias. */
	if (!((high == 0x36 && low == 0x83) ||
	      (high == 0x56 && low == 0x72))) {
		dev_err_ratelimited(&ts->spi->dev,
				    "unsupported application ID %02x:%02x\n", high, low);
		return -ENODEV;
	}
	ts->chip_id = ((u16)high << 8) | low;
	return 0;
}

static int fts_set_tic(struct fts_myron *ts)
{
	unsigned int attempt;
	u8 value;
	int ret = -EIO;

	for (attempt = 0; attempt < 3; attempt++) {
		ret = fts_write_byte(ts, FTS_REG_TIC, 0);
		if (!ret) {
			ret = fts_read(ts, FTS_REG_TIC, &value, 1);
			if (!ret && value)
				ret = -EIO;
			if (!ret)
				return 0;
		}
		usleep_range(1000, 1100);
	}
	return ret;
}

static void fts_release_all(struct fts_myron *ts)
{
	unsigned int slot;

	if (!ts->active)
		return;
	for (slot = 0; slot < FTS_MYRON_POINTS; slot++) {
		input_mt_slot(ts->input, slot);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, false);
	}
	input_mt_sync_frame(ts->input);
	input_report_key(ts->input, BTN_TOUCH, 0);
	input_sync(ts->input);
	ts->active = 0;
}

static void fts_publish(struct fts_myron *ts, const struct fts_myron_frame *frame)
{
	unsigned int i;

	for (i = 0; i < frame->count; i++) {
		const struct fts_myron_contact *c = &frame->contacts[i];
		bool down = c->flag != 1;

		input_mt_slot(ts->input, c->id);
		input_mt_report_slot_state(ts->input, MT_TOOL_FINGER, down);
		if (!down)
			continue;
		input_report_abs(ts->input, ABS_MT_POSITION_X, c->x);
		input_report_abs(ts->input, ABS_MT_POSITION_Y, c->y);
		input_report_abs(ts->input, ABS_MT_PRESSURE, 0x3f);
		input_report_abs(ts->input, ABS_MT_TOUCH_MAJOR, c->major);
		input_report_abs(ts->input, ABS_MT_TOUCH_MINOR, c->minor);
	}
	/* DROP_UNUSED releases old contacts absent from this complete v2 frame. */
	input_mt_sync_frame(ts->input);
	input_report_key(ts->input, BTN_TOUCH, !!frame->active);
	input_sync(ts->input);
	ts->valid_frames++;
	ts->stray = 0;
	if (!ts->active && frame->active)
		ts->sequences++;
	if (ts->active && !frame->active) {
		ts->ends++;
		/* Bound diagnostics for Android builds that restrict sysfs. */
		if (ts->ends == 1 || ts->ends == 4 || ts->ends == 16)
			dev_info(&ts->spi->dev,
				 "MYRON27 evdev frames=%u starts=%u ends=%u faults=%u skip=%u\n",
				 ts->valid_frames, ts->sequences, ts->ends,
				 ts->faults, ts->non_touch);
	}
	ts->active = frame->active;
}

static void fts_mask_irq(struct fts_myron *ts)
{
	if (ts->irq_enabled) {
		ts->irq_enabled = false;
		disable_irq_nosync(ts->spi->irq);
	}
}

static void fts_unmask_irq(struct fts_myron *ts)
{
	if (!ts->irq_enabled && !ts->suspended && !ts->stopping) {
		ts->irq_enabled = true;
		enable_irq(ts->spi->irq);
	}
}

/* Myron's sensors.xiaomi.v2 polls the contact node. The fingerprint HAL
 * writes waiting/cancelled, the one-shot sensor arms/disarms separately.
 * Neither write path can report DOWN.
 */
static void fts_fod_notify(struct fts_myron *ts, bool pressed)
{
	if (pressed) {
		pm_wakeup_event(&ts->spi->dev, 2000);
		ts->release_at = jiffies + msecs_to_jiffies(1800);
		mod_delayed_work(system_freezable_wq, &ts->release_work,
				 msecs_to_jiffies(1800));
	} else {
		ts->fod.x = 0;
		ts->fod.y = 0;
		cancel_delayed_work(&ts->release_work);
	}
	sysfs_notify(&ts->touch_dev->kobj, NULL, "fod_press_status");
}

static int fts_fod_wake(struct fts_myron *ts, bool enable)
{
	return enable ? enable_irq_wake(ts->spi->irq) : disable_irq_wake(ts->spi->irq);
}

static bool fts_fod_wanted(struct fts_myron *ts)
{
	/* A dead HAL's old PID must not keep authorizing contacts on restart. */
	return ts->fod_ready && ts->display_off && ts->panel_cookie &&
	       !ts->stopping && !ts->rearm_pending && !ts->fod.fault && ts->requester &&
	       pid_has_task(ts->requester, PIDTYPE_TGID) &&
	       ts->sensor && pid_has_task(ts->sensor, PIDTYPE_TGID) &&
	       device_may_wakeup(&ts->spi->dev);
}

static void fts_fod_abort(struct fts_myron *ts, int err)
{
	ts->fod.fault = true;
	ts->rearm_pending = false;
	ts->fod_faults++;
	fts_mask_irq(ts);
	fts_release_all(ts);
	fts_fod_leave(ts, &ts->fod);
	ts->restore_pending = true;
	dev_warn_ratelimited(&ts->spi->dev, "P11U gesture stopped (%d), restoring TIC\n", err);
	mod_delayed_work(system_wq, &ts->recover, msecs_to_jiffies(FTS_RETRY_DELAY_MS));
}

static void fts_fod_sync(struct fts_myron *ts)
{
	bool want = fts_fod_wanted(ts);
	int ret;

	if (ts->suspended || ts->stopping || ts->restore_pending ||
	    !ts->irq_enabled || want == ts->fod.running)
		return;
	if (want) {
		/* Reject a firmware change or an unverified alias on a later cycle. */
		ret = fts_identify(ts);
		if (!ret && ts->chip_id != 0x3683)
			ret = -ENODEV;
		if (!ret) {
			fts_release_all(ts);
			ret = fts_fod_enter(ts, &ts->fod);
		}
		if (ret && !fts_fod_dirty(&ts->fod)) {
			/* Nothing to restore after a refusal or a complete rollback. */
			ts->fod.fault = true;
			ts->fod_faults++;
			return;
		}
	} else {
		ret = fts_fod_leave(ts, &ts->fod);
		if (!ret)
			ret = fts_identify(ts);
		if (!ret)
			ret = fts_set_tic(ts);
		ts->rearm_pending = false;
		if (!ret && fts_fod_wanted(ts))
			mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
	}
	if (ret)
		fts_fod_abort(ts, ret);
}

static void fts_fod_mode_work(struct work_struct *work)
{
	struct fts_myron *ts = container_of(to_delayed_work(work), struct fts_myron,
					   mode_work);

	mutex_lock(&ts->lock);
	fts_fod_sync(ts);
	mutex_unlock(&ts->lock);
}

static void fts_fod_release_work(struct work_struct *work)
{
	struct fts_myron *ts = container_of(to_delayed_work(work), struct fts_myron,
					   release_work);

	mutex_lock(&ts->lock);
	if (!ts->stopping && ts->fod.pressed && time_after_eq(jiffies, ts->release_at)) {
		/* A missing UP must not latch the HAL across display transitions. */
		ts->fod.pressed = false;
		fts_fod_notify(ts, false);
		ts->fod.fault = true;
		ts->fod_faults++;
		fts_fod_sync(ts);
	}
	mutex_unlock(&ts->lock);
}

static ssize_t fod_press_status_show(struct device *dev, struct device_attribute *attr,
				     char *buf)
{
	struct fts_myron *ts = dev_get_drvdata(dev);
	u16 x = 0, y = 0;
	bool pressed;

	mutex_lock(&ts->lock);
	pressed = ts->fod.pressed && fts_fod_wanted(ts);
	if (pressed) {
		x = ts->fod.x;
		y = ts->fod.y;
	}
	mutex_unlock(&ts->lock);
	/* The Myron sensors sub-HAL passes x,y to SystemUI on AOD. A lone
	 * one would decode as a press at (0,0). Do not use TIC subpixels.
	 */
	return sysfs_emit(buf, "%u,%u,%u\n", x, y, pressed);
}

static ssize_t fts_fod_request(struct device *dev, const char *buf, size_t count,
			       bool from_sensor)
{
	struct fts_myron *ts = dev_get_drvdata(dev);
	struct pid **owner = from_sensor ? &ts->sensor : &ts->requester;
	struct pid *next = NULL;

	if (!count || count > 2 || (count == 2 && buf[1] != '\n') ||
	    (buf[0] != '0' && buf[0] != '1'))
		return -EINVAL;
	mutex_lock(&ts->lock);
	if (!ts->fod_ready || ts->stopping) {
		mutex_unlock(&ts->lock);
		return -ENODEV;
	}
	if (buf[0] == '1')
		next = get_task_pid(current, PIDTYPE_TGID);
	if (*owner != next) {
		/* Force a real exit even if cancel and rearm coalesce in the queue. */
		ts->rearm_pending = ts->fod.running;
		if (ts->fod.pressed) {
			ts->fod.pressed = false;
			fts_fod_notify(ts, false);
		}
		if (next)
			ts->fod.fault = false;
		put_pid(*owner);
		*owner = next;
		mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
	} else {
		put_pid(next);
	}
	mutex_unlock(&ts->lock);
	return count;
}

static ssize_t fod_press_status_store(struct device *dev, struct device_attribute *attr,
				      const char *buf, size_t count)
{
	return fts_fod_request(dev, buf, count, false);
}
static DEVICE_ATTR(fod_press_status, 0660, fod_press_status_show, fod_press_status_store);

static ssize_t fod_longpress_gesture_enabled_show(struct device *dev,
						struct device_attribute *attr, char *buf)
{
	struct fts_myron *ts = dev_get_drvdata(dev);
	bool enabled;

	mutex_lock(&ts->lock);
	enabled = ts->sensor && pid_has_task(ts->sensor, PIDTYPE_TGID);
	mutex_unlock(&ts->lock);
	return sysfs_emit(buf, "%u\n", enabled);
}

static ssize_t fod_longpress_gesture_enabled_store(struct device *dev,
						 struct device_attribute *attr,
						 const char *buf, size_t count)
{
	return fts_fod_request(dev, buf, count, true);
}
static DEVICE_ATTR(fod_longpress_gesture_enabled, 0660, fod_longpress_gesture_enabled_show,
		   fod_longpress_gesture_enabled_store);

static struct attribute *fts_fod_attrs[] = {
	&dev_attr_fod_press_status.attr,
	&dev_attr_fod_longpress_gesture_enabled.attr,
	NULL,
};
ATTRIBUTE_GROUPS(fts_fod);

static void fts_fod_panel(enum panel_event_notifier_tag tag,
			  struct panel_event_notification *n, void *priv)
{
	struct fts_myron *ts = priv;
	bool off;

	if (!n || tag != PANEL_EVENT_NOTIFICATION_PRIMARY)
		return;
	switch (n->notif_type) {
	case DRM_PANEL_EVENT_UNBLANK:
		/* Stop gesture handling before normal contacts resume. */
		off = false;
		break;
	case DRM_PANEL_EVENT_BLANK:
	case DRM_PANEL_EVENT_BLANK_LP:
		if (n->notif_data.early_trigger)
			return;
		off = true;
		break;
	default:
		return;
	}
	mutex_lock(&ts->lock);
	if (!ts->stopping && off != ts->display_off) {
		ts->display_off = off;
		if (!off) {
			ts->rearm_pending = ts->fod.running;
			ts->fod.fault = false;
			if (ts->fod.pressed) {
				ts->fod.pressed = false;
				fts_fod_notify(ts, false);
			}
		}
		mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
	}
	mutex_unlock(&ts->lock);
}

static void fts_fod_panel_work(struct work_struct *work)
{
	struct fts_myron *ts = container_of(to_delayed_work(work), struct fts_myron,
					   panel_work);
	struct device_node *np = ts->spi->dev.of_node, *node;
	struct drm_panel *panel;
	void *cookie = NULL;
	int i;

	for (i = 0; i < 5; i++) {
		node = of_parse_phandle(np, "panel", i);
		if (!node)
			continue;
		panel = of_drm_find_panel(node);
		of_node_put(node);
		if (IS_ERR_OR_NULL(panel))
			continue;
		cookie = panel_event_notifier_register(PANEL_EVENT_NOTIFICATION_PRIMARY,
				PANEL_EVENT_NOTIFIER_CLIENT_PRIMARY_TOUCH,
				panel, fts_fod_panel, ts);
		break;
	}
	mutex_lock(&ts->lock);
	if (!IS_ERR_OR_NULL(cookie)) {
		ts->panel_cookie = cookie;
		if (!ts->stopping)
			mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
	} else if (!ts->stopping && ++ts->panel_tries < 30) {
		mod_delayed_work(system_freezable_wq, &ts->panel_work, HZ);
	}
	mutex_unlock(&ts->lock);
}

static bool fts_fod_board(struct fts_myron *ts)
{
	struct device *dev = &ts->spi->dev;
	u32 support, left, top, width, height;

	return ts->chip_id == 0x3683 && dev->of_node &&
	       of_count_phandle_with_args(dev->of_node, "panel", NULL) == 5 &&
	       !device_property_read_u32(dev, "focaltech,support-fod", &support) &&
	       support == 1 &&
	       !device_property_read_u32(dev, "focaltech,fod-lx", &left) && left == 526 &&
	       !device_property_read_u32(dev, "focaltech,fod-ly", &top) && top == 1956 &&
	       !device_property_read_u32(dev, "focaltech,fod-x-size", &width) && width == 148 &&
	       !device_property_read_u32(dev, "focaltech,fod-y-size", &height) && height == 148;
}

static void fts_fod_setup(struct fts_myron *ts)
{
	struct device *dev = &ts->spi->dev;
	int ret;

	if (!fts_fod_board(ts)) {
		dev_warn(dev, "No matching FT3683 P11U FOD binding, keeping TIC only\n");
		return;
	}
	INIT_DELAYED_WORK(&ts->panel_work, fts_fod_panel_work);
	INIT_DELAYED_WORK(&ts->mode_work, fts_fod_mode_work);
	INIT_DELAYED_WORK(&ts->release_work, fts_fod_release_work);
	ts->touch_class = class_create("touch");
	if (IS_ERR(ts->touch_class))
		return;

	ts->touch_dev = device_create_with_groups(ts->touch_class, NULL, 0, ts,
						  fts_fod_groups, "touch_dev");
	if (IS_ERR(ts->touch_dev))
		goto remove_class;

	/* Android's fingerprint service runs in AID_SYSTEM. Never make the
	 * session switch world-writable or relax the ROM's SELinux policy.
	 */
	ret = sysfs_file_change_owner(&ts->touch_dev->kobj, "fod_press_status",
				      GLOBAL_ROOT_UID, KGIDT_INIT(1000));
	if (ret)
		goto remove_device;
	ret = sysfs_file_change_owner(&ts->touch_dev->kobj, "fod_longpress_gesture_enabled",
				      GLOBAL_ROOT_UID, KGIDT_INIT(1000));
	if (ret)
		goto remove_device;
	if (!device_can_wakeup(dev)) {
		ret = device_init_wakeup(dev, true);
		if (ret) {
			device_init_wakeup(dev, false);
			goto remove_device;
		}
		ts->own_wakeup = true;
	}
	mutex_lock(&ts->lock);
	ts->fod_ready = true;
	mod_delayed_work(system_freezable_wq, &ts->panel_work, 0);
	mutex_unlock(&ts->lock);
	return;

remove_device:
	device_unregister(ts->touch_dev);
remove_class:
	class_destroy(ts->touch_class);
	dev_warn(dev, "FOD endpoint unavailable, keeping TIC only\n");
}

static void fts_fod_teardown(struct fts_myron *ts)
{
	cancel_delayed_work_sync(&ts->panel_work);
	if (ts->panel_cookie)
		panel_event_notifier_unregister(ts->panel_cookie);
	cancel_delayed_work_sync(&ts->mode_work);
	cancel_delayed_work_sync(&ts->release_work);
	mutex_lock(&ts->lock);
	if (!ts->suspended)
		fts_fod_leave(ts, &ts->fod);
	else if (ts->fod.wake)
		fts_fod_wake(ts, false);
	put_pid(ts->requester);
	ts->requester = NULL;
	put_pid(ts->sensor);
	ts->sensor = NULL;
	ts->panel_cookie = NULL;
	ts->fod_ready = false;
	mutex_unlock(&ts->lock);
	if (ts->own_wakeup)
		device_init_wakeup(&ts->spi->dev, false);
	device_unregister(ts->touch_dev);
	class_destroy(ts->touch_class);
}

static irqreturn_t fts_irq_thread(int irq, void *data)
{
	struct fts_myron *ts = data;
	struct fts_myron_frame frame;
	int ret;

	mutex_lock(&ts->lock);
	if (ts->stopping || !ts->irq_enabled)
		goto out;
	if (ts->suspended) {
		/* IRQ158 is level low. Defer the drain until the parent bus resumes. */
		if (ts->fod.running) {
			fts_mask_irq(ts);
			pm_wakeup_event(&ts->spi->dev, 1000);
		}
		goto out;
	}
	/* UNBLANK can race the first contact after wake. Complete the switch
	 * here if the freezable workqueue has not run yet. No fault cooldown
	 * for an ordinary cancellation, no E1 reads from a previous session.
	 */
	if (ts->fod.running && !fts_fod_wanted(ts)) {
		fts_fod_sync(ts);
		if (!ts->irq_enabled || ts->fod.running)
			goto out;
	}
	ret = fts_read(ts, FTS_REG_REPORT, ts->report, FTS_MYRON_REPORT_LEN);
	if (ts->fod.running) {
		if (!ret)
			ret = fts_fod_irq(ts, &ts->fod);
		if (ret)
			fts_fod_abort(ts, ret);
		goto out;
	}
	if (!ret) {
		/*
		 * Some IRQs after TIC selection drain a CRC-valid packet
		 * other than a contact report. Do not drop the next press
		 * by masking the line for 250 ms solely for such a packet.
		 * Never guess its format. Keep the fault path when active
		 * or on the third consecutive unexpected IRQ (stuck level).
		 */
		if (!ts->active && (ts->report[1] >> 4) != 2 &&
		    ++ts->stray < 3) {
			ts->non_touch++;
			goto out;
		}
		ret = fts_myron_decode(ts->report, FTS_MYRON_REPORT_LEN,
				       &ts->geometry, &frame);
	}
	if (!ret) {
		fts_publish(ts, &frame);
	} else {
		ts->faults++;
		fts_mask_irq(ts);
		fts_release_all(ts);
		dev_warn_ratelimited(&ts->spi->dev,
			"frame error %d, IRQ paused for bounded recovery (faults=%u)\n",
			ret, ts->faults);
		mod_delayed_work(system_wq, &ts->recover,
				 msecs_to_jiffies(FTS_RETRY_DELAY_MS));
	}
out:
	mutex_unlock(&ts->lock);
	/* This is our dedicated IRQ even when the SPI transaction failed. */
	return IRQ_HANDLED;
}

static void fts_recover_work(struct work_struct *work)
{
	struct fts_myron *ts = container_of(to_delayed_work(work),
					   struct fts_myron, recover);
	struct fts_myron_frame frame;
	int ret;

	mutex_lock(&ts->lock);
	if (ts->suspended || ts->stopping)
		goto out;
	ret = ts->retry_pins ? pinctrl_select_state(ts->pinctrl, ts->pins_active) : 0;
	ts->retry_pins = !!ret;
	/* Never reset, enter a bootloader, or write to an unidentified chip. */
	if (!ret)
		ret = fts_identify(ts);
	if (!ret && fts_fod_dirty(&ts->fod))
		ret = fts_fod_leave(ts, &ts->fod);
	if (!ret)
		ret = fts_set_tic(ts);
	if (!ret)
		ret = fts_read(ts, FTS_REG_REPORT, ts->report, FTS_MYRON_REPORT_LEN);
	if (ret) {
		dev_warn_ratelimited(&ts->spi->dev,
			"controller recovery pending: %d\n", ret);
		mod_delayed_work(system_wq, &ts->recover,
				 msecs_to_jiffies(FTS_OFFLINE_DELAY_MS));
		goto out;
	}
	/* Drain succeeded; a zero-event idle packet need not block IRQ restart. */
	ret = fts_myron_decode(ts->report, FTS_MYRON_REPORT_LEN,
			       &ts->geometry, &frame);
	if (!ret && !ts->restore_pending)
		fts_publish(ts, &frame);
	ts->restore_pending = false;
	ts->recoveries++;
	ts->stray = 0;
	fts_unmask_irq(ts);
	if (fts_fod_wanted(ts))
		mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
out:
	mutex_unlock(&ts->lock);
}

static int fts_read_geometry(struct device *dev, struct fts_myron *ts)
{
	u32 coords[4], factor, count, width, height;
	int ret;

	ret = device_property_read_u32_array(dev, "focaltech,display-coords", coords, 4);
	if (ret)
		return ret;
	ret = device_property_read_u32(dev, "focaltech,super-resolution-factors", &factor);
	if (ret)
		return ret;
	ret = device_property_read_u32(dev, "focaltech,max-touch-number", &count);
	if (ret)
		return ret;
	ret = device_property_read_u32(dev, "focaltech,max-x", &width);
	if (ret)
		return ret;
	ret = device_property_read_u32(dev, "focaltech,max-y", &height);
	if (ret)
		return ret;
	/* This test driver deliberately accepts only the verified Myron layout. */
	if (coords[0] || coords[1] || coords[2] != 119999 || coords[3] != 260799 ||
	    factor != 100 || count != FTS_MYRON_POINTS || width != 1200 || height != 2608)
		return -EINVAL;
	ts->geometry = (struct fts_myron_geometry) {
		.xmin = coords[0], .ymin = coords[1],
		.xmax = coords[2], .ymax = coords[3], .factor = factor,
	};
	return 0;
}

static void fts_power_off(void *data)
{
	struct fts_myron *ts = data;

	/* Final power-off, not a reset pulse: keep reset low as rails fall. */
	gpiod_set_raw_value_cansleep(ts->reset, 0);
	usleep_range(2000, 2100);
	regulator_disable(ts->iovdd);
	regulator_disable(ts->avdd);
}

static int fts_power_on(struct fts_myron *ts)
{
	struct device *dev = &ts->spi->dev;
	int ret;

	ts->avdd = devm_regulator_get_optional(dev, "avdd");
	if (IS_ERR(ts->avdd))
		return dev_err_probe(dev, PTR_ERR(ts->avdd), "MYRON27 need AVDD\n");
	ts->iovdd = devm_regulator_get_optional(dev, "iovdd");
	if (IS_ERR(ts->iovdd))
		return dev_err_probe(dev, PTR_ERR(ts->iovdd), "MYRON27 need IOVDD\n");
	/* Require real OF suppliers; do not silently use a dummy regulator. */
	if (!device_property_present(dev, "avdd-supply") ||
	    !device_property_present(dev, "iovdd-supply"))
		return -EINVAL;
	ret = gpiod_direction_output_raw(ts->reset, 0);
	if (ret)
		return ret;
	usleep_range(2000, 2100);
	ret = regulator_enable(ts->avdd);
	if (ret)
		return ret;
	ret = regulator_enable(ts->iovdd);
	if (ret) {
		regulator_disable(ts->avdd);
		return ret;
	}
	ret = devm_add_action_or_reset(dev, fts_power_off, ts);
	if (ret)
		return ret;
	usleep_range(2100, 2200);
	gpiod_set_raw_value_cansleep(ts->reset, 1);
	msleep(100);
	return 0;
}

static int fts_probe(struct spi_device *spi)
{
	struct device *dev = &spi->dev;
	struct fts_myron *ts;
	unsigned int attempt;
	int ret;

	dev_info(dev, "MYRON27 FocalTech probe irq=%d\n", spi->irq);
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;
	ts->spi = spi;
	mutex_init(&ts->lock);
	INIT_DELAYED_WORK(&ts->recover, fts_recover_work);
	spi_set_drvdata(spi, ts);
	ret = fts_read_geometry(dev, ts);
	if (ret)
		return dev_err_probe(dev, ret, "unverified Myron geometry/binding\n");
	if (spi->irq <= 0)
		return dev_err_probe(dev, -EINVAL, "missing DT interrupt\n");
	if (irq_get_trigger_type(spi->irq) != IRQ_TYPE_LEVEL_LOW)
		return dev_err_probe(dev, -EINVAL, "expected DT level-low IRQ\n");
	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	if (!spi->max_speed_hz || spi->max_speed_hz > 15000000)
		return dev_err_probe(dev, -EINVAL, "unexpected SPI frequency\n");
	/* Stay within the board limit with an exact 19.2 MHz / 2 rate. */
	spi->max_speed_hz = min(spi->max_speed_hz, 9600000U);
	ret = spi_setup(spi);
	if (ret)
		return dev_err_probe(dev, ret, "SPI setup\n");
	if (spi_max_transfer_size(spi) < FTS_FRAME_LEN)
		return dev_err_probe(dev, -EMSGSIZE, "SPI needs %u-byte transactions\n",
				     FTS_FRAME_LEN);
	ts->tx = devm_kzalloc(dev, FTS_FRAME_LEN, GFP_KERNEL);
	ts->rx = devm_kzalloc(dev, FTS_FRAME_LEN, GFP_KERNEL);
	ts->report = devm_kzalloc(dev, FTS_MYRON_REPORT_LEN, GFP_KERNEL);
	if (!ts->tx || !ts->rx || !ts->report)
		return -ENOMEM;
	ts->pinctrl = devm_pinctrl_get(dev);
	if (IS_ERR(ts->pinctrl))
		return dev_err_probe(dev, PTR_ERR(ts->pinctrl), "pinctrl unavailable\n");
	ts->pins_active = pinctrl_lookup_state(ts->pinctrl, "pmx_ts_active");
	if (IS_ERR(ts->pins_active))
		return dev_err_probe(dev, PTR_ERR(ts->pins_active), "active pin state\n");
	ret = pinctrl_select_state(ts->pinctrl, ts->pins_active);
	if (ret)
		return dev_err_probe(dev, ret, "select active pins\n");
	/* Linux resolves con_id + '-gpio', matching focaltech,reset-gpio. */
	ts->reset = devm_gpiod_get(dev, "focaltech,reset", GPIOD_ASIS);
	if (IS_ERR(ts->reset))
		return dev_err_probe(dev, PTR_ERR(ts->reset), "vendor reset GPIO\n");
	ret = fts_power_on(ts);
	if (ret)
		return dev_err_probe(dev, ret, "power-on sequence\n");
	/* Allow normal application firmware to finish booting, reads only. */
	for (attempt = 0; attempt < 5; attempt++) {
		ret = fts_identify(ts);
		if (!ret)
			break;
		if (attempt < 4)
			msleep(200);
	}
	if (ret)
		return dev_err_probe(dev, ret, "application ID read/check\n");
	ret = fts_set_tic(ts);
	if (ret)
		return dev_err_probe(dev, ret, "TIC write/readback\n");
	ts->input = devm_input_allocate_device(dev);
	if (!ts->input)
		return -ENOMEM;
	ts->input->name = "FocalTech Myron Touchscreen";
	ts->input->phys = "focaltech_myron/input0";
	ts->input->id.bustype = BUS_SPI;
	input_set_abs_params(ts->input, ABS_MT_POSITION_X, 0, ts->geometry.xmax, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_POSITION_Y, 0, ts->geometry.ymax, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_PRESSURE, 0, 255, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	input_set_abs_params(ts->input, ABS_MT_TOUCH_MINOR, 0, 255, 0, 0);
	input_set_capability(ts->input, EV_KEY, BTN_TOUCH);
	ret = input_mt_init_slots(ts->input, FTS_MYRON_POINTS,
				  INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return dev_err_probe(dev, ret, "multitouch slots\n");
	ret = input_register_device(ts->input);
	if (ret)
		return dev_err_probe(dev, ret, "input registration\n");
	/* Keep masked until registration completes. Preserve DT level polarity. */
	ret = devm_request_threaded_irq(dev, spi->irq, NULL, fts_irq_thread,
			 IRQF_ONESHOT | IRQF_NO_AUTOEN | IRQF_TRIGGER_LOW,
			 "focaltech_myron", ts);
	if (ret)
		return dev_err_probe(dev, ret, "threaded IRQ\n");
	mutex_lock(&ts->lock);
	fts_unmask_irq(ts);
	mutex_unlock(&ts->lock);
	if (screen_off_fod)
		fts_fod_setup(ts);
	dev_info(dev,
		"MYRON27 TIC ready: app=%04x, 3120-byte reads, 10 slots, 119999x260799, factor 100\n",
		ts->chip_id);
	return 0;
}

static void fts_stop(struct spi_device *spi)
{
	struct fts_myron *ts = spi_get_drvdata(spi);

	mutex_lock(&ts->lock);
	if (ts->stopping) {
		mutex_unlock(&ts->lock);
		return;
	}
	ts->stopping = true;
	fts_mask_irq(ts);
	mutex_unlock(&ts->lock);
	synchronize_irq(spi->irq);
	cancel_delayed_work_sync(&ts->recover);
	if (ts->fod_ready)
		fts_fod_teardown(ts);
	mutex_lock(&ts->lock);
	fts_release_all(ts);
	mutex_unlock(&ts->lock);
}

/* Panel blank can precede deep sleep by seconds. Keep a confirmed gesture
 * session live, but never issue a bus transaction from a suspended IRQ.
 */
static int fts_suspend(struct device *dev)
{
	struct fts_myron *ts = spi_get_drvdata(to_spi_device(dev));

	mutex_lock(&ts->lock);
	if (ts->fod_ready) {
		fts_fod_sync(ts);
		/* A coalesced HAL replacement first leaves the old session.
		 * Its queued rearm cannot run until freezable workers thaw.
		 */
		if (!ts->fod.running && fts_fod_wanted(ts))
			fts_fod_sync(ts);
	}
	ts->suspended = true;
	if (!ts->fod.running)
		fts_mask_irq(ts);
	mutex_unlock(&ts->lock);
	synchronize_irq(ts->spi->irq);
	cancel_delayed_work_sync(&ts->recover);
	mutex_lock(&ts->lock);
	fts_release_all(ts);
	mutex_unlock(&ts->lock);
	return 0;
}

static int fts_resume(struct device *dev)
{
	struct fts_myron *ts = spi_get_drvdata(to_spi_device(dev));
	int ret;

	mutex_lock(&ts->lock);
	ts->suspended = false;
	ret = pinctrl_select_state(ts->pinctrl, ts->pins_active);
	ts->retry_pins = !!ret;
	if (!ret && ts->fod.running && fts_fod_wanted(ts)) {
		fts_unmask_irq(ts);
		goto done;
	}
	ts->rearm_pending = false;
	if (!ret && fts_fod_dirty(&ts->fod))
		ret = fts_fod_leave(ts, &ts->fod);
	if (!ret)
		ret = fts_identify(ts);
	if (!ret)
		ret = fts_set_tic(ts);
	if (!ret) {
		ts->restore_pending = false;
		fts_unmask_irq(ts);
		if (fts_fod_wanted(ts))
			mod_delayed_work(system_freezable_wq, &ts->mode_work, 0);
	} else {
		fts_mask_irq(ts);
		if (ts->fod.wake && !fts_fod_wake(ts, false))
			ts->fod.wake = false;
		if (ts->fod.running) {
			ts->restore_pending = true;
			ts->fod_faults++;
			ts->fod.fault = true;
			ts->fod.running = false;
			if (ts->fod.pressed) {
				ts->fod.pressed = false;
				fts_fod_notify(ts, false);
			}
		}
		mod_delayed_work(system_wq, &ts->recover,
				 msecs_to_jiffies(FTS_OFFLINE_DELAY_MS));
	}
done:
	mutex_unlock(&ts->lock);
	if (ret)
		dev_err(dev, "resume failed, delayed recovery scheduled: %d\n", ret);
	return ret;
}

static DEFINE_SIMPLE_DEV_PM_OPS(fts_pm_ops, fts_suspend, fts_resume);

/* No contacts, coordinates or identifiers. Survives logcat rotation. */
static ssize_t myron_touch_status_show(struct device *dev,
				       struct device_attribute *attr, char *buf)
{
	struct fts_myron *ts = spi_get_drvdata(to_spi_device(dev));
	ssize_t len;

	mutex_lock(&ts->lock);
	len = sysfs_emit(buf,
			 "chip=%04x irq_on=%u suspended=%u frames=%u faults=%u recoveries=%u starts=%u ends=%u skipped=%u fod_ready=%u fod_panel=%u fod_faults=%u\n",
			 ts->chip_id, ts->irq_enabled, ts->suspended,
			 ts->valid_frames, ts->faults, ts->recoveries,
			 ts->sequences, ts->ends, ts->non_touch,
			 ts->fod_ready, !!ts->panel_cookie, ts->fod_faults);
	mutex_unlock(&ts->lock);
	return len;
}
static DEVICE_ATTR_RO(myron_touch_status);

static struct attribute *fts_attrs[] = {
	&dev_attr_myron_touch_status.attr,
	NULL,
};
ATTRIBUTE_GROUPS(fts);

static const struct of_device_id fts_of_ids[] = {
	{ .compatible = "focal,touch-spi" },
	{ }
};
MODULE_DEVICE_TABLE(of, fts_of_ids);

static const struct spi_device_id fts_spi_ids[] = {
	{ "touch-spi" },
	{ }
};
MODULE_DEVICE_TABLE(spi, fts_spi_ids);

static struct spi_driver fts_driver = {
	.driver = {
		.name = "focaltech_myron",
		.of_match_table = fts_of_ids,
		.dev_groups = fts_groups,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
		.pm = pm_sleep_ptr(&fts_pm_ops),
	},
	.id_table = fts_spi_ids,
	.probe = fts_probe,
	.remove = fts_stop,
	.shutdown = fts_stop,
};
module_spi_driver(fts_driver);

MODULE_DESCRIPTION("Myron FT3683 direct SPI multitouch test driver");
MODULE_LICENSE("GPL");
MODULE_VERSION("myron-v27");
