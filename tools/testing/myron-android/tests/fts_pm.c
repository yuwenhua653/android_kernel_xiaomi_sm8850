// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the real SPI framing, IRQ, sysfs, PM and worker bodies together. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <sys/types.h>

struct device { void *data; int kobj; };
struct spi_device { struct device dev; int irq; };
struct device_attribute { int attr; };
struct work_struct { bool pending; };
struct delayed_work { struct work_struct work; };
struct mutex { bool locked; };
struct pid { bool live; int refs; };
static struct pid *current;
static unsigned long jiffies;
static int wake_depth, mask_depth, bus, notify, reports, pins, bad_crc = -1;
static int e1_reads, wake_events;
static bool allowed = true;
enum panel_event_notifier_tag { PANEL_EVENT_NOTIFICATION_PRIMARY, SECONDARY };
enum { DRM_PANEL_EVENT_BLANK_LP, DRM_PANEL_EVENT_BLANK, DRM_PANEL_EVENT_UNBLANK };
struct panel_event_notification {
	int notif_type;
	struct { bool early_trigger; } notif_data;
};
typedef int irqreturn_t;
#define IRQ_HANDLED 1
#define module_param(...)
#define MODULE_PARM_DESC(...)
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
#define to_spi_device(d) container_of(d, struct spi_device, dev)
#define spi_get_drvdata(s) ((s)->dev.data)
#define dev_get_drvdata(d) ((d)->data)
#define device_may_wakeup(d) allowed
#define pid_has_task(p, t) ((p)->live)
#define get_task_pid(p, t) ((p)->refs++, (p))
#define put_pid(p) do { if (p) assert(--(p)->refs >= 0); } while (0)
#define sysfs_emit sprintf
#define sysfs_notify(...) (++notify)
#define pm_wakeup_event(...) (++wake_events)
#define msecs_to_jiffies(x) (x)
#define time_after_eq(a, b) ((a) >= (b))
#define dev_err_ratelimited(...)
#define dev_warn_ratelimited(...)
#define dev_err(...)
#define usleep_range(...)
#define synchronize_irq(x) assert((x) == 158)
#define pinctrl_select_state(a,b) pins
#define mutex_lock(m) do { assert(!(m)->locked); (m)->locked = true; } while (0)
#define mutex_unlock(m) do { assert((m)->locked); (m)->locked = false; } while (0)
#define disable_irq_nosync(i) assert(++mask_depth == 1)
#define enable_irq(i) assert(--mask_depth == 0)
#define mod_delayed_work(w, d, t) ((d)->work.pending = true)
#define cancel_delayed_work(d) ((d)->work.pending = false)
#define cancel_delayed_work_sync(d) cancel_delayed_work(d)
static int enable_irq_wake(int irq) { assert(++wake_depth == 1); return 0; }
static int disable_irq_wake(int irq) { assert(--wake_depth == 0); return 0; }

/* DRIVER TYPES */

static u8 regs[256] = { [0xa3] = 0x36, [0x9f] = 0x83, [0xd1] = 0xa5 };
static u8 event[] = { 0, 0x26, 0, 0, 2, 88, 7, 238, 0 };
static int fts_transfer(struct fts_myron *ts, size_t len)
{
	u8 reg = ts->tx[0], *p = ts->rx + FTS_DATA_OFFSET;
	int n = ((int)ts->tx[2] << 8) | ts->tx[3];
	u16 crc;

	assert(!ts->suspended && ts->lock.locked);
	bus++;
	if (!ts->tx[1]) {
		assert(len == 8 && n == 1);
		regs[reg] = ts->tx[7];
		return 0;
	}
	assert(ts->tx[1] == 0xa0 && len == (size_t)n + 9);
	switch (reg) {
	case 0x01:
		assert(n == 3120);
		p[1] = 0x21; /* One valid TIC contact, independent of E1. */
		break;
	case 0xe1:
		assert(n == 9);
		e1_reads++;
		memcpy(p, event, sizeof(event));
		break;
	case 0xd3:
		assert(n == 26);
		break;
	default:
		assert(n == 1);
		p[0] = regs[reg];
	}
	crc = fts_myron_crc(p, n) ^ (reg == bad_crc);
	p[n] = crc;
	p[n + 1] = crc >> 8;
	return 0;
}
static void fts_release_all(struct fts_myron *ts) { ts->active = 0; }
static void fts_publish(struct fts_myron *ts, const struct fts_myron_frame *f)
{
	assert(ts->lock.locked && !ts->suspended && !ts->fod.running);
	reports++;
	ts->active = f->active;
}

/* DRIVER FUNCTIONS */

