#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the production MCA startup worker and real event handler with injected races."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def function(src, name):
    match = re.search(r'(?m)^static\s+(?:bool|void|int)\s+' + re.escape(name) +
                      r'\s*\([^;{}]*\)\s*\{', src)
    if not match:
        raise ValueError('Missing function ' + name)
    # All functions extracted here use the kernel's column-zero closing brace.
    end = src.index('\n}', match.end())
    return src[match.start():end + 2] + '\n'


def extract(src):
    probe = function(src, 'mca_charger_thermal_probe')
    order = ['INIT_DELAYED_WORK(&info->init_voter_work,',
             'INIT_DELAYED_WORK(&info->wls_start_work, mca_thermal_wls_start_work)',
             'mca_strategy_ops_register(STRATEGY_FUNC_TYPE_THERMAL,',
             'mca_thermal_publish(info)', 'mca_thermal_queue_wls_start(info);',
             'if (waiting)', 'schedule_delayed_work(&info->init_voter_work,']
    positions = [probe.index(step) for step in order]
    if positions != sorted(positions):
        raise ValueError('Startup work must follow registration and publication')
    arm = probe[positions[-3]:probe.index(';', positions[-1]) + 1]
    stop = function(src, 'mca_charger_thermal_stop')
    first = stop.index('WRITE_ONCE(info->stopping, true);')
    release = stop.index('mca_thermal_unpublish(info);')
    drain = stop[first:release]
    if drain.split() != (
        'WRITE_ONCE(info->stopping, true); '
        'disable_delayed_work_sync(&info->wls_start_work); '
        'disable_delayed_work_sync(&info->init_voter_work);').split():
        raise ValueError('Stop and drain both workers before unpublishing thermal')
    if re.search(r'(_unregister|_remove_group|_log_register)\(', stop[:release]):
        raise ValueError('Dependency removed before the workers were drained')
    limit = re.search(r'(?m)^#define MCA_WLS_START_CHECKS\s+(\d+)\s*$', src)
    if not limit or int(limit[1]) != 3:
        raise ValueError('Unexpected online query budget')
    names = ['mca_thermal_record_error', 'mca_thermal_retry',
             'mca_thermal_wls_start_pending', 'mca_thermal_queue_wls_start',
             'mca_wireless_charger_thermal_poweroff_clear_voter',
             'mca_charger_thermal_process_event', 'mca_thermal_wls_start_work',
             'mca_charger_thermal_init_voter_work']
    return (limit[0] + '\n' + ''.join(function(src, name) for name in names) +
            'static void arm(struct mca_thermal_info *info, int waiting) {\n' +
            arm + '\n}\nstatic void drain(struct mca_thermal_info *info) {\n' +
            drain + '\n}\n')


PRE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
enum { STRATEGY_FUNC_TYPE_BASIC_WIRELESS = 7, STRATEGY_STATUS_TYPE_ONLINE = 9 };
enum { MCA_EVENT_USB_CONNECT = 1, MCA_EVENT_USB_DISCONNECT,
       MCA_EVENT_CHARGE_TYPE_CHANGE, MCA_EVENT_WIRELESS_CONNECT,
       MCA_EVENT_WIRELESS_DISCONNECT, MCA_EVENT_WIRELESS_EPP_MODE };
