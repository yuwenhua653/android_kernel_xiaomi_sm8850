#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the SC96281 and MCA receiver handover paths with a controlled clock and bus."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "drivers/power/supply/mca"
rx = (root / "mca_hardware_ic/wireless_ic/sc96281/sc96281_core.c").read_text()
business = (root / "mca_business/business_charger/mca_business_charger.c").read_text()
buck = (root / "mca_strategy/strategy_charger/mca_strategy_buckchg.c").read_text()


def functions(source, *names):
    result = []
    for name in names:
        decl = re.search(r"^static (?:int|void|bool)\s+" + name + r"\([^;{]+\)\s*\{", source, re.M)
        assert decl, name
        result.append(source[decl.start():source.index("\n}", decl.end()) + 2])
    return "\n".join(result)


model = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <errno.h>
#include <assert.h>
#include <string.h>
typedef uint32_t u32;
typedef uint16_t u16;
struct mutex { bool held; };
static struct mutex *take(struct mutex *m) { assert(!m->held); m->held=true; return m; }
static void release(struct mutex **m) { assert((*m)->held); (*m)->held=false; }
#define guard(kind) struct mutex *held __attribute__((cleanup(release)))=take
#define scoped_guard(kind,p) for (bool once=true;once;once=false) \
    for (struct mutex *scope __attribute__((cleanup(release)))=take(p);once;once=false)
#define lockdep_assert_held(m) assert((m)->held)
#define READ_ONCE(v) (v)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define time_before(a,b) ((long)((a)-(b))<0)
#define msecs_to_jiffies(t) (t)
static unsigned long jiffies;
struct work_struct { int dummy; };
struct delayed_work { struct work_struct work; bool pending; unsigned long delay; };
static int system_wq;
static void mod_delayed_work(int queue, struct delayed_work *w,unsigned long delay) {
    w->pending=true; w->delay=delay;
}
static void cancel_delayed_work(struct delayed_work *w) { w->pending=false; }
struct power_supply {};
union power_supply_propval { int intval; };
enum { POWER_SUPPLY_PROP_ONLINE };
static struct power_supply usb;
static int connected=1,read_error,pin=1,drive_error,sensor_error;
static unsigned writes,usb_refs;
static bool published=true;
static struct power_supply *power_supply_get_by_name(const char *name) {
    assert(!strcmp(name,"usb")); if (!published) return NULL; usb_refs++; return &usb;
}
static void power_supply_put(struct power_supply *p) { assert(usb_refs); usb_refs--; }
static int power_supply_get_property(struct power_supply *p,int property,union power_supply_propval *v) {
    assert(property==POWER_SUPPLY_PROP_ONLINE); if (read_error) return read_error; v->intval=connected;return 0;
}
struct sc96281 {
    bool ready,usb_blocked,rx_disabled,fod_fault,fod_valid,tx_requested,ldo_off,usb_settling;
    unsigned usb_retries,rx_start_retries; unsigned long usb_release_at;
    int enable_gpio,workqueue; struct mutex fod_lock; struct power_supply *psy;
    struct delayed_work usb_work,pg_detect_work;
};
static int gpio_direction_output(int gpio,int level) {
    writes++; if (drive_error) return drive_error; pin=level; return 0;
}
static int gpio_get_value_cansleep(int gpio) { return sensor_error ? sensor_error : pin; }
enum { WORK_MODE_RX=2,WORK_MODE_TX=4,WORK_MODE_SLEEP=512,WP_IRQ_RX_LDO_ON=1<<19,WP_IRQ_RX_LDO_OFF=1<<20 };
static int hw_mode=WORK_MODE_SLEEP,mode_error,output=100,adc_error,protection;
#define read_cust(c,reg,out) (mode_error ? mode_error : (*(out)=hw_mode,0))
static void sc96281_fod_failure_locked(struct sc96281 *c,int error) { c->fod_fault=true;protection=error; }
static int sc96281_rx_get_iout(struct sc96281 *c,u16 *out) { *out=output;return adc_error; }
struct strategy_buckchg_dev {
    bool ready,stopping;int strategy_init_done,chg_enable_voter;
    struct { int qc_type,vbus,ibus; } proc_data;
};
enum { STRATEGY_STATUS_TYPE_ONLINE,STRATEGY_STATUS_TYPE_CHARGING,STRATEGY_STATUS_TYPE_QC_TYPE,
       STRATEGY_STATUS_TYPE_ENABLE,STRATEGY_STATUS_TYPE_VBUS,STRATEGY_STATUS_TYPE_IBUS,
       MAIN_BUCK_CHARGER,STRATEGY_FUNC_TYPE_BUCK_CHARGE,STRATEGY_FUNC_TYPE_REV_WIRELESS,WIRELESS_ROLE_MASTER };
