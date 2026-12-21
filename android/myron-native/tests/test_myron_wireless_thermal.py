#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile production wireless callbacks against a deterministic RX and workqueue."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
DIR = Path("drivers/power/supply/mca/mca_business/business_charger")


def function(code, name, expected=None):
    matches = re.findall(r"^(?:static )?(?:int|void)\s+" + name +
                         r"\([^;]+?\n\{.*?^\}", code, re.M | re.S)
    if len(matches) != 1:
        raise ValueError("Missing or ambiguous callback: " + name)
    if expected and hashlib.sha256(matches[0].encode()).hexdigest() != expected:
        raise ValueError("Review change to original " + name)
    return matches[0]


def unit(root):
    business = (root/DIR/"mca_business_charger.c").read_text(encoding="utf8")
    supply = (root/DIR/"mca_charger_wireless_psy.c").read_text(encoding="utf8")
    return "\n".join((
        STUBS,
        function(supply, "wireless_psy_get_prop",
                 "8705a190049bcd50605a96ddcbbd4353d317b6a64b48b3fc78ba200a4d6922b4"),
        function(supply, "wireless_psy_set_prop",
                 "d214f4ca2d553286abda743ee9afddaacd41373501aaa2609bf7ff8df2639987"),
        THERMAL,
        function(supply, "wireless_psy_sync_thermal"),
        function(supply, "business_charger_update_wireless_psy"),
        function(supply, "charger_wireless_psy_init"),
        function(business, "business_charger_wireless_report_status_work",
                 "700a64c368f69aebea522bd22782ec744e699fc28b44ae8f321b5b6e47077010"),
        WORK,
        function(business, "business_charger_process_wireless_online_change"),
        CASES,
    ))