enum { THERMAL_MODE_WIRELESS_MAX = 11, THERMAL_MODE_WIRELESS_LEGACY_MAX = 10 };
struct work_struct { int queued; };
struct delayed_work { struct work_struct work; };
struct mca_thermal_info {
    int online, wls_online, real_type;
    bool support_wireless, support_base_flip, sic_power_pending, stopping;
    bool wired_clear_pending, wireless_clear_pending, wireless_car_column;
    bool wls_event_seen;
    unsigned int wls_start_checks;
    struct { bool voter_ok; } wireless_ctrl_info;
    int wireless_voter[THERMAL_MODE_WIRELESS_MAX], wls_flip_voter;
    struct delayed_work init_voter_work, wls_start_work;
};
static struct mca_thermal_info dev, *g_wlscharger_thermal_info;
static int wired_runs, wired_votes, drains;
static int thermal_info_lock, calls, clears, applies, rc, present;
static bool myron, retained, detach_in_vote, stop_in_query;
static int event_in_query;
#define CONFIG_TARGET_PRODUCT_MYRON myron
#define IS_ENABLED(x) (x)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define rcu_access_pointer(x) (x)
#define msecs_to_jiffies(n) (n)
#define mca_log_info(...) ((void)0)
#define container_of(p,type,member) ((type *)((char *)(p)-offsetof(type, member)))
#define mca_charger_thermal_sic_initial_chg_curr(...) 0
#define mca_charger_thermal_init_wired_voter(...) (++wired_runs, 0)
#define mca_charger_thermal_poweroff_clear_voter(...) 0
#define mca_charger_thermal_handle_limit(...) (++wired_votes, 0)
#define mca_charger_thermal_flip_handle_limit(...) 0
#define mca_wireless_charger_thermal_flip_handle_limit(...) 0
#define mca_charger_thermal_init_wireless_voter(i) ((i)->wireless_ctrl_info.voter_ok ? 0 : -EAGAIN)
#define mca_wireless_charger_thermal_handle_limit(i,...) fake_apply(i)
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static void schedule_delayed_work(struct delayed_work *w, int delay) {
    assert(!thermal_info_lock && delay == 1000 && !drains);
    assert(w == &dev.init_voter_work || w == &dev.wls_start_work);
    w->work.queued = 1;
}
static void disable_delayed_work_sync(struct delayed_work *w) {
    assert(!thermal_info_lock && dev.stopping && g_wlscharger_thermal_info == &dev);
    assert(!drains ? w == &dev.wls_start_work : w == &dev.init_voter_work);
    ++drains;
    w->work.queued = 0;
}
static int mca_vote(int voter, const char *name, bool on, int value) {
    assert(!thermal_info_lock && !on && !value);
    ++clears;
    retained = false;
    return 0;
}
static int fake_apply(struct mca_thermal_info *info);
static int mca_strategy_func_get_status(int type, int status, void *value);
'''

POST = r'''
static void send_edge(int edge) {
    assert(!thermal_info_lock);
    assert(mca_charger_thermal_process_event(edge, 0, &dev) == 0);
    assert(!thermal_info_lock);
}
static int fake_apply(struct mca_thermal_info *info) {
    assert(!thermal_info_lock && info == &dev && info->wls_online);
    ++applies;
    if (detach_in_vote) {
        detach_in_vote = false;
        send_edge(MCA_EVENT_WIRELESS_DISCONNECT);
    }
    retained = true; /* The last vote can land after a concurrent detach. */
    return 0;
}
static int mca_strategy_func_get_status(int type, int status, void *value) {
    assert(!thermal_info_lock && g_wlscharger_thermal_info == &dev);
    assert(type == STRATEGY_FUNC_TYPE_BASIC_WIRELESS && status == STRATEGY_STATUS_TYPE_ONLINE);
    assert(!dev.stopping && dev.wireless_ctrl_info.voter_ok);
    ++calls;
    *(int *)value = present;
    if (event_in_query)
        send_edge(event_in_query);
    if (stop_in_query)
        dev.stopping = true;
    return rc;
}
static void reset(void) {
    assert(!thermal_info_lock);
    memset(&dev, 0, sizeof(dev));
    dev.support_wireless = dev.wireless_ctrl_info.voter_ok = true;
    g_wlscharger_thermal_info = &dev;
    calls = clears = applies = rc = event_in_query = 0;
    wired_runs = wired_votes = drains = 0;
    dev.online = true; /* USB must not be replayed by a wireless status check. */
    myron = retained = true;
    detach_in_vote = stop_in_query = false;
    present = 1;
}
static int pending(void) { return dev.wls_start_work.work.queued; }
static int init_pending(void) { return dev.init_voter_work.work.queued; }
static void tick(void) {
    int old_runs = wired_runs, old_votes = wired_votes;
    assert(pending() && !init_pending());
    dev.wls_start_work.work.queued = 0;
    mca_thermal_wls_start_work(&dev.wls_start_work.work);
    assert(!thermal_info_lock && !init_pending());
    assert(wired_runs == old_runs && wired_votes == old_votes);
}
static void init_tick(void) {
    assert(init_pending());
    dev.init_voter_work.work.queued = 0;
    mca_charger_thermal_init_voter_work(&dev.init_voter_work.work);
    assert(!thermal_info_lock);
}
int main(void) {
    reset(); arm(&dev, 0); tick();
    assert(calls == 1 && applies == 1 && dev.wls_online && !clears && !pending());
    arm(&dev, 1); init_tick(); /* unrelated later voter work must not query again */
    assert(calls == 1 && dev.wls_online && !pending() && wired_votes == 1);
    send_edge(MCA_EVENT_WIRELESS_DISCONNECT);
    assert(!dev.wls_online && !retained && !dev.wireless_clear_pending);

    reset(); present = 0; arm(&dev, 0); tick();
    assert(calls == 1 && !pending() && retained && !applies && !clears && !dev.wls_online);
    arm(&dev, 1); init_tick(); assert(calls == 1 && retained && !pending());
    send_edge(MCA_EVENT_WIRELESS_CONNECT);
    assert(dev.wls_online && applies == 1);

    reset(); arm(&dev, 0); rc = -ENODEV; tick();
    assert(pending() && retained && !clears && !applies);
    rc = -EOPNOTSUPP; tick(); rc = 0; tick();
    assert(calls == 3 && !pending() && applies == 1 && dev.wls_online);

    for (int i = 0; i < 4; i++) {
        reset(); arm(&dev, 0);
        rc = i == 0 ? -1 : i == 1 ? -ENODEV : 0;
        present = i == 2 ? -1 : i == 3 ? 2 : 1;
        tick(); tick(); tick();
        assert(calls == 3 && !pending() && retained && !clears && !applies && !dev.wls_online);
        arm(&dev, 1); init_tick(); assert(calls == 3 && !pending());
    }

    reset(); arm(&dev, 0); send_edge(MCA_EVENT_WIRELESS_DISCONNECT); tick();
    assert(!calls && !applies && !retained && !dev.wls_online && dev.wls_event_seen);
    reset(); arm(&dev, 0); rc = -1; tick();
    send_edge(MCA_EVENT_WIRELESS_DISCONNECT); rc = 0; tick();
    assert(calls == 1 && !dev.wls_online && !retained && !pending());

    reset(); arm(&dev, 0); event_in_query = MCA_EVENT_WIRELESS_DISCONNECT; tick();
    assert(calls == 1 && !dev.wls_online && !applies && !retained && !pending());
    reset(); arm(&dev, 0); event_in_query = MCA_EVENT_WIRELESS_CONNECT; present = 0; tick();
    assert(calls == 1 && dev.wls_online && applies == 1 && !clears && !pending());
    reset(); arm(&dev, 0); detach_in_vote = true; tick();
    assert(calls == 1 && !dev.wls_online && !retained && !pending());

    reset(); arm(&dev, 0); stop_in_query = true; tick();
    assert(calls == 1 && !dev.wls_online && !applies && retained && !pending());
    reset(); arm(&dev, 0); dev.stopping = true; tick(); assert(!calls && !pending());
    reset(); arm(&dev, 1); assert(pending() && init_pending()); drain(&dev);
    assert(dev.stopping && drains == 2 && !pending() && !init_pending());
    mca_thermal_queue_wls_start(&dev); assert(!pending());
    reset(); g_wlscharger_thermal_info = NULL; arm(&dev, 1); init_tick();
    assert(!calls && !pending());
    g_wlscharger_thermal_info = &dev; arm(&dev, 0); tick(); assert(calls == 1 && dev.wls_online);
    reset(); dev.wireless_ctrl_info.voter_ok = false; arm(&dev, 1); init_tick();
    assert(!calls && !pending() && init_pending());
    dev.wireless_ctrl_info.voter_ok = true; init_tick();
    assert(!calls && !init_pending() && pending()); tick();
    assert(calls == 1 && applies == 1 && !pending());
    for (int i = 0; i < 3; i++) {
        reset();
        if (i == 0) myron = false;
        if (i == 1) dev.support_base_flip = true;
        if (i == 2) dev.support_wireless = false;
        arm(&dev, 0); assert(!pending()); arm(&dev, 1); init_tick();
        assert(!calls && !pending() && !clears && !applies);
    }
    puts("PASS MCA wireless startup: registration, online replay, retries, events, detach, USB isolation, teardown, scope");
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel-root', type=Path, required=True)
    parser.add_argument('--source', type=Path)
    parser.add_argument('--zig', type=Path)
    parser.add_argument('--source-only', action='store_true')
    args = parser.parse_args()
    src = args.source or (args.kernel_root / 'drivers/power/supply/mca/mca_strategy/'
                          'strategy_charger/mca_charger_thermal.c')
    code = PRE + extract(src.read_text(encoding='utf-8')) + POST
    if args.source_only:
        print('PASS MCA startup source extraction and registration order')
        return
    common = ['-UNDEBUG', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']
    compiler = ([str(args.zig), 'cc', '-fno-sanitize=undefined'] if args.zig else
                ['cc', '-fsanitize=undefined', '-fno-sanitize-recover=undefined'])
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp) / 'start.c'
        exe = c.with_suffix('.exe' if os.name == 'nt' else '')
        c.write_text(code, encoding='utf-8')
        subprocess.run(compiler + common + [str(c), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=15)


if __name__ == '__main__':
    main()