#define mca_get_effective_result(v) (v)
static int platform_class_buckchg_ops_get_online(int role,int *v) {
    assert(role==MAIN_BUCK_CHARGER);if(read_error)return read_error;*v=connected;return 0;
}
struct business_charger {
    void *wls_psy_info;
    struct mutex rx_lock; bool rx_usb_present,rx_settling,stopping; unsigned long rx_release_at;
    struct delayed_work delay_enable_rx_work,reset_rx_work;
};
static int wakes,sleeps,disable_error,after_reset;
static bool updating;
static int platform_class_wireless_set_enable_mode(int role,bool on) {
    assert(role==WIRELESS_ROLE_MASTER);if(on)wakes++;else sleeps++;return !on ? disable_error : 0;
}
static void usleep_range(unsigned min,unsigned max) { assert(min==125000 && max==150000); connected=after_reset; }
#define mca_log_err(...) ((void)0)
#define mca_wireless_rev_get_fw_update(p) (*(p)=updating)
#define mca_strategy_func_process(...) ((void)0)
#define mca_wireless_rev_set_usb_plugin(p) ((void)0)
"""
glue = r"""
static int mca_strategy_func_get_status(int type,int status,void *v) {
    static struct strategy_buckchg_dev b={.ready=true};
    assert(type==STRATEGY_FUNC_TYPE_BUCK_CHARGE);
    return strategy_buckchg_get_status(status,v,&b);
}
"""
checks = r"""
static void check_native(void) {
    struct sc96281 c={.ready=true,.usb_blocked=true,.psy=&usb};
    struct work_struct *w=&c.usb_work.work;
    sc96281_usb_work(w); assert(pin && !writes && !usb_refs);
    connected=0;jiffies=100;sc96281_usb_work(w);assert(c.usb_work.delay==375 && pin);
    jiffies=200;sc96281_usb_work(w);assert(c.usb_work.delay==275 && pin);
    jiffies=300;connected=1;sc96281_usb_work(w);assert(!c.usb_settling && c.usb_blocked);
    connected=0;jiffies=350;sc96281_usb_work(w);assert(c.usb_release_at==725);
    jiffies=725;sc96281_usb_work(w);assert(!pin && !c.usb_blocked && writes==1);
    sc96281_usb_work(w);assert(writes==1);
    read_error=-EIO;c.fod_valid=true;sc96281_usb_work(w);
    assert(pin && c.usb_blocked && !c.fod_valid && c.usb_retries==1);
    for(int i=0;i<5;i++){c.usb_work.pending=false;sc96281_usb_work(w);}
    assert(!c.usb_work.pending && !usb_refs);
    read_error=0;published=false;sc96281_usb_work(w);assert(c.usb_blocked && pin);
    published=true;c.rx_disabled=true;jiffies=1000;sc96281_usb_work(w);
    jiffies=1375;sc96281_usb_work(w);assert(!c.usb_blocked && pin);
    c.rx_disabled=false;c.fod_fault=true;sc96281_usb_work(w);assert(pin && c.fod_fault);
    c.fod_fault=false;c.tx_requested=true;sc96281_usb_work(w);assert(pin);
    assert(sc96281_set_enable_mode(true,&c)==-EBUSY);
    c.tx_requested=false;drive_error=-EIO;sc96281_usb_work(w);assert(c.usb_retries && pin);
    drive_error=0;sc96281_usb_work(w);assert(!pin && !c.usb_retries);
    sensor_error=-ENXIO;assert(sc96281_drive_rx(&c,false)==-ENXIO);sensor_error=0;
    c.usb_blocked=true;c.rx_disabled=true;assert(sc96281_set_enable_mode(true,&c)==-EBUSY && c.rx_disabled);
    jiffies=~0UL-199;sc96281_usb_work(w);assert(c.usb_work.delay==375);
    jiffies=175;sc96281_usb_work(w);assert(!c.usb_blocked && pin);
    for(int i=0;i<5;i++)assert(sc96281_native_rx_ready(&c)==-EAGAIN && c.pg_detect_work.delay==20);
    hw_mode=WORK_MODE_RX;assert(!sc96281_native_rx_ready(&c) && !c.rx_start_retries);
    mode_error=-EIO;for(int i=0;i<5;i++)assert(sc96281_native_rx_ready(&c)==-EAGAIN);
    assert(sc96281_native_rx_ready(&c)==-EIO && protection==-EIO && c.fod_fault);
    sc96281_native_ldo_event(&c,WP_IRQ_RX_LDO_OFF);assert(c.ldo_off);
    sc96281_native_ldo_event(&c,WP_IRQ_RX_LDO_ON|WP_IRQ_RX_LDO_OFF);assert(!c.ldo_off);
    adc_error=-EIO;sc96281_native_ldo_event(&c,WP_IRQ_RX_LDO_ON|WP_IRQ_RX_LDO_OFF);assert(c.ldo_off);
    sc96281_native_ldo_event(&c,WP_IRQ_RX_LDO_ON);assert(!c.ldo_off);
    c.ready=false;unsigned n=writes;sc96281_usb_work(w);assert(writes==n && !usb_refs);
}
static void check_mca(void) {
    struct business_charger c={0};
    struct work_struct *delay=&c.delay_enable_rx_work.work,*reset=&c.reset_rx_work.work;
    connected=1;business_charger_process_usb_sns_func(&c,0,&connected);
    assert(!c.rx_usb_present&&!wakes&&!sleeps&&!c.delay_enable_rx_work.pending);
    c.wls_psy_info=&c;
    connected=0;read_error=-ENOTCONN;business_charger_wireless_delay_enable_rx_work(delay);assert(!wakes);
    read_error=0;jiffies=10;business_charger_process_usb_sns_func(&c,0,&connected);
    jiffies=100;business_charger_wireless_delay_enable_rx_work(delay);assert(!wakes && c.delay_enable_rx_work.delay==285);
    connected=1;business_charger_process_usb_sns_func(&c,1,&connected);assert(sleeps==1 && !c.delay_enable_rx_work.pending);
    connected=0;business_charger_wireless_delay_enable_rx_work(delay);assert(!wakes);
    jiffies=200;business_charger_process_usb_sns_func(&c,0,&connected);
    jiffies=575;business_charger_wireless_delay_enable_rx_work(delay);assert(wakes==1);
    after_reset=1;business_charger_wireless_reset_rx_work(reset);assert(sleeps==2 && wakes==1);
    connected=0;after_reset=0;disable_error=-EIO;business_charger_wireless_reset_rx_work(reset);assert(wakes==1);
    disable_error=0;business_charger_wireless_reset_rx_work(reset);assert(wakes==2);
    updating=true;business_charger_process_usb_sns_func(&c,0,&connected);assert(!c.delay_enable_rx_work.pending);
}
int main(void) {
    check_native();check_mca();puts("PASS receiver handover, read errors, RX settle, PG startup and LDO edges");
}
"""
src = "\n".join((model, functions(buck, "strategy_buckchg_get_status"), glue,
                 functions(rx, "sc96281_drive_rx", "sc96281_set_enable_mode", "sc96281_native_usb_state",
                           "sc96281_usb_work", "sc96281_native_rx_ready", "sc96281_native_ldo_event"),
                 functions(business, "business_charger_usb_offline", "business_charger_try_enable_rx",
                           "business_charger_wireless_delay_enable_rx_work", "business_charger_wireless_reset_rx_work",
                           "business_charger_process_usb_sns_func"), checks))
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "check.c").write_text(src)
    subprocess.run([os.getenv("CC", "cc"), "-std=gnu11", "-fsanitize=address,undefined",
                    str(path / "check.c"), "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True, timeout=20)