static void panel(struct fts_myron *ts, int type, bool early)
{
	struct panel_event_notification n = { type, { early } };

	fts_fod_panel(PANEL_EVENT_NOTIFICATION_PRIMARY, &n, ts);
}
static void mode(struct fts_myron *ts)
{
	ts->mode_work.work.pending = false;
	fts_fod_mode_work(&ts->mode_work.work);
}
static void status(struct device *dev, bool down)
{
	char buf[16];
	int x, y, state;

	assert(fod_press_status_show(dev, NULL, buf) > 0);
	assert(sscanf(buf, "%d,%d,%d", &x, &y, &state) == 3);
	assert(state == down);
	assert(x == (down ? (event[4] << 8) + event[5] : 0));
	assert(y == (down ? (event[6] << 8) + event[7] : 0));
}

static void subscribe(struct device *dev, struct pid *service, bool on)
{
	struct pid *saved = current;
	char buf[16];

	current = service;
	assert(fod_longpress_gesture_enabled_store(dev, NULL, on ? "1" : "0", 1) == 1);
	assert(fod_longpress_gesture_enabled_show(dev, NULL, buf) == 2);
	assert(!strcmp(buf, on ? "1\n" : "0\n"));
	current = saved;
}

int main(void)
{
	struct pid first = { true }, second = { true };
	struct pid sensor = { true }, replacement = { true };
	struct spi_device spi = { .irq = 158 };
	struct device *dev = &spi.dev;
	u8 tx[FTS_FRAME_LEN], rx[FTS_FRAME_LEN], report[FTS_MYRON_REPORT_LEN];
	struct fts_myron t = {
		.spi = &spi, .tx = tx, .rx = rx, .report = report, .irq_enabled = true,
		.geometry = { 0, 0, 119999, 260799, 100 }, .touch_dev = dev,
	};
	int before;

	dev->data = &t;
	current = &first;
	assert(!screen_off_fod);
	assert(fod_press_status_store(dev, NULL, "1", 1) == -ENODEV);
	assert(fts_write_byte(&t, 0xcf, 1) == -EPERM);
	assert(!fts_suspend(dev) && mask_depth && !bus);
	assert(!fts_resume(dev) && !mask_depth && !wake_depth);
	t.fod_ready = true;
	t.panel_cookie = &t;
	assert(fod_press_status_store(dev, NULL, "10", 2) == -EINVAL);
	assert(fod_press_status_store(dev, NULL, "1\n", 2) == 2);
	assert(fod_press_status_store(dev, NULL, "1", 1) == 1 && first.refs == 1);
	before = bus;
	panel(&t, DRM_PANEL_EVENT_BLANK_LP, true);
	mode(&t);
	assert(bus == before && !notify && !wake_depth);
	status(dev, false);
	fts_irq_thread(158, &t);
	assert(reports == 1 && t.active && !notify && !e1_reads);
	panel(&t, DRM_PANEL_EVENT_BLANK_LP, false);
	before = bus;
	mode(&t);
	assert(!t.fod.running && before == bus && !notify);
	assert(fod_longpress_gesture_enabled_store(dev, NULL, "2", 1) == -EINVAL);
	subscribe(dev, &sensor, true);
	subscribe(dev, &sensor, true);
	assert(sensor.refs == 1 && !notify);
	/* Freezable worker may not have had a chance to run before suspend. */
	assert(!fts_suspend(dev) && !mask_depth && wake_depth == 1 && !t.active);
	before = bus;
	fts_irq_thread(158, &t);
	assert(bus == before && mask_depth && !notify && wake_events == 1);
	assert(!fts_resume(dev) && !mask_depth && bus == before);
	fts_irq_thread(158, &t);
	status(dev, true);
	assert(notify == 1 && reports == 1 && e1_reads == 1);
	panel(&t, DRM_PANEL_EVENT_BLANK, false);
	mode(&t);
	assert(notify == 1 && t.fod.running && wake_depth == 1);
	event[8] = 1;
	fts_irq_thread(158, &t);
	status(dev, false);
	assert(notify == 2 && reports == 1 && !t.release_work.work.pending);
	panel(&t, DRM_PANEL_EVENT_UNBLANK, true);
	fts_irq_thread(158, &t);
	assert(reports == 2 && !wake_depth && !mask_depth && !t.fod_faults);
	assert(e1_reads == 2 && !regs[0xd0] && !regs[0xcf] && regs[0xd1] == 0xa5);
	puts("PASS P11U suspended IRQ deferral, AOD, DOWN/UP and first TIC on unblank");

	panel(&t, DRM_PANEL_EVENT_BLANK, false);
	mode(&t);
	event[8] = 0;
	fts_irq_thread(158, &t);
	status(dev, true);
	first.live = false;
	status(dev, false);
	current = &second;
	assert(fod_press_status_store(dev, NULL, "1", 1) == 1);
	assert(!first.refs && second.refs == 1 && notify == 4);
	status(dev, false);
	mode(&t);
	assert(!t.fod.running && !wake_depth && t.mode_work.work.pending);
	mode(&t);
	assert(t.fod.running && wake_depth);
	assert(fod_press_status_store(dev, NULL, "0", 1) == 1);
	assert(fod_press_status_store(dev, NULL, "1", 1) == 1);
	mode(&t);
	assert(!t.fod.running && !wake_depth && !t.fod_faults);
	mode(&t);
	/* A second quick rearm, this time with both mode workers frozen. */
	assert(fod_press_status_store(dev, NULL, "0", 1) == 1);
	assert(fod_press_status_store(dev, NULL, "1", 1) == 1);
	assert(!fts_suspend(dev) && t.fod.running && !mask_depth && wake_depth == 1);
	assert(!fts_resume(dev) && wake_depth == 1 && notify == 4);
	fts_irq_thread(158, &t);
	jiffies = t.release_at - 1;
	fts_fod_release_work(&t.release_work.work);
	status(dev, true);
	jiffies++;
	fts_fod_release_work(&t.release_work.work);
	status(dev, false);
	assert(t.fod_faults == 1 && !wake_depth && !mask_depth && notify == 6);
	puts("PASS P11U HAL restart, coalesced rearm, lost UP and PID lifetime");

	/* The one-shot sensor disables its own subscription after a DOWN.
	 * It must not clear the HAL's independent authentication request.
	 */
	subscribe(dev, &sensor, false);
	assert(!sensor.refs && second.refs == 1);
	subscribe(dev, &sensor, true);
	mode(&t);
	assert(t.fod.running && wake_depth);
	event[5] = 60; /* Off-center x=572, y=2001. Never substitute the icon. */
	event[7] = 209;
	fts_irq_thread(158, &t);
	status(dev, true);
	subscribe(dev, &sensor, false);
	assert(!t.fod.x && !t.fod.y);
	mode(&t);
	status(dev, false);
	assert(!t.fod.running && !wake_depth && !sensor.refs && second.refs == 1);
	subscribe(dev, &sensor, true);
	mode(&t);
	sensor.live = false;
	mode(&t);
	assert(!t.fod.running && !wake_depth);
	assert(fod_press_status_store(dev, NULL, "0", 1) == 1);
	subscribe(dev, &replacement, true);
	mode(&t);
	assert(!t.fod.running && !sensor.refs && !second.refs && notify == 8);
	assert(fod_press_status_store(dev, NULL, "1", 1) == 1);
	mode(&t);
	assert(t.fod.running && wake_depth && notify == 8);
	puts("PASS P11U separate sensors.xiaomi.v2 one-shot, service turnover and HAL gate");

	panel(&t, DRM_PANEL_EVENT_UNBLANK, false);
	panel(&t, DRM_PANEL_EVENT_BLANK, false);
	mode(&t);
	assert(!t.fod.running && t.mode_work.work.pending);
	mode(&t);
	assert(t.fod.running && wake_depth);
	bad_crc = 0xd3;
	fts_irq_thread(158, &t);
	assert(!wake_depth && mask_depth && notify == 8 && t.restore_pending);
	bad_crc = -1;
	fts_recover_work(&t.recover.work);
	assert(!mask_depth && !t.restore_pending && reports == 2);
	panel(&t, DRM_PANEL_EVENT_UNBLANK, false);
	panel(&t, DRM_PANEL_EVENT_BLANK, false);
	mode(&t);
	assert(!fts_suspend(dev) && wake_depth);
	pins = -EIO;
	before = bus;
	assert(fts_resume(dev) == -EIO && !wake_depth && mask_depth && bus == before);
	fts_recover_work(&t.recover.work);
	assert(t.retry_pins && mask_depth && bus == before);
	pins = 0;
	fts_recover_work(&t.recover.work);
	assert(!t.retry_pins && !mask_depth && !fts_fod_dirty(&t.fod) && reports == 2);
	panel(&t, DRM_PANEL_EVENT_UNBLANK, false);
	panel(&t, DRM_PANEL_EVENT_BLANK, false);
	regs[0xcf] = 0x80;
	mode(&t);
	assert(!wake_depth && !mask_depth && regs[0xcf] == 0x80 && t.fod.fault);
	assert(fod_press_status_store(dev, NULL, "0", 1) == 1 && !second.refs);
	subscribe(dev, &replacement, false);
	assert(!replacement.refs);
	puts("PASS P11U SPI CRC, pinctrl rollback, stale drain and foreign CF refusal");
	return 0;
}
