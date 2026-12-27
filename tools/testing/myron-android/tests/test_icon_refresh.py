#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the wired icon event handlers with controlled NTC, BTB and PD inputs."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def extract(source, pattern):
    text = source.read_text()
    match = re.search(pattern, text, re.M | re.S)
    if not match:
        raise ValueError(f"Missing {pattern} in {source}")
    line = text.count("\n", 0, match.start()) + 1
    return f'#line {line} "{source}"\n{match[0]}\n'


def functions(source, *names):
    # Some event handlers put the function name on its own line.
    return "".join(extract(source, rf"^(?:static )?(?:void|int)\s+{name}\([^;{{]+\)\s*{{.*?^}}")
                   for name in names)


def driver_code(kernel):
    mca = kernel / "drivers/power/supply/mca"
    bc = mca / "mca_business/business_charger/mca_business_charger.c"
    inc = mca / "include/mca"
    declarations = (
        (inc / "strategy/strategy_class.h", ("enum adp_icon_type", "enum mca_strategy_func_type",
                                             "enum strategy_status_type")),
        (inc / "protocol/protocol_class.h", ("enum adapter_protocol_type", "enum xm_charger_type")),
        (inc / "common/mca_event.h", ("enum mca_event_code", "struct mca_event_notify_data")),
        (bc.parent / "inc/mca_business_charger.h", ("union charger_abnormal_info",)),
    )
    types = "".join(extract(src, rf"^{name} \{{.*?^\}};")
                    for src, names in declarations for name in names)
    types += extract(inc / "common/mca_event.h", r"^#define MCA_EVENT_NOTIFY_SIZE [^\n]+")
    types += "\n".join(re.findall(r"^#define QUICK_CHG_TYPE_.*_POWER\s+\d+", bc.read_text(), re.M)) + "\n"
    body = functions(mca / "mca_strategy/mca_strategy_class.c",
                     "mca_strategy_publish_wired", "mca_strategy_read_wired")
    body += functions(bc, "update_usb_pd_type", "business_charger_report_wired_quick_charge_type",
                      "business_charger_pps_icon", "business_charger_report_quick_charge_type_work",
                      "business_charger_update_wired_quick_charge_type", "business_charger_dispatch_type",
                      "business_charger_online_sample", "business_charger_process_online_change",
                      "business_charger_process_batt_btb_change", "business_charger_process_antiburn_change")
    return PREAMBLE + types + STUBS + body + TESTS


PREAMBLE = r"""
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint64_t u64;
static u64 wired_display;
#define atomic64_set(p,v) (*(p)=(v))
#define atomic64_read(p) (*(p))
#define WRITE_ONCE(x,v) ((x)=(v))
#define READ_ONCE(x) (x)
#define container_of(ptr,t,m) ((t *)((char *)(ptr)-offsetof(t,m)))
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define mca_charge_mievent_report(...) ((void)0)
#define business_charger_update_usb_psy(...) ((void)0)
#define __pm_relax(...) ((void)0)
#define __pm_stay_awake(...) ((void)0)
#define mca_charge_mievent_set_state(...) ((void)0)
#define power_supply_get_property(...) ((void)0)
#define business_usb_psy_event_process(...) ((void)0)
#define business_charger_process_usb_sns_func(...) ((void)0)
#define MAIN_BUCK_CHARGER 0
"""

