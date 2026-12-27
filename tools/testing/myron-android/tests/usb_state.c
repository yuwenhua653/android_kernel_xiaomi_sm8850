// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define MAIN_BUCK_CHARGER 0
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define power_supply_get_drvdata(psy) ((psy)->data)
struct device { int unused; };
struct power_supply_desc { int type; };
struct power_supply { struct power_supply_desc *desc; void *data; int refs, events; };
union power_supply_propval { int intval; const char *strval; };
struct device_attribute { int prop; };
struct power_supply_attr { struct device_attribute dev_attr; const char *prop_name; };
struct kobj_uevent_env { int n; };
static struct power_supply_attr power_supply_attrs[256];
static int power_supply_format_property(struct device *, bool, struct device_attribute *, char *);
#define add_uevent_var(env, ...) ((env)->n++, 0)

static struct power_supply battery, usb1, usb2, wireless, *usb;
static bool have_battery = true, have_wireless;
static int wireless_reads, wireless_online, cable = 1, cable_error;
static int soc = 50, fg_ready = 1, temp_error, done;
static struct power_supply *power_supply_get_by_name(const char *name)
{
	struct power_supply *psy;
	if (!strcmp(name, "battery"))
		psy = have_battery ? &battery : NULL;
	else if (!strcmp(name, "usb"))
		psy = usb;
	else {
		assert(!strcmp(name, "wireless"));
		wireless_reads++;
		psy = have_wireless ? &wireless : NULL;
	}
	if (psy)
		psy->refs++;
	return psy;
}
static void power_supply_put(struct power_supply *psy) { assert(psy->refs-- == 1); }
static void power_supply_changed(struct power_supply *psy) { psy->events++; }
static int set_read(int *out, int v, int rc) { *out = v; return rc; }
#define mca_strategy_func_get_status(t, p, v) set_read(v, cable, cable_error)
#define platform_class_buckchg_ops_get_bus_volt(r, v) set_read(v, 5000000, 0)
#define platform_class_buckchg_ops_get_bus_curr(r, v) set_read(v, 340000, 0)
#define platform_class_buckchg_ops_get_input_curr_lmt(r, v) set_read(v, 1200, 0)
#define platform_class_buckchg_ops_get_chg_type(r, v) set_read(v, 0, -EAGAIN)
#define strategy_class_fg_ops_get_temperature(v) set_read(v, 230, temp_error)
#define strategy_class_fg_ops_get_voltage(v) set_read(v, 3876, 0)
#define strategy_class_fg_ops_get_current(v) set_read(v, -300000, 0)
#define strategy_class_fg_get_health(v) set_read(v, 1, 0)
#define strategy_class_fg_get_rm(v) set_read(v, 3500000, 0)
#define strategy_class_fg_get_fcc(v) set_read(v, 7000000, 0)
#define strategy_class_fg_get_dc(v) set_read(v, 7000000, 0)
#define strategy_class_fg_ops_get_cyclecount(v) set_read(v, 123, 0)
#define strategy_class_fg_get_model_name(v) (-ETIMEDOUT)
#define strategy_class_fg_ops_is_init_ok() fg_ready
#define strategy_class_fg_ops_get_soc() soc
#define strategy_class_fg_ops_get_charging_done() done
struct mca_votable { bool locked, enabled; int value; };
static struct mca_votable vote;
#define mca_find_votable(n) (&vote)
#define mca_lock_votable(v) do { assert(!(v)->locked); (v)->locked = true; } while (0)
#define mca_unlock_votable(v) do { assert((v)->locked); (v)->locked = false; } while (0)
#define mca_is_client_vote_enabled_locked(v, n) (assert((v)->locked), (v)->enabled)
#define mca_get_client_vote_locked(v, n) (assert((v)->locked && (v)->enabled), (v)->value)

/* DRIVER TYPES */

static int batt_psy_get_prop(struct power_supply *psy, enum power_supply_property prop,
			     union power_supply_propval *value);
static int power_supply_get_property(struct power_supply *psy, enum power_supply_property prop,
				     union power_supply_propval *value)
{
	if (psy == &battery)
		return batt_psy_get_prop(psy, prop, value);
	assert(psy->refs == 1);
	if (psy == &wireless)
		return set_read(&value->intval, wireless_online, 0);
	assert(psy == usb);
	return usb_psy_get_prop(psy, prop, value);
}

/* DRIVER FUNCTIONS */

static void balanced(void)
{
	assert(!vote.locked && !battery.refs && !usb1.refs && !usb2.refs && !wireless.refs);
}

static void sample(enum power_supply_property prop, int rc, int expected)
{
	union power_supply_propval out = { .intval = -333 };
	assert(batt_psy_get_prop(&battery, prop, &out) == rc);
	assert(out.intval == (rc ? -333 : expected));
	balanced();
}

