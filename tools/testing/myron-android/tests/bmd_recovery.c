/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
struct device_node { int unused; };
struct device { struct device_node *of_node; };
struct platform_device { struct device dev; void *data; };
struct mutex { bool held; };
struct work_struct { void (*fn)(struct work_struct *); };
struct delayed_work { struct work_struct work; bool pending; unsigned int ms; };
#define mutex_init(m) ((m)->held = false)
#define mutex_lock(m) do { assert(!(m)->held); (m)->held = true; } while (0)
#define mutex_unlock(m) do { assert((m)->held); (m)->held = false; } while (0)
#define smp_store_release(p,v) (*(p) = (v))
#define smp_load_acquire(p) (*(p))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define INIT_DELAYED_WORK(d,f) ((d)->work.fn = (f))
#define msecs_to_jiffies(t) (t)
#define mod_delayed_work(q,d,t) arm(d,t)
#define schedule_delayed_work(d,t) do { if (!(d)->pending) arm(d,t); } while (0)
#define platform_get_drvdata(p) ((p)->data)
#define platform_set_drvdata(p,v) ((p)->data = (v))
#define devm_kzalloc(dev,n,flags) memset(&bmd, 0, (n))
#define mca_log_err(...) ((void)0)
#define mca_parse_dts_u32_array(node,key,dst,n) (memcpy(dst, schemes, sizeof(schemes)), 0)
#define mca_parse_dts_u32(node,key,dst,def) (*(dst) = fg_type)
#define platform_class_buckchg_ops_get_online(role,v) (*(v) = cable)
#define platform_class_wireless_is_present(role,v) (*(v) = 0)
#define btb_sysfs_create_group(dev) (0)
#define mca_sysfs_remove_link_group(...) (removed++)
#define of_get_named_gpio(node,key,idx) (gpio_number)
#define GPIOF_IN 1
#define EPROBE_DEFER 517
#define devm_iio_channel_get(dev,key) ((struct iio_channel *)(intptr_t)-EPROBE_DEFER)
#define IS_ERR(p) ((intptr_t)(p) < 0)
#define PTR_ERR(p) ((intptr_t)(p))
#define iio_read_channel_processed(chan,out) (assert(0), -EIO)
enum { MIEVENT_STATE_END, CHARGE_DFX_BATTERY_MISSING, CHARGE_DFX_DUAL_BATTERY_MISSING };

/* DRIVER TYPES */
static struct mca_bmd_dev bmd;
static struct device_node node;
static struct platform_device pdev = { .dev.of_node = &node };
static int schemes[MAX_BTB], fg_type, cable, fg[MAX_BTB], gpio_number, gpio_rc, level;
static int requests, reads, samples, missing_events, fake_events, faults, clears, removed, cancels;
static int (*process)(int, int, void *);
static int (*get)(int, void *, void *);

static void arm(struct delayed_work *d, unsigned int ms)
{
	assert(!bmd.stopped && d->work.fn);
	d->pending = true;
	d->ms = ms;
}

static void cancel_delayed_work_sync(struct delayed_work *d)
{
	assert(!bmd.lock.held && bmd.stopped);
	d->pending = false;
	cancels++;
}

static int devm_gpio_request_one(struct device *dev, int gpio, int flags, const char *name)
{
	assert(gpio == gpio_number && gpio >= 0 && flags == GPIOF_IN);
	requests++;
	return gpio_rc;
}

static int gpio_get_value_cansleep(int gpio)
{
	assert(gpio == gpio_number && gpio >= 0 && !gpio_rc && requests);
	reads++;
	return level;
}

static int strategy_class_fg_is_chip_ok(void) { samples++; return fg[0]; }
static int strategy_class_fg_dual_is_chip_ok(int idx) { samples++; return fg[idx]; }

static int mca_strategy_ops_register(unsigned type, int (*fn)(int,int,void *),
				    int (*getter)(int,void *,void *), void *set, void *data)
{
	assert(type == STRATEGY_FUNC_TYPE_BMD && data == &bmd && !process && !get);
	assert(bmd.monitor_bmd_work.work.fn && bmd.batt_missing);
	process = fn;
	get = getter;
	return 0;
}

static int mca_strategy_ops_unregister(unsigned type, void *data)
{
	assert(type == STRATEGY_FUNC_TYPE_BMD && data == &bmd && process && get);
	assert(!bmd.lock.held && bmd.stopped);
	process = NULL;
	get = NULL;
	return 0;
}

static u32 missing(void)
{
	u32 v = UINT32_MAX;
	assert(get && !get(STRATEGY_STATUS_TYPE_BMD_BATT_MISSING, &v, &bmd));
	assert(v <= 1);
	return v;
}

static void mca_event_block_notify(unsigned type, unsigned long event, void *p)
{
	assert(!bmd.lock.held && !bmd.stopped && p);
	if (event == MCA_EVENT_BATT_BTB_CHANGE) {
		assert(type == MCA_EVENT_TYPE_HW_INFO && *(bool *)p == missing());
		missing_events++;
	} else {
		assert(type == MCA_EVENT_TYPE_BATTERY_INFO && event == MCA_EVENT_BATTERY_FAKE_POWER);
		assert(*(int *)p == bmd.fake_batt);
		fake_events++;
	}
}