STUBS = r'''
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define IS_ENABLED(x) (x)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define IS_ERR(x) ((void *)(x)==(void *)-1)
#define IS_ERR_OR_NULL(x) (!(x)||IS_ERR(x))
#define PTR_ERR(x) (-ENODEV)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define dev_warn_ratelimited(...) (++warnings)
#define mca_charge_mievent_set_state(...) ((void)0)
#define check_mul_overflow(a,b,c) __builtin_mul_overflow(a,b,c)
#define power_supply_get_drvdata(p) ((p)->info)
#define power_supply_set_property wireless_psy_set_prop
#define container_of(w,t,m) ((t *)((char *)(w)-offsetof(t,m)))
#define msecs_to_jiffies(x) (x)
#define MCA_EVENT_NOTIFY_SIZE 96
#define WIRELESS_ROLE_MASTER 0
enum power_supply_property {
    POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW,
    POWER_SUPPLY_PROP_TEMP, POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_PRESENT,
    POWER_SUPPLY_PROP_VOLTAGE_MAX, POWER_SUPPLY_PROP_CURRENT_MAX,
    POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX
};
enum {
    STRATEGY_FUNC_TYPE_BASIC_WIRELESS, STRATEGY_FUNC_TYPE_BUCK_CHARGE,
    STRATEGY_FUNC_TYPE_REV_WIRELESS, STRATEGY_FUNC_TYPE_QUICK_WIRELESS,
    STRATEGY_FUNC_TYPE_JEITA, STRATEGY_FUNC_TYPE_FG, STRATEGY_FUNC_TYPE_SMARTCHG,
    STRATEGY_FUNC_TYPE_THERMAL, STRATEGY_FUNC_TYPE_BMD,
    STRATEGY_STATUS_TYPE_ONLINE, MCA_EVENT_WIRELESS_CONNECT, MCA_EVENT_WIRELESS_DISCONNECT
};
union power_supply_propval { int intval; };
struct device { int of_node; };
struct power_supply_desc { int unused; };
struct power_supply_config { void *drv_data; int of_node; };
struct wireless_psy_info {
    struct device *dev; struct power_supply_desc *wireless_psy_desc;
    struct power_supply *wireless_psy; int online;
};
struct thermal_zone_device { bool enabled, locked, retry; };
struct power_supply {
    struct wireless_psy_info *info;
#ifdef CONFIG_THERMAL
    struct thermal_zone_device *tzd;
#endif
};
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; bool pending; };
struct business_charger {
    struct wireless_psy_info *wls_psy_info;
    struct delayed_work delay_report_status_work;
    int wls_active, wls_adapter_type, dam_test_flag;
    bool stopping, *online_wake_lock;
};
struct mca_event_notify_data { char *event; int event_len; };
static struct power_supply_desc _wireless_psy_desc;
static struct power_supply wireless, battery;
static struct thermal_zone_device zone;
static int present, present_rc, temp, temp_rc, usb, warnings, reads, wakes, relaxes;
static int online_changes, battery_changes, refs, enables, disables, cancels, uevents;
static int buck_connect, buck_disconnect, thermal_actions, mode_rc, register_error;
static bool finish_pending, fail_during_drain, battery_available=true, awake;
static struct power_supply *devm_power_supply_register(struct device *device,
        struct power_supply_desc *desc, struct power_supply_config *config)
{
    assert(desc==&_wireless_psy_desc && config->of_node==device->of_node);
    if(register_error) return (void *)-1;
    wireless.info=config->drv_data;
    zone=(struct thermal_zone_device){.enabled=true,.retry=true};
#ifdef CONFIG_THERMAL
    wireless.tzd=&zone;
#endif
    return &wireless;
}
static int mca_strategy_func_get_status(int type,int what,int *out)
{
    assert(what==STRATEGY_STATUS_TYPE_ONLINE);
    if(type==STRATEGY_FUNC_TYPE_BUCK_CHARGE){*out=usb;return 0;}
    assert(type==STRATEGY_FUNC_TYPE_BASIC_WIRELESS);
    *out=present;
    return present_rc;
}
static void mca_strategy_func_process(int type,unsigned int event,int active)
{
    if(type==STRATEGY_FUNC_TYPE_BUCK_CHARGE){
        if(event==MCA_EVENT_WIRELESS_CONNECT){assert(active);buck_connect++;}
        else {assert(event==MCA_EVENT_WIRELESS_DISCONNECT && !active);buck_disconnect++;}
    }
    if(type==STRATEGY_FUNC_TYPE_THERMAL) thermal_actions++;
}
static void mca_event_report_uevent(struct mca_event_notify_data *data)
{ assert((int)strlen(data->event)==data->event_len);uevents++; }
static void __pm_stay_awake(bool *lock) { *lock=true;wakes++; }
static void __pm_relax(bool *lock) { *lock=false;relaxes++; }
static int platform_class_wireless_get_temp(int role,int *out)
{ assert(!role);reads++;*out=temp;return temp_rc; }
#define platform_class_wireless_get_vout(role,p) (-EIO)
#define platform_class_wireless_get_iout(role,p) (-EIO)
#define strategy_class_fg_ops_get_voltage(p) (-EIO)
#define strategy_class_fg_ops_get_current(p) (-EIO)
static struct power_supply *power_supply_get_by_name(const char *name)
{
    assert(!strcmp(name,"battery"));
    if(!battery_available) return NULL;
    refs++;return &battery;
}
static void power_supply_changed(struct power_supply *psy)
{
    if(psy==&battery){assert(refs==1);battery_changes++;}
    else {assert(psy==&wireless);online_changes++;}
}
static void power_supply_put(struct power_supply *psy)
{ assert(psy==&battery && refs==1);refs--; }
'''


THERMAL = r'''
/* The real thermal core immediately calls get_temp on an enable edge.
 * Poll callbacks queued while offline cannot read the IC in disabled mode. */
static void poll_zone(struct thermal_zone_device *z)
{
    union power_supply_propval val={.intval=-1234};
    if(!z->enabled){z->retry=false;return;}
    assert(!z->locked);z->locked=true;
    int ret=wireless_psy_get_prop(&wireless,POWER_SUPPLY_PROP_TEMP,&val);
    if(ret) assert(ret==-ENODATA && val.intval==-1234);
    else assert(val.intval==temp*10);
    z->retry=ret!=0;
    z->locked=false;
}
static int thermal_zone_device_enable(struct thermal_zone_device *z)
{
    assert(z==&zone && !z->locked && wireless.info->online);
    if(mode_rc) return mode_rc;
    if(!z->enabled){z->enabled=true;enables++;poll_zone(z);}
    return 0;
}
static int thermal_zone_device_disable(struct thermal_zone_device *z)
{
    assert(z==&zone && !z->locked && !wireless.info->online);
    if(mode_rc) return mode_rc;
    if(z->enabled){z->enabled=false;disables++;}
    return 0;
}
'''


