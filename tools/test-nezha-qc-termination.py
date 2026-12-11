#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the QC driver's real termination function with modeled gauge callbacks."""

import os
import re
import subprocess
import tempfile
from pathlib import Path


root = Path(__file__).resolve().parents[1]
charger = root / "drivers/power/supply/mca/mca_strategy/strategy_charger"
source = (charger / "mca_strategy_quickchg.c").read_text()
start = source.index("static int\nmca_quick_charge_check_charge_done(")
function = source[start:source.index("\nstatic int ", start + 1)]
term_limit = re.search(r"^#define QUICK_CHARGE_TERMATIN_TIMEOUT [0-9]+$",
                       source, re.M).group()
header = (charger / "inc/mca_quick_charger.h").read_text()
start = header.index("enum mca_quick_charge_battery_type {")
battery_types = header[start:header.index("};", start) + 2]

model = r"""
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#define READ_ONCE(v) (v)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
enum { FG_IC_MASTER, STRATEGY_FUNC_TYPE_FG, STRATEGY_STATUS_TYPE_FG_FIRST_TERM,
       MCA_QUICK_CHG_STS_CHARGE_DONE };
struct stage { int voltage, current_min; };
struct table { int volt_para_size; struct stage volt_para[1]; };
struct mca_quick_charge_info {
    int batt_type, curr_terminate_ratio, fv_hys_delta_mv;
    bool hardware_cv;
    struct { int delta_fv; } smartchg_data;
    struct { int check_charge_done_count; } runtime;
    struct {
        struct table *cur_volt_para[1];
        int vbat[1], ibat[1], charge_flag;
        bool ffc_flag;
    } proc_data;
};
static int lookups, votes, lookup_rc, vote_rc, first;
static int mca_strategy_func_get_status(int type, int status, int *value)
{
    assert(type == STRATEGY_FUNC_TYPE_FG && status == STRATEGY_STATUS_TYPE_FG_FIRST_TERM);
    ++lookups;
    *value = first;
    return lookup_rc;
}
static int strategy_class_fg_ops_set_charging_done(bool done)
{
    assert(done);
    ++votes;
    return vote_rc;
}
"""

cases = r"""
int main(void)
{
    struct table t = { .volt_para_size = 1, .volt_para = {{4400, 250}} };
    struct mca_quick_charge_info i = {
        .batt_type = MCA_BATTERY_TYPE_SINGLE, .curr_terminate_ratio = 100,
        .proc_data = { .cur_volt_para = {&t}, .vbat = {4400},
                       .ibat = {200}, .ffc_flag = true },
    };
    lookup_rc = -EOPNOTSUPP;
    assert(!mca_quick_charge_check_charge_done(&i) && !lookups);
    assert(i.runtime.check_charge_done_count == 1 && !votes && !i.proc_data.charge_flag);
    i.batt_type = MCA_BATTERY_TYPE_SINGLE_SERIES;
    assert(!mca_quick_charge_check_charge_done(&i) && !lookups);
    assert(i.runtime.check_charge_done_count == 2);
    i.proc_data.ibat[0] = -50;
    assert(!mca_quick_charge_check_charge_done(&i) && !i.runtime.check_charge_done_count);
    i.proc_data.ibat[0] = 200;
    i.proc_data.vbat[0] = 4300;
    assert(!mca_quick_charge_check_charge_done(&i) && !i.runtime.check_charge_done_count);
    i.proc_data.vbat[0] = 4400;
    i.runtime.check_charge_done_count = QUICK_CHARGE_TERMATIN_TIMEOUT;
    vote_rc = -EIO;
    assert(mca_quick_charge_check_charge_done(&i) == -EIO && votes == 1);
    assert(!i.proc_data.charge_flag);
    vote_rc = 0;
    assert(!mca_quick_charge_check_charge_done(&i) && votes == 2);
    assert(i.proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGE_DONE);
    assert(!i.runtime.check_charge_done_count);
    i.proc_data.charge_flag = 0;
    i.batt_type = MCA_BATTERY_TYPE_PARALLEL;
    assert(mca_quick_charge_check_charge_done(&i) == -EOPNOTSUPP && lookups == 1);
    assert(!i.runtime.check_charge_done_count && !i.proc_data.charge_flag);
    i.proc_data.vbat[0] = 4300;
    first = 1; lookup_rc = 0;
    assert(!mca_quick_charge_check_charge_done(&i) && lookups == 2);
    assert(i.runtime.check_charge_done_count == 2 && !i.proc_data.charge_flag);
    i.hardware_cv = true;
    assert(!mca_quick_charge_check_charge_done(&i) && lookups == 2 && votes == 2);
    return 0;
}
"""

with tempfile.TemporaryDirectory(prefix="nezha-qc-term-") as tmp:
    path = Path(tmp)
    (path / "test.c").write_text(battery_types + "\n" + term_limit + "\n" + model + function + cases)
    exe = path / "test"
    subprocess.run([os.getenv("CC", "cc"), "-std=gnu11", "-O1", "-g",
                    "-Werror", "-fsanitize=address,undefined",
                    str(path / "test.c"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=20,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
print("PASS single/series gauge taper, discharge reset, parallel status and FFC stop acknowledgement")
