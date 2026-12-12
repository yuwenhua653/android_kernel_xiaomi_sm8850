#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise supply ownership, MCA probe unwind and receiver measurements with modeled devices."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

power = Path(__file__).resolve().parents[1] / "drivers/power/supply"
mca = power / "mca"
business = mca / "mca_business/business_charger"
owners = (mca / "include/mca/common/mca_nezha_psy.h").read_text()
driver = (business / "mca_business_charger.c").read_text()
wireless = (business / "mca_charger_wireless_psy.c").read_text()
gauge = (power / "bq27xxx_battery_i2c.c").read_text()


def function(source, name):
    start = re.search(r"^static (?:int|void) " + name + r"\([^;{]+\)\s*\{", source, re.M)
    assert start, name
    return source[start.start():source.index("\n}", start.end()) + 2]


condition = re.search(r'if \((IS_ENABLED\(CONFIG_TARGET_PRODUCT_NEZHA\).*?nezha_business_owns_battery\(\))\)'
                      r' \{[^}]*name = "bms";', gauge, re.S)
assert condition
pmic = (mca / "mca_qcom_subpmic_proxy/mca_nezha_subpmic.c").read_text()
assert re.search(r'sc->dev = &pdev->dev;\s*/\*[^*]+\*/\s*sc->usb = devm_nezha_register_source', pmic)
cfg = (power / "Kconfig").read_text().split("config XIAOMI_MCA_NEZHA_FG_PSY\n", 1)[1].split("\nconfig ", 1)[0]
assert "MYRON_MCA_COMPLETE_SERVICES = n" not in cfg