WORK = r'''
static void schedule_delayed_work(struct delayed_work *d,int millis)
{ assert(!d->pending && millis==500);d->pending=true; }
static void finish(struct delayed_work *d)
{
    assert(d->pending);
    d->pending=false;
    business_charger_wireless_report_status_work(&d->work);
}
static void cancel_delayed_work_sync(struct delayed_work *d)
{
    cancels++;
    if(!d->pending) return;
    if(finish_pending){
        /* Commit the last operations of the racing worker inside the
         * synchronous drain. A late cancellation would undo the new plug. */
        struct business_charger *c=container_of(d,struct business_charger,delay_report_status_work);
        assert(!c->wls_active);
        finish(d);
        if(fail_during_drain) c->stopping=true;
    } else d->pending=false;
}
'''


CASES = r'''
static void notify(struct business_charger *c,int active)
{
    present=active;
    business_charger_process_wireless_online_change(c,
        active?MCA_EVENT_WIRELESS_CONNECT:MCA_EVENT_WIRELESS_DISCONNECT);
    assert(!refs && !zone.locked);
}
int main(void)
{
    struct device dev={.of_node=99};
    struct wireless_psy_info info={.dev=&dev};
    struct business_charger c={.wls_psy_info=&info,.online_wake_lock=&awake};
    struct delayed_work *d=&c.delay_report_status_work;
    union power_supply_propval val={.intval=-777};
    register_error=1;
    assert(charger_wireless_psy_init(&info)==-ENODEV && !disables);
    register_error=0;
    assert(!charger_wireless_psy_init(&info) && info.wireless_psy==&wireless);
    assert(!reads && !online_changes && !refs);
#if CONFIG_TARGET_PRODUCT_MYRON && defined(CONFIG_THERMAL)
    assert(!zone.enabled && disables==1);
    poll_zone(&zone);assert(!reads && !zone.retry);
    temp_rc=-EIO;temp=99;
    notify(&c,0);assert(!reads && !d->pending && !online_changes);
    present_rc=-EIO;notify(&c,1);present_rc=0;
    notify(&c,2);notify(&c,-1);
    assert(!online_changes && !c.wls_active && !enables && !wakes);
    /* First real connection may precede the first usable die sample. */
    notify(&c,1);
    assert(info.online && zone.enabled && zone.retry && awake && wakes==1);
    assert(enables==1 && reads==1 && battery_changes==1 && online_changes==1);
    assert(buck_connect==1 && thermal_actions==1);
    assert(wireless_psy_get_prop(&wireless,POWER_SUPPLY_PROP_TEMP,&val)==-ENODATA);
    assert(val.intval==-777 && reads==2);
    temp_rc=0;temp=-5;poll_zone(&zone);
    assert(!zone.retry && reads==3);
    assert(!wireless_psy_get_prop(&wireless,POWER_SUPPLY_PROP_TEMP,&val) && val.intval==-50);
    temp=INT_MAX;
    assert(wireless_psy_get_prop(&wireless,POWER_SUPPLY_PROP_TEMP,&val)==-ERANGE && val.intval==-50);
    temp=31;
    for(int i=0;i<20;i++) notify(&c,1);
    assert(enables==1 && cancels==1 && wakes==1 && battery_changes==1 && reads==5);
    present_rc=-EIO;notify(&c,0);present_rc=0;
    assert(!d->pending && c.wls_active==1 && zone.enabled && !relaxes);
    notify(&c,0);notify(&c,0);
    assert(d->pending && !c.wls_active && info.online && zone.enabled);
    /* A pending disconnect is canceled without a bogus offline transition. */
    notify(&c,1);
    assert(!d->pending && info.online && awake && enables==1 && disables==1);
    assert(!buck_disconnect && !relaxes && !uevents);
    /* A disconnect already running must finish before the new session. */
    notify(&c,0);finish_pending=true;notify(&c,1);
    assert(!d->pending && info.online && c.wls_active && awake);
    assert(enables==2 && disables==2 && buck_disconnect==1 && relaxes==1 && uevents==2);
    assert(buck_connect==3 && thermal_actions==5 && wakes==3);
    temp_rc=-EIO;poll_zone(&zone);assert(zone.retry);
    notify(&c,0);finish(d);int old_reads=reads;
    poll_zone(&zone);
    assert(reads==old_reads && !zone.retry && !zone.enabled && !awake && !info.online);
    temp_rc=0;temp=32;notify(&c,1);
    assert(zone.enabled && reads==old_reads+1 && !zone.retry);
    usb=1;notify(&c,0);finish(d);
    assert(!zone.enabled && !info.online && awake);
    usb=0;battery_available=false;notify(&c,1);
    assert(zone.enabled && !refs && online_changes==battery_changes+1);
    battery_available=true;
    /* An online first sample on a new probe must not inherit a static flag. */
    info=(struct wireless_psy_info){.dev=&dev};
    c=(struct business_charger){.wls_psy_info=&info,.online_wake_lock=&awake};
    assert(!charger_wireless_psy_init(&info) && !zone.enabled);
    notify(&c,1);assert(info.online && zone.enabled && awake);
    /* An absent zone or a thermal registration failure cannot suppress
     * charger notifications. Only a uniform thermal error is logged. */
    wireless.tzd=NULL;notify(&c,0);finish(d);assert(!info.online);
    wireless.tzd=(void *)-1;notify(&c,1);assert(info.online);
    wireless.tzd=&zone;mode_rc=-EIO;notify(&c,0);finish(d);
    assert(warnings==1 && !info.online && !awake);
    mode_rc=0;notify(&c,1);
    notify(&c,0);fail_during_drain=true;notify(&c,1);
    assert(c.stopping && !c.wls_active && !info.online && !awake && !zone.enabled);
    assert(!refs);
    puts("PASS Myron offline, retry, error semantics, debounce, running-work race, wake lock, reprobe, stop");
#else
    (void)val;(void)warnings;
    notify(&c,1);assert(info.online && awake);
    notify(&c,0);finish(d);
    assert(!info.online && !awake && !reads && !enables && !disables && !refs);
    assert(online_changes==2 && battery_changes==2 && thermal_actions==2);
    puts(CONFIG_TARGET_PRODUCT_MYRON ? "PASS Myron without thermal" : "PASS non-Myron unchanged");
#endif
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel-root", type=Path, required=True)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    cc = shutil.which(args.cc)
    if not cc:
        raise SystemExit("No host C compiler")
    with tempfile.TemporaryDirectory(prefix="wls-", dir=HERE if os.name == "nt" else None) as temp:
        work = Path(temp)
        env = dict(os.environ, TEMP=temp, TMP=temp, TMPDIR=temp)
        src = work/"wireless.c"
        exe = work/("wireless.exe" if os.name == "nt" else "wireless")
        src.write_bytes(unit(args.kernel_root).encode())
        for myron, thermal in ((1, 1), (1, 0), (0, 1)):
            cmd = [cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                   "-Wno-unused-parameter", "-Wno-unused-function",
                   f"-DCONFIG_TARGET_PRODUCT_MYRON={myron}",
                   f"-DCONFIG_TARGET_PRODUCT_NEZHA={1-myron}"]
            if thermal:
                cmd.append("-DCONFIG_THERMAL=1")
            if os.name != "nt":
                cmd.extend(("-fsanitize=undefined", "-fno-sanitize-recover=all"))
            subprocess.run([*cmd, str(src), "-o", str(exe)], env=env, check=True, timeout=45)
            subprocess.run([str(exe)], env=env, check=True, timeout=15)


if __name__ == "__main__":
    main()
