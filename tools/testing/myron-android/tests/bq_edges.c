// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint64_t u64;
struct work_struct { int id; };
struct delayed_work { struct work_struct work; };
struct mutex { bool held; };
struct notifier_block { int dummy; };
struct device { const char *name, *of_node; struct device *parent; void *data; int locked; };
struct power_supply { struct device dev; bool removing, initialized; };
union power_supply_propval { int intval; const char *strval; };
enum { POWER_SUPPLY_PROP_MODEL_NAME, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_ONLINE };
enum { POWER_SUPPLY_STATUS_UNKNOWN, CHARGING, DISCHARGING, PAUSED, FULL };
enum { NOTIFY_DONE, NOTIFY_OK, PSY_EVENT_PROP_CHANGED };
#define NSEC_PER_SEC 1000000000ULL
#define HZ 250
#define READ_ONCE(x) (x)
#define dev_name(d) ((d)->name)
#define dev_get_drvdata(d) ((d)->data)
#define dev_info_ratelimited(...)
#define dev_info(...)
#define dev_warn(...)
#define of_device_is_compatible(node, compat) ((node) && !strcmp(node,compat))
#define device_trylock(d) ((d)->locked ? false : (++(d)->locked, true))
#define device_unlock(d) assert((d)->locked-- == 1)
#define mutex_lock(m) do { assert(!(m)->held); (m)->held = true; } while (0)
#define mutex_unlock(m) do { assert((m)->held); (m)->held = false; } while (0)
#define ktime_get_boottime_ns() now
#define system_freezable_wq 1
#define container_of(ptr,t,name) ((t *)((char *)(ptr) - offsetof(t,name)))
#define to_delayed_work(ptr) container_of(ptr,struct delayed_work,work)
/* DRIVER TYPES */
static struct myron_bq gauge;
static struct device dev = { .data = &gauge };
static struct device parent = { .of_node = "mca,business_charger" };
static struct power_supply usb = { .initialized = true, .dev = { .name="usb", .parent=&parent } };
static struct power_supply battery;
static const char *model = "myron-mca-readonly";
static int phase, online, reads, changes, expedited, inject, error, dropped, in_event;
static int ticks = -1;
static u64 now = NSEC_PER_SEC;
static int power_supply_get_property_direct(struct power_supply *p, int prop,
					    union power_supply_propval *v)
{
	assert(in_event && !gauge.lock.held && p == &usb && p->dev.locked);
	if (prop == POWER_SUPPLY_PROP_MODEL_NAME) v->strval = model;
	else if (prop == POWER_SUPPLY_PROP_STATUS) v->intval = phase;
	else v->intval = online;
	return 0;
}
static void power_supply_unreg_notifier(struct notifier_block *nb)
{
	assert(nb == &gauge.supplier_nb && !dropped);
	dropped++;
}
static void power_supply_changed(struct power_supply *p)
{
	assert(!gauge.lock.held && !in_event && p == &battery);
	changes++;
}
static void mod_delayed_work(int wq, struct delayed_work *poll, int delay)
{
	assert(gauge.lock.held && wq == 1 && poll == &gauge.poll && !delay);
	ticks = 0;
	expedited++;
}
static void queue_delayed_work(int wq, struct delayed_work *poll, int delay)
{
	assert(!gauge.lock.held && wq == 1 && poll == &gauge.poll);
	if (ticks == -1) ticks = delay;
}
static void update(int new_state);
static int sample_read(struct i2c_client *client, struct bq_sample *sample)
{
	assert(!gauge.lock.held && !in_event);
	reads++;
	if (inject) { update(inject); inject = 0; }
	sample->ua = 200000;
	sample->fcc = 6000000;
	return error;
}
/* DRIVER FUNCTIONS */
static void update(int new_state)
{
	phase = new_state;
	in_event++;
	bq_input_event(&gauge.supplier_nb, PSY_EVENT_PROP_CHANGED, &usb);
	in_event--;
	assert(!usb.dev.locked && !gauge.lock.held);
}
static void poll_once(int expected)
{
	assert(ticks == 0);
	ticks = -1;
	bq_poll(&gauge.poll.work);
	assert(ticks == expected * HZ);
}
int main(void)
{
	gauge.psy = &battery;
	gauge.input_state = -ENODEV;
	ticks = 0;
	update(DISCHARGING);
	assert(!expedited && !reads);
	poll_once(10);
	assert(changes == 1 && reads == 1);
	assert(!bq_input_event(&gauge.supplier_nb, PSY_EVENT_PROP_CHANGED, &battery));
	assert(!bq_input_event(&gauge.supplier_nb, 99, &usb));
	model = "other";
	update(CHARGING);
	model = "myron-mca-readonly";
	for (int i = 0; i < 200; i++) update(DISCHARGING);
	assert(!expedited && reads == 1);
	update(CHARGING);
	for (int i = 0; i < 200; i++) update(CHARGING);
	assert(ticks == 0 && expedited == 1 && reads == 1);
	now += 3 * NSEC_PER_SEC;
	bq_resume(&dev);
	assert(expedited == 1 && reads == 1);
	poll_once(10);
	assert(changes == 2 && reads == 2);
	update(PAUSED);
	update(CHARGING);
	update(FULL);
	assert(expedited == 2 && reads == 2);
	inject = DISCHARGING;
	poll_once(0);
	assert(!gauge.refresh_at_ns && gauge.input_changed);
	poll_once(10);
	assert(changes == 4 && reads == 4);
	puts("PASS read-only gauge edges, same sample notification, burst coalescing and in-flight unplug");
	update(CHARGING);
	error = -EIO;
	inject = PAUSED;
	poll_once(2);
	update(DISCHARGING);
	update(CHARGING);
	assert(reads == 5 && ticks == 2*HZ && changes == 5 && !gauge.valid);
	now += 2 * NSEC_PER_SEC;
	bq_resume(&dev);
	error = 0;
	poll_once(10);
	assert(gauge.valid && changes == 6);
	online = 1;
	update(POWER_SUPPLY_STATUS_UNKNOWN);
	poll_once(10);
	online = 0;
	update(POWER_SUPPLY_STATUS_UNKNOWN);
	poll_once(10);
	assert(reads == 8 && changes == 8);
	bq_drop_notifier(&gauge);
	assert(dropped == 1);
	puts("PASS read-only gauge retry interval, resume, stale supply expiry and unregister");
}