static void mca_charge_mievent_report(int id, int *v, int n)
{
	assert(missing() && !bmd.lock.held);
	if (fg_type == MCA_BMD_DUAL_FG)
		assert(id == CHARGE_DFX_DUAL_BATTERY_MISSING && n == 1 && *v == (fg[0] > 0));
	else
		assert(id == CHARGE_DFX_BATTERY_MISSING && !v && !n);
	faults++;
}

static void mca_charge_mievent_set_state(int state, int id)
{
	assert(!missing() && !bmd.lock.held && state == MIEVENT_STATE_END);
	clears++;
}

/* DRIVER FUNCTIONS */
#line 1 "bmd-recovery"
static void probe(int dual)
{
	schemes[0] = IIC_SCHEME;
	schemes[1] = dual ? IIC_SCHEME : GPIO_SCHEME;
	fg_type = dual;
	fg[0] = fg[1] = 1;
	cable = 1;
	level = requests = reads = samples = 0;
	missing_events = fake_events = faults = clears = removed = cancels = 0;
	assert(!mca_bmd_probe(&pdev) && missing());
}

static void tick(unsigned int ms)
{
	struct delayed_work *d = &bmd.monitor_bmd_work;
	assert(d->pending && d->ms == ms);
	d->pending = false;
	d->work.fn(&d->work);
	assert(!bmd.lock.held);
}

static void stop(void)
{
	int old = samples, reports = missing_events + fake_events;
	struct delayed_work *d = &bmd.monitor_bmd_work;
	mca_bmd_stop(&pdev);
	mca_bmd_stop(&pdev);
	assert(bmd.stopped && !process && !get && cancels == 1 && removed == 1);
	assert(!d->pending);
	mca_bmd_process_event(MCA_EVENT_USB_CONNECT, 1, &bmd);
	mca_bmd_process_event(MCA_EVENT_BMD_RESAMPLE, 0, &bmd);
	d->work.fn(&d->work);
	assert(!d->pending && samples == old && reports == missing_events + fake_events);
}

int main(void)
{
	schemes[0] = ADC_SCHEME;
	assert(mca_bmd_probe(&pdev) == -EPROBE_DEFER);
	assert(!process && !get && !bmd.monitor_bmd_work.pending);

	gpio_number = 7;
	probe(0);
	fg[0] = -EAGAIN;
	tick(DELAY_REPORT_BMD_STS_MS);
	assert(missing() && missing_events == 1 && faults == 1 && !fake_events);
	fg[0] = 0;
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(missing() && missing_events == 1 && faults == 1);
	fg[0] = 1;
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	tick(BMD_ATTACHED_POLL_MS);
	assert(!missing() && missing_events == 2 && clears == 1);
	level = -EIO;
	tick(BMD_ATTACHED_POLL_MS);
	assert(missing() && missing_events == 3 && !fake_events);
	level = 1;
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(missing() && missing_events == 3 && faults == 2);
	level = 0;
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(!missing() && missing_events == 4 && clears == 2);
	/* Explicit cable replay must not duplicate a fault or recovery report. */
	assert(!process(MCA_EVENT_USB_DISCONNECT, 0, &bmd));
	tick(0);
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(!bmd.attached && missing_events == 5 && clears == 2);
	assert(!process(MCA_EVENT_USB_CONNECT, 1, &bmd));
	tick(0);
	tick(BMD_ATTACHED_POLL_MS);
	assert(bmd.attached && missing_events == 6 && clears == 2);
	/* Two late consumers coalesce into one replay without a cable change. */
	assert(!process(MCA_EVENT_BMD_RESAMPLE, 0, &bmd));
	assert(!process(MCA_EVENT_BMD_RESAMPLE, 0, &bmd));
	tick(0);
	tick(BMD_ATTACHED_POLL_MS);
	assert(!missing() && bmd.attached && missing_events == 7 && clears == 2);
	level = 1;
	assert(!process(MCA_EVENT_BMD_RESAMPLE, 0, &bmd));
	tick(0);
	assert(missing() && bmd.attached && !bmd.poll_unplugged && missing_events == 8);
	stop();

	/* PMIC GPIO provider arrives only after the fast retries have expired. */
	gpio_number = -EPROBE_DEFER;
	probe(0);
	tick(DELAY_REPORT_BMD_STS_MS);
	assert(missing() && !requests && !reads);
	gpio_number = 8;
	gpio_rc = -EBUSY;
	for (int i = 0; i < BMD_STARTUP_RETRIES; i++)
		tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(!bmd.retries && requests && !reads && missing_events == 1);
	gpio_rc = 0;
	tick(BMD_ATTACHED_POLL_MS);
	assert(!missing() && reads == 1 && missing_events == 2);
	tick(BMD_ATTACHED_POLL_MS);
	assert(!missing() && reads == 2 && missing_events == 2);
	stop();

	probe(MCA_BMD_DUAL_FG);
	fg[1] = -EIO;
	tick(DELAY_REPORT_BMD_STS_MS);
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(missing() && missing_events == 1 && bmd.fake_batt && fake_events == 1);
	fg[1] = 1;
	tick(MONITOR_HEARTBEAT_TIMER_MS);
	assert(!missing() && missing_events == 2 && !bmd.fake_batt && fake_events == 2);
	stop();
	puts("PASS BMD startup, delayed FG/GPIO, fault recovery, coherent replay and stop");
}
