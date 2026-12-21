#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Build the actual fuel-gauge setter and edge trigger with mock supply callbacks."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FG = Path("drivers/power/supply/mca/mca_strategy/strategy_fg/mca_strategy_fg.c")

def function(src, name):
    pattern = r"^static (?:bool|void|int) " + re.escape(name) + r"\([^\n]+\)\n\{.*?^\}"
    matches = re.findall(pattern, src, re.S | re.M)
    if len(matches) != 1:
        raise ValueError("Missing or ambiguous " + name)
    return matches[0]


def load(src):
    store = function(src, "strategy_fg_store_charging_done")
    getter = function(src, "strategy_fg_ops_get_charging_done")
    setter = function(src, "strategy_fg_ops_set_charging_done")
    events = function(src, "strategy_fg_process_event")
    # Undo just the six substitutions and verify both original control flows.
    for code, n, digest in [
        (setter, 2, "bfe920b7f8d7a3fc17f6c4e29f6aff1b9dd13a4e75f30f609e3ff56d6b47b72c"),
        (events, 4, "b7057c01232e2f9a68f4dce035e65b096d4b880518cbaf95b4bc2fce3c47b642"),
    ]:
        original, count = re.subn(
            r"strategy_fg_store_charging_done\((fg|info), (true|false)\);",
            r"\1->charging_done = \2;", code)
        # A plug may replace a 30 s unplugged deadline with the existing
        # one-second probe. No other event-side changes are permitted.
        original = re.sub(
            r"#if IS_ENABLED\(CONFIG_TARGET_PRODUCT_MYRON\)\n"
            r"\s*/\* Replace the unplugged deadline even if suspend cancels this work\. \*/\n"
            r"\s*WRITE_ONCE\(info->myron_poll_due, ktime_add_ms\(ktime_get_boottime\(\),\s*"
            r"STRATEGY_FG_WORK_INTERVAL_FAST\)\);\n#endif\n", "", original)
        if count != n or hashlib.sha256(original.encode()).hexdigest() != digest:
            raise ValueError("Changed charging decision or event path in " + code.split("(")[0])
    if "mca_event_block_notify" in store or re.search(r"->charging_done\s*=(?!=)", src.replace(store, "")):
        raise ValueError("Unsafe notifier reentry or unguarded charging_done store")
    return "\n".join((getter, store, setter))


PROLOG = r"""
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed %s line %d\n", #x, __LINE__); abort(); } } while (0)
#define IS_ENABLED(x) (x)
#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define xchg(ptr, x) __atomic_exchange_n((ptr), (x), __ATOMIC_SEQ_CST)
#define MCA_FG_TYPE_SINGLE_NUM_MAX 3
#define mca_log_info(...) ((void)0)
#define dev_info_ratelimited(...) ((void)0)
struct strategy_fg {
    bool fg_init_flag, charging_done, recharging, lossless_recharge, near_vterm;
    bool ffc_continue_charge, eu_policy_valid, is_eu_model, en_smooth_full, keep_full_flag;
    int batt_rsoc, en_voter, charge_limit_voter;
    struct { int fg_type; } cfg;
};
struct power_supply { int refs; };
static struct power_supply batt;
static struct strategy_fg gauge;
static int notifications, lookups, votes, reset_calls;
static bool visible = true, last, replay;
static void strategy_fg_store_charging_done(struct strategy_fg *, bool);
static inline struct power_supply *power_supply_get_by_name(const char *name) {
    CHECK(!strcmp(name,"battery"));
    lookups++;
    if (!visible) return NULL;
    batt.refs++;
    return &batt;
}
static inline void power_supply_put(struct power_supply *p) {
    CHECK(p == &batt && p->refs == 1);
    --p->refs;
}
static inline void power_supply_changed(struct power_supply *p) {
    CHECK(p == &batt && p->refs == 1);
    notifications++;
    last = READ_ONCE(gauge.charging_done);
    /* A duplicate state arriving during publication must not republish. */
    if (replay) {
        replay = false;
        strategy_fg_store_charging_done(&gauge, last);
    }
}
static void mca_vote(int voter, const char *name, bool enabled, int val) {
    CHECK(val == 0);
    if ((votes++) % 2 == 0)
        CHECK(voter == 1 && enabled && !strcmp(name,"term_recharge"));
    else
        CHECK(voter == 2 && !enabled && !strcmp(name,"qc_done"));
}
static void strategy_fg_reset_co_to_default(struct strategy_fg *fg) {
    CHECK(fg == &gauge);
    reset_calls++;
}
"""