model = r"""
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define EPROBE_DEFER 517
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define CONFIG_TARGET_PRODUCT_MYRON 0
#define IS_ENABLED(v) (v)
#define READ_ONCE(v) (v)
#define check_mul_overflow(a,b,out) __builtin_mul_overflow(a,b,out)
#define xchg(p,val) __atomic_exchange_n(p,val,__ATOMIC_SEQ_CST)
static int CONFIG_MYRON_MCA_SERVICES,CONFIG_MYRON_MCA_COMPLETE_SERVICES,CONFIG_TARGET_PRODUCT_NEZHA;
struct device_node { const char *compat;bool enabled; };
static struct device_node nodes[]={{"mca,business_charger",false},{"mca,business_battery",false},
                                   {"mca,business_charger",false},{"mca,business_battery",false}};
#define for_each_compatible_node(n,unused,c) for((n)=nodes;(n)<nodes+ARRAY_SIZE(nodes);(n)++) if(!strcmp((n)->compat,c))
#define of_node_put(n) ((void)0)
#define of_device_is_available(n) ((n)->enabled)
enum { BQ27Z561 };
struct device { bool marker; };
struct client {struct device dev;};
struct chip {int driver_data;};
static bool device_property_read_bool(struct device *d,const char *name) {
    assert(!strcmp(name,"xiaomi,report-cell-manufacturer"));return d->marker;
}
struct notifier_block;typedef int (*notifier_fn_t)(struct notifier_block *,unsigned long,void *);
struct notifier_block { notifier_fn_t notifier_call; };
struct business_charger {
    bool stopping,log_registered,sysfs_created,wls_support;
    unsigned notifier_count;
    struct notifier_block connect_nb,type_change_nb,hw_info_nb,chg_sts_nb,cp_info_nb,debug_nb;
    int thread,dev,debugfs,online_wake_lock;
    int wireless_rerun_usb_sns_work,reset_rx_work,delay_enable_rx_work,delay_report_status_work,
        report_quick_charge_type_work,pmic_init_done_notify_work;
};
enum { MCA_EVENT_TYPE_CHARGER_CONNECT,MCA_EVENT_TYPE_CHARGE_TYPE,MCA_EVENT_TYPE_HW_INFO,
       MCA_EVENT_CHARGE_STATUS,MCA_EVENT_TYPE_CP_INFO,MCA_EVENT_TYPE_SUBPMIC_INFO,
       MCA_CHARGE_LOG_ID_BUSINESS_CHG,WIRELESS_ROLE_MASTER };
#define CALLBACK(name) static int business_charger_notifier_##name##_cb(struct notifier_block *n,unsigned long e,void *d){return 0;}
CALLBACK(connect) CALLBACK(type) CALLBACK(hw) CALLBACK(chg_sts) CALLBACK(cp_info) CALLBACK(debug)
static struct notifier_block *registered[6];
static int fail_at=-1,count,stops,drained,purges,slept,unregisters,sys_removes,debug_removes,logs;
static int mca_event_block_notify_register(unsigned type,struct notifier_block *n) {
    assert(type==count && n->notifier_call);if(fail_at==(int)type)return -1;
    assert(!registered[type]);registered[type]=n;count++;return 0;
}
static void mca_event_block_notify_unregister(unsigned type,struct notifier_block *n) {
    assert(count && type==count-1 && registered[type]==n);registered[type]=NULL;count--;
}
static void kthread_stop(int t){assert(!count && t);stops++;}
static void disable_delayed_work_sync(int *w){assert(!*w && !count);*w=1;drained++;}
static void business_charger_process_event(struct business_charger *b){assert(b->stopping && drained==6);purges++;}
static void wakeup_source_unregister(int w){assert(purges && w);unregisters++;}
static void business_charger_sysfs_remove_group(int d){sys_removes++;}
static void mca_debugfs_remove_owned_group(int owned){if(owned)debug_removes++;}
static void mca_log_charge_log_register(int type,void *ops,void *d){assert(!ops && !d);logs++;}
static int platform_class_wireless_set_enable_mode(int role,bool on){assert(!on);slept++;return 0;}
struct wireless_psy_info { int online; };
struct power_supply { struct wireless_psy_info *info; };
#define power_supply_get_drvdata(p) ((p)->info)
enum power_supply_property {POWER_SUPPLY_PROP_PRESENT,POWER_SUPPLY_PROP_ONLINE,
                            POWER_SUPPLY_PROP_VOLTAGE_NOW,POWER_SUPPLY_PROP_CURRENT_NOW,POWER_SUPPLY_PROP_TEMP,
                            POWER_SUPPLY_PROP_VOLTAGE_MAX, POWER_SUPPLY_PROP_CURRENT_MAX,
                            POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX};
union power_supply_propval {int intval;};
enum {STRATEGY_FUNC_TYPE_BASIC_WIRELESS,STRATEGY_STATUS_TYPE_ONLINE};
static int fail_io,adc=5250;
static int mca_strategy_func_get_status(int t,int s,int *v){if(fail_io)return fail_io;*v=1;return 0;}
#define platform_class_wireless_get_temp(role,out) (assert(0), -EIO)
static int platform_class_wireless_get_vout(int t,int *v){*v=adc;return fail_io;}
static int platform_class_wireless_get_iout(int t,int *v){*v=380;return fail_io;}
static int strategy_class_fg_ops_get_voltage(int *v){*v=3900000;return 0;}
static int strategy_class_fg_ops_get_current(int *v){*v=-12000;return 0;}
"""
tests = r"""
int main(void) {
    struct client c={.dev.marker=true};struct chip id={BQ27Z561};
    CONFIG_TARGET_PRODUCT_NEZHA=1;
    for(unsigned mask=0;mask<16;mask++){
        CONFIG_MYRON_MCA_SERVICES=mask&1;CONFIG_MYRON_MCA_COMPLETE_SERVICES=mask&2;
        nodes[2].enabled=mask&4;nodes[3].enabled=mask&8;
        assert(nezha_has_business_charger()==((mask&6)==6));
        assert(gauge_uses_bms(&c,&id)==((mask&9)==9));
    }
    c.dev.marker=false;assert(!gauge_uses_bms(&c,&id));c.dev.marker=true;
    id.driver_data=-1;assert(!gauge_uses_bms(&c,&id));id.driver_data=BQ27Z561;
    CONFIG_TARGET_PRODUCT_NEZHA=0;assert(!gauge_uses_bms(&c,&id));
    for(fail_at=0;fail_at<=6;fail_at++){
        bool success=fail_at==6;
        struct business_charger b={.online_wake_lock=1,.wls_support=true};
        assert(business_charger_notifiers(&b,true)==(success?0:-EPROBE_DEFER));
        assert(b.notifier_count==fail_at);
        if(success){b.thread=1;b.log_registered=true;b.sysfs_created=true;b.debugfs=1;}
        drained=purges=unregisters=stops=slept=logs=debug_removes=sys_removes=0;
        business_charger_stop(&b);business_charger_stop(&b);
        assert(!count && !b.notifier_count && drained==6 && purges==1 && unregisters==1);
        assert(stops==success && slept==success && sys_removes==success && logs==success);
#ifdef CONFIG_DEBUG_FS
        assert(debug_removes==success);
#endif
    }
    struct wireless_psy_info info={.online=1};struct power_supply supply={&info};union power_supply_propval val;
    assert(!wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_CURRENT_NOW,&val) && val.intval==-12000);
    CONFIG_TARGET_PRODUCT_NEZHA=1;
    assert(!wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_VOLTAGE_NOW,&val) && val.intval==5250000);
    assert(!wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_CURRENT_NOW,&val) && val.intval==380000);
    fail_io=-EIO;assert(wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_PRESENT,&val)==-EIO);
    assert(wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_CURRENT_NOW,&val)==-EIO);
    fail_io=0;adc=INT_MAX;assert(wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_VOLTAGE_NOW,&val)==-ERANGE);
    info.online=0;assert(wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_CURRENT_NOW,&val)==-ENODATA);
    assert(wireless_psy_get_prop(&supply,POWER_SUPPLY_PROP_TEMP,&val)==-ENODATA);
    puts("PASS independent supply owners, all notifier unwind points, repeated stop and receiver telemetry");
}
"""
src = "\n".join((model, owners[owners.index("static inline"):owners.index("#endif")],
                 "static bool gauge_uses_bms(struct client *client, struct chip *id) { return " + condition[1] + "; }",
                 function(driver, "business_charger_notifiers"), function(driver, "business_charger_stop"),
                 function(wireless, "wireless_psy_get_prop"), tests))
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "check.c").write_text(src)
    for flags in ([], ["-DCONFIG_DEBUG_FS"]):
        subprocess.run([os.getenv("CC", "cc"), *flags, "-fsanitize=address,undefined",
                        str(path / "check.c"), "-o", str(path / "check")], check=True)
        subprocess.run([str(path / "check")], check=True, timeout=20)