static bool sent[256];
static int power_supply_format_property(struct device *dev, bool uevent,
					struct device_attribute *attr, char *buf)
{
	union power_supply_propval out;
	int rc = batt_psy_get_prop(&battery, attr->prop, &out);
	if (rc)
		return rc;
	sent[attr->prop] = true;
	return snprintf(buf, 32, "%d\n", out.intval);
}

static void event(void)
{
	struct kobj_uevent_env env = {};
	char buf[32];
	memset(sent, 0, sizeof(sent));
	for (size_t i = 0; i < sizeof(batt_psy_props) / sizeof(*batt_psy_props); i++) {
		int prop = batt_psy_props[i];
		power_supply_attrs[prop].dev_attr.prop = prop;
		assert(!add_prop_uevent(NULL, &env, prop, buf));
	}
	assert(env.n && sent[POWER_SUPPLY_PROP_CAPACITY] && sent[POWER_SUPPLY_PROP_STATUS]);
	assert(!sent[POWER_SUPPLY_PROP_MODEL_NAME] && !sent[POWER_SUPPLY_PROP_CHARGE_TYPE]);
	assert(sent[POWER_SUPPLY_PROP_TEMP] == !temp_error);
	balanced();
}

int main(void)
{
	struct batt_psy_info bat = { .batt_psy = &battery };
	struct power_supply_desc desc = {};
	struct usb_psy_info port = { .usb_psy = &usb1, .usb_psy_desc = &desc };
	union power_supply_propval out = { .intval = -333 };
	battery.data = &bat;
	usb1.data = usb2.data = &port;
	usb1.desc = usb2.desc = &desc;

	fg_ready = 0;
	sample(POWER_SUPPLY_PROP_CAPACITY, -ENODATA, 0);
	fg_ready = 1;
	sample(POWER_SUPPLY_PROP_CAPACITY, 0, 50);
	sample(POWER_SUPPLY_PROP_VOLTAGE_NOW, 0, 3876000);
	sample(POWER_SUPPLY_PROP_CURRENT_NOW, 0, -300000);
	sample(POWER_SUPPLY_PROP_STATUS, -ENODEV, 0);
	usb = &usb1;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_CHARGING);
	assert(!wireless_reads);
	vote.value = 1;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_CHARGING);
	vote.enabled = true;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_DISCHARGING);
	vote.value = -EINVAL;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_CHARGING);
	soc = 100;
	done = 1;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_FULL);
	soc = 101;
	sample(POWER_SUPPLY_PROP_STATUS, -ENODATA, 0);
	sample(POWER_SUPPLY_PROP_CAPACITY, -ENODATA, 0);
	soc = 55;
	temp_error = -EIO;
	sample(POWER_SUPPLY_PROP_TEMP, -ENODATA, 0);
	event();
	temp_error = 0;
	event();
	assert(!wireless_reads);

	business_usb_psy_event_process(&port);
	assert(usb1.events == 1 && battery.events == 1);
	business_charger_update_usb_psy(XM_CHARGER_TYPE_PPS, &port);
	assert(usb1.events == 2 && battery.events == 2);
	assert(port.usb_type == POWER_SUPPLY_USB_TYPE_PD_PPS && desc.type == POWER_SUPPLY_TYPE_USB_PD);
	have_battery = false;
	business_usb_psy_event_process(&port);
	assert(usb1.events == 3 && battery.events == 2);
	have_battery = true;
	usb = NULL;
	sample(POWER_SUPPLY_PROP_STATUS, -ENODEV, 0);
	sample(POWER_SUPPLY_PROP_CAPACITY_LEVEL, 0, POWER_SUPPLY_CAPACITY_LEVEL_NORMAL);
	usb = port.usb_psy = &usb2;
	cable = 0;
	sample(POWER_SUPPLY_PROP_STATUS, -ENODEV, 0);
	have_wireless = true;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_DISCHARGING);
	wireless_online = 1;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_CHARGING);
	cable = 2;
	sample(POWER_SUPPLY_PROP_STATUS, -ENODATA, 0);
	assert(usb_psy_get_prop(usb, POWER_SUPPLY_PROP_PRESENT, &out) == -ENODATA);
	assert(out.intval == -333);
	cable = 1;
	cable_error = -EIO;
	sample(POWER_SUPPLY_PROP_STATUS, -ENODATA, 0);
	cable_error = 0;
	assert(!usb_psy_get_prop(usb, POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, &out));
	assert(out.intval == 1200000);
	sample(POWER_SUPPLY_PROP_VOLTAGE_MAX, -ENODATA, 0);
	sample(POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX, -ENODATA, 0);
	bat.fake_power = 1;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_CHARGING);
	usb = NULL;
	sample(POWER_SUPPLY_PROP_STATUS, 0, POWER_SUPPLY_STATUS_UNKNOWN);
	puts("PASS native USB and battery updates, supplier rebind, suspend votes and partial uevents");
}