STUBS = r"""
#line 1 "mock-inputs"
enum { POWER_SUPPLY_HEALTH_UNKNOWN, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_COLD };
union power_supply_propval { int intval; };
struct usb_psy_info { int charge_enable; };
struct work_struct { int pending; };
struct delayed_work { struct work_struct work; };
struct business_charger {
    struct usb_psy_info *usb_psy_info;
    union charger_abnormal_info abnormal_info;
    struct delayed_work report_quick_charge_type_work;
    int wired_power_max, wired_qucik_charge_type, real_type, bc12_active, bc12_type, pd_type, dam_test_flag;
    bool recheck_after_fault;
};
static int health = POWER_SUPPLY_HEALTH_GOOD, health_error, ntc_fault = 1;
static int cable = 1, ready = 1, actual_type = XM_CHARGER_TYPE_PPS;
static int power = 50, power_error, reads, uevents, last_icon, connects;
static void cancel_delayed_work_sync(struct delayed_work *d) { d->work.pending = 0; }
static int connector_antiburn_is_triggered(void) { return ntc_fault; }
static int strategy_class_fg_get_health(int *v) { *v = health; return health_error; }
static int platform_class_buckchg_ops_is_init_ok(int role) { return ready; }
static int protocol_class_get_adapter_type(int type, unsigned *v)
{
    *v = type == ADAPTER_PROTOCOL_PD ? actual_type : XM_CHARGER_TYPE_PD_VERIFY;
    return 0;
}
static int mca_strategy_func_get_status(int type, int what, int *v)
{
    assert(type == STRATEGY_FUNC_TYPE_BUCK_CHARGE && what == STRATEGY_STATUS_TYPE_ONLINE);
    *v = cable;
    return cable < 0 ? -EIO : 0;
}
static int mca_strategy_func_process(int type, int event, int value)
{
    if (type == STRATEGY_FUNC_TYPE_BUCK_CHARGE && event == MCA_EVENT_USB_CONNECT)
        connects++;
    return 0;
}
static int protocol_class_get_adapter_max_power(int type, unsigned *v)
{
    assert(type == ADAPTER_PROTOCOL_PPS);
    reads++;
    *v = power;
    return power_error;
}
static void mca_event_report_uevent(const struct mca_event_notify_data *event)
{
    assert(sscanf(event->event, "POWER_SUPPLY_QUICK_CHARGE_TYPE=%d", &last_icon) == 1);
    uevents++;
}
"""

TESTS = r"""
#line 1 "icon-refresh"
static void check(int wanted_icon, int wanted_power)
{
    int icon, watts;
    mca_strategy_read_wired(&icon, &watts);
    assert(icon == wanted_icon && last_icon == icon && watts == wanted_power);
}
int main(void)
{
    struct usb_psy_info usb = { .charge_enable = 1 };
    struct business_charger c = { .usb_psy_info = &usb };
    struct work_struct *work = &c.report_quick_charge_type_work.work;
    bool present = false, missing = true;
    int before;
#define NTC() business_charger_process_antiburn_change(&c, MCA_EVENT_CONN_ANTIBURN_CHANGE)
#define BTB(v) business_charger_process_batt_btb_change(&c, MCA_EVENT_BATT_BTB_CHANGE, &(v))
    business_charger_process_online_change(&c, MCA_EVENT_USB_CONNECT);
    check(0, 0);
    ntc_fault = 0;
    NTC();
    check(ADP_ICON_TYPE_SUPER, 50);
    assert(connects == 1 && !c.recheck_after_fault);
    work->pending = 1;
    before = reads;
    BTB(missing);
    check(0, 0);
    assert(!work->pending && reads == before);
    power = 30;
    BTB(present);
    check(ADP_ICON_TYPE_TURBO, 30);
    c.abnormal_info.batt_auth_failed = 1;
    NTC();
    BTB(present);
    check(0, 0);
    c.abnormal_info.batt_auth_failed = 0;
    health_error = -EIO; NTC(); check(0, 0);
    health_error = 0; health = POWER_SUPPLY_HEALTH_COLD; BTB(present); check(0, 0);
    health = POWER_SUPPLY_HEALTH_GOOD; usb.charge_enable = 0; NTC(); check(0, 0);
    usb.charge_enable = 1; power_error = -EIO; NTC(); check(0, 0);
    power_error = 0; NTC(); check(ADP_ICON_TYPE_TURBO, 30);

    work->pending = 1;
    ntc_fault = 1; NTC(); check(0, 0);
    assert(c.recheck_after_fault && !work->pending);
    before = reads;
    ntc_fault = 0; ready = 0; NTC();
    BTB(present);
    business_charger_report_quick_charge_type_work(work);
    check(0, 0);
    assert(reads == before && c.recheck_after_fault && connects == 1);
    ready = 1; cable = -EIO; NTC(); check(0, 0);
    assert(c.recheck_after_fault && connects == 1);
    cable = 1; actual_type = XM_CHARGER_TYPE_PD_VERIFY; NTC();
    check(ADP_ICON_TYPE_FAST, 0);
    assert(!c.recheck_after_fault && connects == 2 && reads == before);
    business_charger_process_online_change(&c, MCA_EVENT_USB_DISCONNECT);
    before = uevents;
    NTC(); BTB(missing); BTB(present);
    business_charger_report_quick_charge_type_work(work);
    check(0, 0);
    assert(uevents == before && connects == 2);
    puts("PASS wired icon refresh on NTC readiness, BTB faults, PMIC recheck and disconnect");
}
"""


if __name__ == "__main__":
    kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp, "icon")
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11", "-Wall", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", "-x", "c", "-", "-o", exe],
                       input=driver_code(kernel), text=True, check=True)
        subprocess.run([exe], check=True)