CASES = r"""
#if CONFIG_TARGET_PRODUCT_MYRON
static void *same_edge(void *state) {
    strategy_fg_store_charging_done(&gauge, *(const bool *)state);
    return NULL;
}
static void parallel(bool done) {
    pthread_t workers[12];
    int old = notifications;
    for (int i = 0; i < 12; ++i)
        CHECK(!pthread_create(&workers[i], NULL, same_edge, &done));
    for (int i = 0; i < 12; ++i)
        CHECK(!pthread_join(workers[i], NULL));
    CHECK(notifications == old + 1 && last == done && !batt.refs);
}
#endif
int main(void) {
    const int active = CONFIG_TARGET_PRODUCT_MYRON;
    gauge.en_voter = 1;
    gauge.charge_limit_voter = 2;
    CHECK(strategy_fg_ops_set_charging_done(NULL,true) < 0);
    CHECK(strategy_fg_ops_set_charging_done(&gauge,true) < 0);
    CHECK(!gauge.charging_done && !lookups && !votes);
    gauge.fg_init_flag = true;
    for (int region = 0; region < 3; ++region) {
        gauge.eu_policy_valid = region > 0;
        gauge.is_eu_model = region == 2;
        gauge.cfg.fg_type = region == 2 ? 4 : 0;
        for (int rsoc = 98; rsoc <= 100; ++rsoc) {
            int count = notifications;
            int before_votes = votes;
            int before_reset = reset_calls;
            gauge.batt_rsoc = rsoc;
            gauge.recharging = true;
            gauge.lossless_recharge = true;
            gauge.near_vterm = true;
            gauge.ffc_continue_charge = true;
            replay = true;
            for (int i=0; i<3; ++i) {
                CHECK(!strategy_fg_ops_set_charging_done(&gauge,true));
                CHECK(strategy_fg_ops_get_charging_done(&gauge));
                CHECK(notifications == count + active && (!active || last));
                CHECK(!gauge.recharging && !gauge.lossless_recharge && !gauge.near_vterm && !gauge.ffc_continue_charge);
                CHECK(gauge.keep_full_flag == (region == 1));
                CHECK(gauge.en_smooth_full == (region == 2 && rsoc < 100));
                CHECK(!batt.refs);
            }
            CHECK(votes == before_votes + 6);
            CHECK(reset_calls == before_reset + (region == 2 ? 3 : 0));
            CHECK(!strategy_fg_ops_set_charging_done(&gauge,false));
            CHECK(!strategy_fg_ops_set_charging_done(&gauge,false));
            CHECK(!strategy_fg_ops_get_charging_done(&gauge));
            CHECK(!gauge.en_smooth_full && !last && !batt.refs);
            CHECK(notifications == count + 2*active);
        }
    }
    CHECK(notifications==18*active && lookups==notifications);
    visible = false;
    CHECK(!strategy_fg_ops_set_charging_done(&gauge,true));
    CHECK(gauge.charging_done && !batt.refs && notifications==18*active);
    visible = true;
    strategy_fg_store_charging_done(&gauge,false);
    CHECK(!gauge.charging_done && !last && notifications==19*active);
    CHECK(lookups==20*active && !batt.refs);
#if CONFIG_TARGET_PRODUCT_MYRON
    parallel(true);
    parallel(false);
#endif
    puts(active ? "PASS Myron charge edges, duplicate suppression, reference lifetime, reentry and concurrency"
                : "PASS non-Myron unchanged voting and charge flags, no extra lookup or notification");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel-root", type=Path, required=True)
    parser.add_argument("--cc", default=os.environ.get("HOSTCC", "cc"))
    args = parser.parse_args()
    code = load((args.kernel_root / FG).read_text(encoding="utf8"))
    cc = shutil.which(args.cc)
    if not cc:
        raise SystemExit("No C host compiler")
    with tempfile.TemporaryDirectory(prefix="myron-notify-", dir=HERE if os.name == "nt" else None) as t:
        work = Path(t)
        if os.name == "nt":
            os.environ.update(TEMP=t, TMP=t, TMPDIR=t)
        unit = work/"notify.c"
        unit.write_bytes((PROLOG+code+CASES).encode())
        exe = work/("notify.exe" if os.name=="nt" else "notify")
        for product in (0,1):
            subprocess.run([cc, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-function", "-pthread", "-DCONFIG_TARGET_PRODUCT_MYRON="+str(product),
                            str(unit), "-o", str(exe)], cwd=work, check=True, timeout=45)
            subprocess.run([str(exe)], cwd=work, check=True, timeout=15)

if __name__ == "__main__":
    main()
