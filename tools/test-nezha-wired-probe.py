#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the Nezha cold-probe gates and the two authentication votes in order."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

base = Path(__file__).resolve().parents[1] / "drivers/power/supply/mca/mca_strategy/strategy_charger"
buck = (base / "mca_strategy_buckchg.c").read_text()
quick = (base / "mca_strategy_quickchg.c").read_text()


def body(source, name):
    start = source.index(name)
    return source[start:source.index("\n}", start) + 2]


def program():
    probe = body(buck, "static int strategy_buckchg_class_probe(")
    auth = "ret = strategy_buckchg_init_auth_limits(info);"
    assert probe.index("strategy_buckchg_waiting_for_pmic()") < probe.index("devm_kzalloc") < probe.index(auth)
    assert probe.index(auth) < probe.index("mca_strategy_ops_register") < probe.index("WRITE_ONCE(info->strategy_init_done, 1)")
    gate = probe[probe.index("if (strategy_buckchg_waiting_for_pmic())"):probe.index("info = devm_kzalloc")]
    auth_call = probe[probe.index(auth):probe.index("ret = mca_strategy_ops_register")]
    qc = body(quick, "static int mca_quick_charge_probe(")
    assert qc.index('"buck_ready"') < qc.index("devm_kzalloc") < qc.index('mca_find_votable("input_suspend")')
    qgate = qc[qc.index("if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA))"):qc.index("info = devm_kzalloc")]
    return r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define EPROBE_DEFER 517
#define MAIN_BUCK_CHARGER 0
#define CONFIG_TARGET_PRODUCT_NEZHA 1
#define IS_ENABLED(x) (x)
#define STRATEGY_FUNC_TYPE_BUCK_CHARGE 3
#define STRATEGY_STATUS_TYPE_CHARGING 2
struct strategy_buckchg_dev {int charge_limit_voter, input_voltage_voter, chg_batt_auth_failed;};
struct platform_device {int dev;};
static int link_ready, cap, peak, writes, fail_vote, fail_code, after_link, status_ret, status_value;
static int platform_class_buckchg_ops_is_init_ok(int role) { assert(role==0); return link_ready; }
static int dev_err_probe(int *dev, int ret, const char *message) { (void)dev; assert(message); return ret; }
static int mca_vote(int id, const char *who, bool on, int value) {
    assert(!strcmp(who,"batt_auth") && on);
    writes++;
    if (id == fail_vote) { link_ready=after_link; return fail_code; }
    if (id==1) { assert(value==2000); cap=value; }
    else { assert(id==2 && value==0); }
    int current=cap ? cap : 4000;
    if (current>peak) peak=current;
    return 0;
}
static int mca_strategy_func_get_status(int role, int key, int *value) {
    assert(role==3 && key==2); *value=status_value; return status_ret;
}
static int mca_quick_charge_diag_finish(const char *stage, int ret, int raw) {
    assert(!strcmp(stage,"buck_ready") && raw==status_ret); return ret;
}
''' + body(buck, "static bool strategy_buckchg_waiting_for_pmic(") + "\n" + body(
        buck, "static int strategy_buckchg_init_auth_limits(") + '''
static int try_buck(struct platform_device *pdev, struct strategy_buckchg_dev *info) {
    int ret;
''' + gate + auth_call + '''
    return 0;
fail:
    return ret;
}
static int try_quick(void) {
    int ret, buck_ready=0;
''' + qgate + '''
    return 0;
}
int main(void) {
    struct strategy_buckchg_dev info={1,2,2000};
    struct platform_device p={0};
    link_ready=-1; assert(try_buck(&p,&info)==-EPROBE_DEFER && writes==0);
    link_ready=0; assert(try_buck(&p,&info)==-EPROBE_DEFER && writes==0);
    link_ready=1; assert(!try_buck(&p,&info) && writes==2 && peak==2000 && cap==2000);
    writes=peak=cap=0; fail_vote=1; fail_code=-EIO; after_link=1;
    assert(try_buck(&p,&info)==-EIO && writes==1 && peak==0);
    writes=0; fail_code=-EAGAIN;
    assert(try_buck(&p,&info)==-EPROBE_DEFER && writes==1 && peak==0);
    writes=0; fail_vote=2; fail_code=-1; after_link=0;
    assert(try_buck(&p,&info)==-EPROBE_DEFER && writes==2 && peak==2000);
    link_ready=1; writes=0; fail_vote=0;
    assert(!try_buck(&p,&info) && writes==2 && peak==2000);
    status_ret=-1; status_value=0; assert(try_quick()==-EPROBE_DEFER);
    status_ret=0; assert(try_quick()==-EPROBE_DEFER);
    status_value=1; assert(!try_quick());
    puts("PASS cold probe, safe vote order, transient vs permanent errors and live buck readiness");
    return 0;
}
'''


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-c", type=Path)
    args = parser.parse_args()
    if args.emit_c:
        args.emit_c.write_text(program())
    else:
        with tempfile.TemporaryDirectory() as tmp:
            src, exe = Path(tmp) / "probe.c", Path(tmp) / "probe"
            src.write_text(program())
            subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Werror", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
