#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the real Myron report path and both strategy getters against gauge frames."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


DIR = Path('drivers/power/supply/mca/mca_strategy/strategy_fg')


def production(path):
    code = (path / DIR / 'mca_strategy_fg.c').read_text(encoding='utf8')
    header = (path / DIR / 'inc/strategy_fg.h').read_text(encoding='utf8')
    for field in ('myron_charge', 'myron_pending_charge'):
        if header.count('u64 ' + field + ';') != 1:
            raise ValueError('Missing per-device charge state: ' + field)

    def extract(name):
        match = re.findall(r'^static (?:int|void|bool) ' + name + r'\([^;]+?\n\{.*?^\}',
                           code, re.M | re.S)
        if len(match) != 1:
            raise ValueError('Missing or ambiguous ' + name)
        return match[0]

    return '\n'.join([extract('strategy_fg_ops_get_rm'), extract('strategy_fg_ops_get_fcc'),
                      '#if IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON)',
                      extract('myron_fg_publish_charge'), '#endif', OBSERVE,
                      extract('strategy_fg_report_battery_status_changed'),
                      extract('fg_update_status')])


STUBS = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef ENODATA
#define ENODATA 61
#endif
typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t u32;
#define lower_32_bits(n) ((u32)(n))
#define upper_32_bits(n) ((u32)((n) >> 32))
#define READ_ONCE(n) __atomic_load_n(&(n), __ATOMIC_RELAXED)
#define WRITE_ONCE(n, v) __atomic_store_n(&(n), (v), __ATOMIC_RELAXED)
#define IS_ENABLED(x) (x)
struct power_supply { int id; };
union power_supply_propval { int intval; };
struct strategy_fg {
    int batt_rm, batt_fcc, batt_ui_soc, batt_temperature, chg_status;
    int batt_rsoc, batt_health, batt_raw_soc;
    bool fg_init_flag, fg_error, charging_done;
    struct power_supply *batt_psy;
    struct { int work; } monitor_work;
#if CONFIG_TARGET_PRODUCT_MYRON
    u64 myron_charge, myron_pending_charge;
#endif
};
static struct power_supply battery;
static struct strategy_fg *source;
static int *worker;
static int error, normal, changed, seen_rm, seen_fcc, health_checks, shutdown_checks;
#define current_work() worker
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define power_supply_get_by_name(n) (&battery)
#define power_supply_get_property(p,k,v) ((v)->intval=2)
#define mca_strategy_update_fg_info(p) error
#define fg_update_batt_health(p) (++health_checks)
#define strategy_fg_record_volt_mean(p) ((void)0)
#define strategy_fg_record_curr_mean(p) ((void)0)
#define strategy_fg_update_vcuttoff_voltage(p) (++shutdown_checks)
#define strategy_fg_update_fw(p) ((void)0)
#define fg_ui_soc_smooth(p, jump) ((void)(jump), (p)->batt_rsoc)
#define fg_abnormal_temp_notify_mievent(p) ((void)0)
#define platform_class_buckchg_ops_get_pack_vbat(...) ((void)0)
#define platform_class_buckchg_ops_get_pack_ibat(...) ((void)0)
#define platform_class_buckchg_ops_get_pack_tbat(...) ((void)0)
'''

OBSERVE = r'''
static void observe(void) {
    /* A synchronous observer must see the snapshot before the notification. */
    assert(!strategy_fg_ops_get_rm(source, &seen_rm));
    assert(!strategy_fg_ops_get_fcc(source, &seen_fcc));
}
#if CONFIG_TARGET_PRODUCT_MYRON
static void power_supply_changed(struct power_supply *p) {
    assert(p == &battery);
    changed++;
    observe();
}
#endif
#define mca_event_block_notify(...) (++normal, observe())
'''

CASES = r'''
static void sample(struct strategy_fg *fg, int level, int rm, int fcc, int temp) {
    source=fg;
    worker=&fg->monitor_work.work;
    fg->batt_rsoc=level;
    fg->batt_temperature=temp;
    fg->batt_rm=rm;
    fg->batt_fcc=fcc;
    fg->batt_raw_soc=1234;
    fg->batt_health=1;
    bool done=fg->charging_done;
    int n=health_checks;
    assert(!fg_update_status(fg, true));
    assert(health_checks==n+1 && shutdown_checks==n+1);
    assert(fg->batt_rm==rm && fg->batt_fcc==fcc && fg->batt_raw_soc==1234);
    assert(fg->batt_ui_soc==level && fg->batt_health==1 && fg->charging_done==done);
}
static void check_pair(struct strategy_fg *fg, int expected_rm, int expected_fcc) {
    for(int i=0;i<30;i++) {
        int rm=-1, fcc=-1;
        assert(!strategy_fg_ops_get_rm(fg,&rm) && rm==expected_rm);
        assert(!strategy_fg_ops_get_fcc(fg,&fcc) && fcc==expected_fcc);
    }
}
#if CONFIG_TARGET_PRODUCT_MYRON
static void first_snapshot(void) {
    struct strategy_fg fg={0}, reprobe={.fg_init_flag=true};
    int out=-777;
    /* Gauge I/O can be readable before the provider is ready. */
    sample(&fg,0,13000,6033000,0);
    assert(!normal && !changed && !fg.myron_charge && !fg.myron_pending_charge);
    assert(strategy_fg_ops_get_rm(&fg,&out)==-1 && out==-777);
    assert(strategy_fg_ops_get_fcc(&fg,&out)==-1 && out==-777);
    fg.fg_init_flag=true;
    assert(strategy_fg_ops_get_rm(&fg,&out)==-ENODATA && out==-777);
    assert(strategy_fg_ops_get_fcc(&fg,&out)==-ENODATA && out==-777);
    /* Neither 0% nor 0 degrees trips the legacy static change detector. */
    sample(&fg,0,0,6824000,0);
    assert(!normal && changed==1 && seen_rm==0 && seen_fcc==6824000);
    sample(&fg,0,0,6824000,0);
    assert(!normal && changed==1);
    sample(&fg,50,3400000,6824000,237);
    assert(normal==1 && changed==1);
    /* A new device instance must publish even at the same SOC and temperature. */
    sample(&reprobe,50,3400000,6824000,237);
    assert(normal==1 && changed==2 && seen_rm==3400000 && seen_fcc==6824000);
    sample(&reprobe,50,3400000,6824000,237);
    assert(normal==1 && changed==2);
    normal=changed=0;
}
#endif
int main(void) {
    struct strategy_fg fg={0};
    int out=-777;
    assert(strategy_fg_ops_get_rm(&fg,&out)==-1 && out==-777);
    assert(strategy_fg_ops_get_fcc(&fg,&out)==-1 && out==-777);
    fg.fg_init_flag=true;
#if CONFIG_TARGET_PRODUCT_MYRON
    first_snapshot();
    assert(strategy_fg_ops_get_rm(&fg,&out)==-ENODATA && out==-777);
    assert(strategy_fg_ops_get_fcc(&fg,&out)==-ENODATA && out==-777);
#endif
    /* Myron 2026-12-21. FCC rose 544000 uAh with UI=100 and unchanged whole C. */
    sample(&fg,100,6027000,6033000,208);
    assert(normal==1 && !changed && seen_rm==6027000 && seen_fcc==6033000);
    sample(&fg,100,6577000,6577000,207);
    assert(normal==1 && !changed);
#if CONFIG_TARGET_PRODUCT_MYRON
    check_pair(&fg,6027000,6033000);
    /* An out-of-band callback and repeated property reads cannot confirm a step. */
    worker=NULL;
    strategy_fg_report_battery_status_changed(&fg);
    check_pair(&fg,6027000,6033000);
    sample(&fg,100,6577000,6577000,206);
    check_pair(&fg,6577000,6577000);
    assert(normal==1 && changed==1 && seen_rm==6577000 && seen_fcc==6577000);
    sample(&fg,100,6578000,6578000,207);
    check_pair(&fg,6578000,6578000);
    assert(normal==1 && changed==1);
    sample(&fg,100,4400000,4400000,205);
    check_pair(&fg,6578000,6578000);
    sample(&fg,100,6579000,6580000,205);
    check_pair(&fg,6579000,6580000);
    assert(normal==1 && changed==1);
    /* 99->100 was a distinct event. Never delay the real percentage or FULL. */
    sample(&fg,99,6733000,6824000,191);
    fg.charging_done=true;
    sample(&fg,100,6002000,6002000,188);
    assert(normal==3 && changed==1 && seen_rm==6733000 && seen_fcc==6824000);
    sample(&fg,100,6003000,6003000,189);
    assert(normal==3 && changed==2 && seen_rm==6003000 && seen_fcc==6003000);
    /* Failed read invalidates the preliminary sample. */
    sample(&fg,100,6700000,6700000,187);
    error=1;
    assert(fg_update_status(&fg,true)==-1);
    error=0;
    sample(&fg,100,6700000,6700000,187);
    check_pair(&fg,6003000,6003000);
    assert(!fg.fg_error && normal==3 && changed==2);
    /* Whole-degree temperature change already notifies: no duplicate. */
    sample(&fg,100,6701000,6701000,191);
    assert(normal==4 && changed==2 && seen_rm==6701000 && seen_fcc==6701000);
    sample(&fg,100,6000000,6000000,194);
    sample(&fg,100,7400000,7400000,194);
    check_pair(&fg,6701000,6701000);
    sample(&fg,100,7000000,7400000,194);
    check_pair(&fg,6701000,6701000);
    sample(&fg,100,7001000,7400000,194);
    assert(changed==3 && seen_rm==7001000 && seen_fcc==7400000);
    sample(&fg,100,-1,7000000,194);
    sample(&fg,100,100,0,194);
    check_pair(&fg,7001000,7400000);
    /* RM alone may genuinely jump after a long suspend. */
    struct strategy_fg second={.fg_init_flag=true};
    sample(&second,1,0,6824000,110);
    check_pair(&second,0,6824000);
    sample(&second,64,4372000,6824000,190);
    sample(&second,71,4848000,6824000,190);
    check_pair(&second,4848000,6824000);
    check_pair(&fg,7001000,7400000);
    assert(changed==3);
    for(int direction=-1; direction<=1; direction+=2) {
        for(int d=300000;d<=300001;d++) {
            struct strategy_fg odd={.fg_init_flag=true};
            sample(&odd,50,3000000,6000001,195);
            int events=changed, fcc=6000001+direction*d;
            sample(&odd,50,fcc/2,fcc,195);
            if(d==300000) check_pair(&odd,fcc/2,fcc);
            else check_pair(&odd,3000000,6000001);
            sample(&odd,50,fcc/2,fcc,195);
            check_pair(&odd,fcc/2,fcc);
            assert(changed==events+(d==300001));
        }
        for(int d=0;d<=900000;d+=1000) {
            struct strategy_fg test={.fg_init_flag=true};
            sample(&test,50,3000000,6000000,195);
            int events=changed;
            int fcc=6000000+direction*d;
            sample(&test,50,fcc/2,fcc,195);
            if(d>=300000) check_pair(&test,3000000,6000000);
            else check_pair(&test,fcc/2,fcc);
            sample(&test,50,fcc/2,fcc,195);
            check_pair(&test,fcc/2,fcc);
            assert(changed==events+(d>=300000));
        }
    }
    puts("PASS Myron RM/FCC reporting: 1806 step cases, readiness, 0% at 0 C, reprobe, 6033->6577, 6824->6002, errors and timing");
#else
    check_pair(&fg,6577000,6577000);
    sample(&fg,100,6577000,6577000,206);
    assert(normal==1 && !changed);
    puts("PASS non-Myron immediate reporting unchanged");
#endif
    return 0;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--kernel-root', type=Path, required=True)
    ap.add_argument('--cc', default='cc')
    args = ap.parse_args()
    cc = shutil.which(args.cc)
    if not cc:
        ap.error('host C compiler missing')
    src = STUBS + production(args.kernel_root.resolve()) + CASES
    with tempfile.TemporaryDirectory(prefix='gauge-', dir=Path(__file__).resolve().parent
                                     if os.name == 'nt' else None) as tmp:
        c = Path(tmp)/'check.c'
        exe = c.with_suffix('.exe' if os.name == 'nt' else '')
        c.write_bytes(src.encode())
        env = dict(os.environ, TMPDIR=tmp, TEMP=tmp, TMP=tmp)
        flags = [] if os.name == 'nt' else ['-fsanitize=undefined', '-fno-sanitize-recover=all']
        for myron in (0, 1):
            subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', *flags,
                            '-DCONFIG_TARGET_PRODUCT_MYRON='+str(myron), str(c), '-o', str(exe)],
                           env=env, check=True, timeout=45)
            subprocess.run([str(exe)], env=env, check=True, timeout=15)


if __name__ == '__main__':
    main()
