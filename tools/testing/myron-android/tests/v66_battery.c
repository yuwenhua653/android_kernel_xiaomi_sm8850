/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#define MR_PROPERTIES 6
#define MR_MAX_BUS_UV 60000000U
#define MR_EXTRA_RUNNING 1
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define MR_FRESH_MS 15000U
#define MR_MAX_BUS_UA 15000000U
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
enum { POWER_SUPPLY_TYPE_USB = 4, POWER_SUPPLY_TYPE_USB_PD = 9 };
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
struct mr_device;
static void mr_queue_notify(struct mr_device *);
static void mr_extra_stop(struct mr_device *,int);
static void mr_invalidate(struct mr_device *);
/* DRIVER TYPES */
struct myron_bq { int lock; struct bq_sample sample; bool valid; };
static void mr_queue_notify(struct mr_device *d) { }
static void mr_extra_stop(struct mr_device *d,int err) { }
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
 usb.dev.locked=1; assert(status(1,1,3)==POWER_SUPPLY_STATUS_UNKNOWN); assert(usb.dev.locked);
 usb.dev.locked=0; usb.removing=true; assert(status(1,1,3)==POWER_SUPPLY_STATUS_UNKNOWN);
 usb.removing=false; usb.initialized=false; assert(status(1,1,3)==POWER_SUPPLY_STATUS_UNKNOWN);
 usb.initialized=true; parent.of_node="unrelated"; assert(status(1,1,3)==POWER_SUPPLY_STATUS_UNKNOWN);
 assert(old==reads && !usb.dev.locked);
 parent.of_node="mca,business_charger"; other=1;
 assert(status(-200000,1,3)==POWER_SUPPLY_STATUS_DISCHARGING && reads==old+1);
 struct mr_cache c={0};
 struct mr_device d={.link_up=true,.reporting=true,.generation=3,
                     .supply_desc.type=POWER_SUPPLY_TYPE_USB};
 const u32 values[]={1,5000000,800000,0,3,1200};
 for (int i=0;i<MR_PROPERTIES;i++) {
  c.samples[i].property=mr_properties[i]; c.samples[i].raw=values[i];
  c.samples[i].attempted=c.samples[i].response_seen=true;
 }
 mr_publish(&d,&c,3);
 assert(d.supply.valid && d.notify_pending);
 assert(d.supply_desc.type == POWER_SUPPLY_TYPE_USB);
 d.notify_pending=false;
 mr_publish(&d,&c,3);
 assert(!d.notify_pending);
 now=15000;
 for(int i=0;i<MR_PROPERTIES;i++) c.samples[i].start_ms=c.samples[i].end_ms=now;
 mr_publish(&d,&c,3);
 assert(d.notify_pending && d.supply.expires_ms==30000);
 d.notify_pending=false; c.samples[3].raw=11;
 mr_publish(&d,&c,3);
 assert(d.notify_pending && d.supply.usb_type==POWER_SUPPLY_USB_TYPE_PD);
 assert(d.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 d.notify_pending=false;
 mr_publish(&d,&c,3);
 assert(!d.notify_pending && d.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 d.notify_pending=false; c.samples[5].raw=2000;
 mr_publish(&d,&c,3);
 assert(d.notify_pending && d.supply.input_limit_ua==2000000);
 now=16000;
 for(int i=0;i<MR_PROPERTIES;i++) c.samples[i].start_ms=c.samples[i].end_ms=now;
 c.samples[5].response_seen=false; c.samples[5].error=-ETIMEDOUT;
 mr_publish(&d,&c,3);
 assert(d.supply.valid && d.supply.expires_ms==30000);
 assert(d.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 c.samples[3].raw=1;
 mr_publish(&d,&c,3);
 assert(!d.supply.valid && d.supply_desc.type == POWER_SUPPLY_TYPE_USB);
 c.samples[5].response_seen=true; c.samples[5].error=0;
 c.samples[3].raw=11;
 mr_publish(&d,&c,3);
 assert(d.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 struct mr_device other_dev=d;
 d.notify_pending=false;
 c.samples[3].raw=12; /* Unverified PPS value, even at 9 V. */
 c.samples[1].raw=9000000;
 mr_publish(&d,&c,3);
 assert(d.notify_pending && d.supply.valid && d.supply_desc.type == POWER_SUPPLY_TYPE_USB);
 assert(other_dev.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 c.samples[3].raw=11;
 mr_publish(&d,&c,3);
 assert(d.supply_desc.type == POWER_SUPPLY_TYPE_USB_PD);
 c.samples[0].raw=0; c.samples[4].raw=7;
 mr_publish(&d,&c,3);
 assert(d.supply.valid && !d.supply.online && d.supply_desc.type == POWER_SUPPLY_TYPE_USB);
 now=other_dev.supply.expires_ms;
 mr_publish(&other_dev,&c,3);
 assert(!other_dev.supply.valid && other_dev.supply_desc.type == POWER_SUPPLY_TYPE_USB);
 puts("PASS read-only USB_PD type, instance isolation, unplug, expiry and unknown adapter fallback");
 puts("PASS identical sample after expiry, protocol/ICL changes and partial GLink response");
 puts("PASS battery/USB net direction, termination, phase conflict, expiry, removal and limit units");
}
