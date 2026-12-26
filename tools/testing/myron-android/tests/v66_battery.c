/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define MR_FRESH_MS 15000U
#define MR_MAX_BUS_UA 15000000U
#define READ_ONCE(x) (x)
#define fallthrough __attribute__((fallthrough))
#define mutex_lock(x) assert(!(*(x))++)
#define mutex_unlock(x) assert((*(x))-- == 1)
#define spin_lock_irqsave(l,f) do { (f)=0; mutex_lock(l); } while (0)
#define spin_unlock_irqrestore(l,f) mutex_unlock(l)
enum power_supply_property {
 POWER_SUPPLY_PROP_MODEL_NAME, POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_STATUS,
 POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_PRESENT,
 POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_CHARGE_COUNTER,
 POWER_SUPPLY_PROP_CHARGE_FULL, POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, POWER_SUPPLY_PROP_USB_TYPE
};
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
 POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING, POWER_SUPPLY_STATUS_FULL };
enum { POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_PD };
union power_supply_propval { int intval; const char *strval; };
struct device { const char *name, *of_node; struct device *parent; int locked; };
struct power_supply { struct device dev; bool removing, initialized; void *data; };
#define dev_name(x) ((x)->name)
#define of_device_is_compatible(x,y) (!strcmp(x,y))
#define power_supply_get_drvdata(p) ((p)->data)
static bool device_trylock(struct device *d) {
 if(d->locked) return false;
 d->locked=1; return true;
}
#define device_unlock(d) mutex_unlock(&(d)->locked)
static u64 now;
static u64 mr_now_ms(void) { return now; }
/* DRIVER TYPES */
struct myron_bq { int lock; struct bq_sample sample; bool valid; };
static int power_supply_get_property_direct(struct power_supply *, enum power_supply_property, union power_supply_propval *);
static int power_supply_for_each_psy(void *,int (*)(struct power_supply *,void *));
/* DRIVER FUNCTIONS */
static struct device parent = { .of_node="mca,business_charger" };
static struct mr_device m;
static struct myron_bq b;
static struct power_supply usb = { .dev={ .name="usb", .parent=&parent }, .initialized=true, .data=&m };
static struct power_supply bat = { .dev={ .name="battery" }, .initialized=true, .data=&b };
static int reads, walks, other;
static int power_supply_get_property_direct(struct power_supply *p, enum power_supply_property prop, union power_supply_propval *v)
{
 assert(p==&usb && p->dev.locked && !p->removing && !b.lock);
 reads++;
 if (other) { assert(prop==POWER_SUPPLY_PROP_MODEL_NAME); v->strval="other"; return 0; }
 return mr_supply_get(p,prop,v);
}
static int power_supply_for_each_psy(void *v,int (*fn)(struct power_supply *,void *))
{
 assert(!b.lock && !m.lock && !fn(&bat,v));
 walks++;
 return fn(&usb,v);
}
static int status(int ua, int online, unsigned raw)
{
 union power_supply_propval v;
 b.sample.ua=ua;
 m.supply.online=online;
 m.supply.status=mr_status(online,raw);
 assert(!bq_get(&bat,POWER_SUPPLY_PROP_STATUS,&v));
 assert(!m.lock && !b.lock);
 return v.intval;
}
int main(void)
{
 union power_supply_propval v;
 m.supply.valid=m.link_up=true;
 m.supply.expires_ms=15000;
 assert(status(400000,1,3)==POWER_SUPPLY_STATUS_UNKNOWN && !walks);
 b.valid=true;
 b.sample.soc=50;
 assert(status(400000,1,3)==POWER_SUPPLY_STATUS_CHARGING);
 assert(status(-200000,1,3)==POWER_SUPPLY_STATUS_NOT_CHARGING);
 int old=walks;
 assert(!bq_get(&bat,POWER_SUPPLY_PROP_CURRENT_NOW,&v) && v.intval==-200000 && walks==old);
 assert(status(-200000,0,6)==POWER_SUPPLY_STATUS_DISCHARGING);
 assert(status(400000,0,7)==POWER_SUPPLY_STATUS_UNKNOWN);
 assert(status(0,1,7)==POWER_SUPPLY_STATUS_NOT_CHARGING);
 assert(status(400000,1,6)==POWER_SUPPLY_STATUS_UNKNOWN);
 assert(status(0,1,5)==POWER_SUPPLY_STATUS_NOT_CHARGING);
 b.sample.soc=100;
 assert(status(0,1,5)==POWER_SUPPLY_STATUS_FULL);
 assert(status(-120000,1,0)==POWER_SUPPLY_STATUS_NOT_CHARGING);
 m.supply.input_limit_ua=mr_input_limit(1,1500);
 assert(!mr_supply_get(&usb,POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,&v) && v.intval==1500000);
 assert(mr_input_limit(0,100)==-ENODATA && mr_input_limit(1,UINT32_MAX)==-ENODATA);
 assert(mr_input_limit(1,15001)==-ENODATA && mr_input_limit(1,0)==0);
 assert(mr_usb_type(0,11)==0 && mr_usb_type(1,11)==POWER_SUPPLY_USB_TYPE_PD);
 assert(mr_usb_type(1,12)==0 && mr_usb_type(1,3)==0);
 m.supply.usb_type=mr_usb_type(1,11);
 assert(!mr_supply_get(&usb,POWER_SUPPLY_PROP_USB_TYPE,&v) && v.intval==POWER_SUPPLY_USB_TYPE_PD);
 now=14999;
 assert(status(450000,1,3)==POWER_SUPPLY_STATUS_CHARGING);
 now++;
 assert(status(450000,1,3)==POWER_SUPPLY_STATUS_UNKNOWN);
 assert(mr_supply_get(&usb,POWER_SUPPLY_PROP_USB_TYPE,&v)==-ENODATA);
 now=0;
 m.link_up=false;
 assert(status(450000,1,3)==POWER_SUPPLY_STATUS_UNKNOWN);
 m.link_up=true;
 old=reads;
 usb.dev.locked=1; status(1,1,3); assert(usb.dev.locked);
 usb.dev.locked=0; usb.removing=true; status(1,1,3);
 usb.removing=false; usb.initialized=false; status(1,1,3);
 usb.initialized=true; parent.of_node="unrelated"; status(1,1,3);
 assert(old==reads && !usb.dev.locked);
 parent.of_node="mca,business_charger"; other=1;
 assert(status(-200000,1,3)==POWER_SUPPLY_STATUS_DISCHARGING && reads==old+1);
 puts("PASS battery/USB net direction, termination, phase conflict, expiry, removal and limit units");
}
