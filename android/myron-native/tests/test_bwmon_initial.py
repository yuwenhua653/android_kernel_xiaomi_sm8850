#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the real BWMON probe threshold selection with a fake monitor."""
import argparse
from pathlib import Path
import subprocess
import tempfile

p = argparse.ArgumentParser()
p.add_argument('--kernel-root', type=Path, required=True)
args = p.parse_args()
src = (args.kernel_root / 'drivers/soc/qcom/dcvs/bwmon.c').read_text()
body = src[src.index('static int start_monitor('):src.index('static void stop_monitor(')]
test = r'''
#include <assert.h>
#include <stdbool.h>
#define ktime_get() 0
#define dev_err(...) ((void)0)
#define KHZ_TO_MBPS(ib, width) (ib)
struct hwmon_node {
    unsigned long min_mbps, prev_ts, prev_ab, io_percent;
    struct { unsigned long ib; } cur_freqs[1];
    bool mon_started;
};
struct bw_hwmon {
    struct hwmon_node *node;
    unsigned long up_wake_mbps, down_wake_mbps;
    int (*start_hwmon)(struct bw_hwmon *, unsigned long);
};
static int fake_start(struct bw_hwmon *m, unsigned long initial)
{
    assert(initial == m->up_wake_mbps);
    assert(m->down_wake_mbps <= m->up_wake_mbps);
    return 0;
}
'''
test += body
test += r'''
int main(void)
{
    struct hwmon_node n = {.min_mbps = 1200, .io_percent = 100};
    struct bw_hwmon m = {.node = &n, .start_hwmon = fake_start};
    const unsigned long initial[] = {0, 267, 551, 1199, 1200, 1201, 8192};
    for (unsigned i = 0; i < sizeof(initial) / sizeof(initial[0]); ++i) {
        n.cur_freqs[0].ib = initial[i];
        assert(start_monitor(&m) == 0);
        assert(m.up_wake_mbps == initial[i]);
        assert(m.down_wake_mbps == (initial[i] > n.min_mbps ? n.min_mbps : 0));
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / 'test.c'
    c.write_text(test)
    exe = c.with_suffix('')
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS BWMON start thresholds')
