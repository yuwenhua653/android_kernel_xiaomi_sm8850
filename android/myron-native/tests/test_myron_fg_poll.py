#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise Myron suspend, resume, capacity validation and trace points on a fake clock."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
DIR = Path('drivers/power/supply/mca/mca_strategy/strategy_fg')

def match(pattern, body):
    records = re.findall(pattern, body, re.M | re.S)
    if len(records) != 1:
        raise ValueError('Missing or ambiguous ' + pattern)
    return records[0]


prolog = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#define IS_ENABLED(x) (x)
#define POWER_SUPPLY_STATUS_CHARGING 2
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define clamp_t(type, x, lo, hi) ((type)(x)<(lo)?(lo):((type)(x)>(hi)?(hi):(x)))
#define msecs_to_jiffies(x) (x)
typedef long long s64, ktime_t;
typedef int pm_message_t;
static ktime_t tick;
static ktime_t ktime_get_boottime(void) { return tick; }
static ktime_t ktime_add_ms(ktime_t a, int b) { return a+b; }
static s64 ktime_ms_delta(ktime_t a, ktime_t b) { return a-b; }
static int queued=-1, reports, bad;
static char msg[400];
static void trace(const char *fmt, ...) __attribute__((format(printf,1,2)));
static void trace(const char *fmt, ...) {
    va_list args; va_start(args,fmt); vsnprintf(msg,sizeof(msg),fmt,args); va_end(args); ++reports;
}
#define dev_info_ratelimited(dev, ...) trace(__VA_ARGS__)
#define dev_warn_ratelimited(dev, ...) (++bad)
#define platform_get_drvdata(p) ((p)->data)
struct strategy_fg {
    bool power_present, charging_done, resume_update_soc, start_force_full, is_eu_model, eu_policy_valid;
    int update_period, update_interval, monitor_work, chg_status;
    int batt_ui_soc, batt_rsoc, batt_rm, batt_fcc, batt_current, batt_temperature;
    ktime_t suspend_time, myron_poll_due;
    struct myron_fg_sample myron_sample;
    struct { int fcc; } batt_info;
};
struct platform_device { struct strategy_fg *data; };
static void cancel_delayed_work_sync(int *work) { (void)work; queued=-1; }
static void mca_queue_delayed_work(int *work,int delay) { (void)work; if(queued<0) queued=delay; }
static void mca_mod_delayed_work(int *work,int delay) { (void)work; queued=delay; }
'''

checks = r'''
static void test_schedule(void)
{
    struct strategy_fg fg={.update_period=-1, .power_present=true};
    struct platform_device p={&fg};
    int count=0;
    for (int period=1000; period<=5000; period+=4000) {
        for (int age=0;age<=period+750;age++) {
            tick=40000; queued=-1; fg.update_interval=period;
            schedule(&fg);
            assert(queued==period);
            tick+=age;
            fg.suspend_time=tick;
            assert(!strategy_fg_suspend(&p,0) && queued==-1);
            assert(!strategy_fg_resume(&p) && !fg.resume_update_soc);
            assert(queued==(CONFIG_TARGET_PRODUCT_MYRON?(age<period?period-age:0):10000));
            ++count;
        }
    }
    tick=100000; fg.update_interval=5000; queued=-1;
    schedule(&fg);
    for (int i=1;i<=12;i++) {
        tick+=350; strategy_fg_suspend(&p,0); tick+=100;
        strategy_fg_resume(&p);
        assert(!fg.resume_update_soc);
        assert(queued==(CONFIG_TARGET_PRODUCT_MYRON?(i<12?5000-450*i:0):10000));
    }
    strategy_fg_suspend(&p,0); tick+=3796300; strategy_fg_resume(&p);
    assert(fg.resume_update_soc && queued==0);
    strategy_fg_suspend(&p,0); tick+=4000; queued=1000;
    strategy_fg_resume(&p);
    assert(fg.resume_update_soc && queued==(CONFIG_TARGET_PRODUCT_MYRON?0:1000));
    for(int mode=0;mode<3;mode++) {
        fg.power_present=(mode!=0); fg.charging_done=(mode==1); fg.update_period=(mode==2?8000:-1);
        strategy_fg_suspend(&p,0); tick+=50; strategy_fg_resume(&p);
        assert(queued==10000 && !fg.resume_update_soc);
    }
    fg.update_period=-1; fg.myron_poll_due=tick+30000;
    plug(&fg); strategy_fg_suspend(&p,0); tick+=270; strategy_fg_resume(&p);
    assert(queued==(CONFIG_TARGET_PRODUCT_MYRON?730:10000));
    strategy_fg_suspend(&p,0); tick+=80; queued=50; strategy_fg_resume(&p);
    assert(queued==50);
    p.data=NULL;
    assert(strategy_fg_suspend(&p,0)==-1 && strategy_fg_resume(&p)==-1);
    printf("PASS product=%d, %d poll deadlines, repeated sleep, plug, full, override and long resume\n",
           CONFIG_TARGET_PRODUCT_MYRON,count);
}
static void test_charge(void)
{
    struct strategy_fg fg={.power_present=true,.batt_fcc=6824000,.batt_ui_soc=1,.batt_rsoc=0};
    for(int fcc=-100;fcc<1200;fcc++) {
        fg.batt_info.fcc=fcc;
        assert(validate(&fg)==(CONFIG_TARGET_PRODUCT_MYRON && fcc<1000?-ERANGE:0));
    }
    assert(bad==1100*CONFIG_TARGET_PRODUCT_MYRON);
#if CONFIG_TARGET_PRODUCT_MYRON
    tick=10000; myron_fg_trace_sample(&fg);
    assert(reports==1 && strstr(msg,"dt_ms=-1") && strstr(msg,"policy=-1"));
    tick+=5000; myron_fg_trace_sample(&fg); assert(reports==1);
    tick+=55000; myron_fg_trace_sample(&fg); assert(reports==2);
    tick+=489000; fg.batt_rm=13000; myron_fg_trace_sample(&fg);
    assert(reports==3 && strstr(msg,"rm_uah=0->13000"));
    tick+=48000; fg.batt_rm=104000; fg.batt_ui_soc=fg.batt_rsoc=2; myron_fg_trace_sample(&fg);
    assert(reports==4 && strstr(msg,"ui=1->2"));
    for(int i=3;i<=96;i++) {
        tick+=27000; fg.batt_ui_soc=fg.batt_rsoc=i; myron_fg_trace_sample(&fg);
    }
    assert(reports==4);
    tick+=414713; fg.batt_ui_soc=fg.batt_rsoc=97; myron_fg_trace_sample(&fg);
    tick+=373761; fg.batt_ui_soc=fg.batt_rsoc=98; fg.batt_rm=6657000; myron_fg_trace_sample(&fg);
    tick+=15365; fg.batt_ui_soc=fg.batt_rsoc=99; fg.batt_rm=6733000; myron_fg_trace_sample(&fg);
    assert(reports==7 && !fg.myron_sample.confirm);
    tick+=20474; fg.batt_fcc=fg.batt_rm=6002000; fg.batt_ui_soc=fg.batt_rsoc=100;
    fg.batt_current=-430000; fg.batt_temperature=188;
    myron_fg_trace_sample(&fg);
    assert(reports==8 && strstr(msg,"fcc_uah=6824000->6002000") && strstr(msg,"ui=99->100"));
    assert(fg.myron_sample.confirm && fg.batt_fcc==6002000 && fg.batt_rm==6002000 && fg.batt_ui_soc==100);
    tick+=5000; myron_fg_trace_sample(&fg); assert(reports==9 && !fg.myron_sample.confirm);
    tick+=5000; myron_fg_trace_sample(&fg); assert(reports==9);
    fg.batt_fcc=6824000; tick+=5000; myron_fg_trace_sample(&fg);
    assert(reports==10 && fg.myron_sample.confirm);
    struct strategy_fg two={.batt_ui_soc=64, .batt_rsoc=64, .batt_fcc=6824000, .batt_rm=4372000};
    myron_fg_trace_sample(&two); assert(reports==10);
    tick+=3803000; two.batt_ui_soc=two.batt_rsoc=71; two.batt_rm=4848000;
    myron_fg_trace_sample(&two);
    assert(reports==11 && two.batt_ui_soc==71 && strstr(msg,"ui=64->71") && strstr(msg,"dt_ms=3803000"));
    puts("PASS deep recovery, 97-100, FCC rescale and confirmation, 64-71, separate devices");
#endif
}
int main(void) { test_schedule(); test_charge(); return 0; }
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel-root', type=Path, required=True)
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    compiler = shutil.which(args.cc)
    if not compiler:
        raise SystemExit('No host C compiler: ' + args.cc)
    fg = args.kernel_root/DIR
    source = (fg/'mca_strategy_fg.c').read_text(encoding='utf8')
    header = (fg/'inc/strategy_fg.h').read_text(encoding='utf8')


    def function(name):
        return match(r'^static (?:int|void) ' + name + r'\([^;]+?\n\{.*?^\}', source)

    # Lock the shared policy to its pre-Myron source. Ignore product-only
    # blocks, and check the remainder of each complete function, including
    # whitespace, before compiling both product variants.
    shared_policy = {
        'strategy_fg_monitor_workfunc':
            '4c8df91ddb85345d67abf431e45fa5d67892e5c4a90afa52f1eb3ab8a7e23c32',
        'mca_strategy_update_fg_info':
            'ae664a118451b8e5fe59a70486323734f1efc0d627967ee9b6ba60e96151566f',
        'strategy_fg_resume':
            'e32bcf6f7bde52566b413655a13f26150454d0869b24a12cecad566cde409a8c',
        'strategy_fg_suspend':
            '67bb8cbe2ca9bcd4fc86947152eadde01ad1baa97b605d5b8c65e6ff70e97150',
        'strategy_fg_adjust_interval':
            '06f866dd3aee9c253f7dd25ab9154bdfb1b88160b3baeb91cc3532eea0e1398f',
        'fg_update_status':
            '2f4764f97dfd9a3b806cd515c94b9a6fa39943f31f94e4713da2de98c8c92e3e',
        'strategy_fg_report_battery_status_changed':
            'ffc85dbd7c10e42f31720f09a07c5de8ddc643d24a6f7bd60869b3b5c9b5bde1',
        'mca_strategy_single_force_fw_report_full':
            'abf6e285a637e80c9ddd0a778ef1ad78c648527e7f6d27dd3939d6db7cfce739',
        'mca_strategy_check_sigle_termination':
            '0f1729e4550cb375e50bea9c63da54d71257673098aafab131e9280f741c4ec8',
    }
    for name, expected in shared_policy.items():
        shared = re.sub(r'^#if IS_ENABLED\(CONFIG_TARGET_PRODUCT_MYRON\)\n.*?^#endif\n',
                        '', function(name), flags=re.S | re.M)
        if hashlib.sha256(shared.encode()).hexdigest() != expected:
            raise ValueError('Review shared policy change: ' + name)

    defines = '\n'.join(re.findall(r'^#define STRATEGY_FG_(?:WORK_INTERVAL_\w+|RESUME_UPDATE_TIME_MS|UPDATE_PERIOD_NONE) .+$',
                                    source, flags=re.M))
    sample = match(r'^struct myron_fg_sample \{.*?^\};', header)
    monitor = function('strategy_fg_monitor_workfunc')
    schedule = match(r'^\tstrategy_fg_adjust_interval\(fg\);\n(.*?);?\n\}', monitor)
    plug = match(r'^\t\t(WRITE_ONCE\(info->myron_poll_due,.*?;)\n', source)
    guard = match(r'(^#if IS_ENABLED\(CONFIG_TARGET_PRODUCT_MYRON\).*?^#endif\n)',
                  function('mca_strategy_update_fg_info'))
    if not re.search(r'ret = fg_update_status\(fg, prohibit_jump\);\s*#if IS_ENABLED\(CONFIG_TARGET_PRODUCT_MYRON\)'
                     r'\s*if \(!ret\)\s*myron_fg_trace_sample\(fg\);\s*#endif', monitor):
        raise ValueError('diagnostic snapshots must use successful monitor samples only')
    if source.index(guard) >= source.index('fg->batt_fcc = fg->batt_info.fcc;'):
        raise ValueError('FCC validation must precede publishing the new value')

    unit = '\n'.join([defines, '#include <stdbool.h>\ntypedef long long ktime_t;', sample, prolog,
                      '#if CONFIG_TARGET_PRODUCT_MYRON', function('myron_fg_trace_sample'),
                      function('myron_fg_resume_delay'), '#endif',
                      function('strategy_fg_suspend'), function('strategy_fg_resume'),
                      'static void schedule(struct strategy_fg *fg) {', schedule, '; }',
                      'static void plug(struct strategy_fg *info) { (void)info;',
                      '#if CONFIG_TARGET_PRODUCT_MYRON', plug, '#endif', '}',
                      'static int validate(struct strategy_fg *fg) { (void)fg;', guard, 'return 0; }', checks])
    with tempfile.TemporaryDirectory(dir=HERE if os.name == 'nt' else None) as td:
        temp = Path(td)
        c, exe = temp/'test.c', temp/('test.exe' if os.name == 'nt' else 'test')
        c.write_bytes(unit.encode())
        env = dict(os.environ, TEMP=td, TMP=td, TMPDIR=td)
        for target in ('0', '1'):
            subprocess.run([compiler, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-O2',
                            '-Wno-unused-function', '-Wno-unused-parameter', '-DCONFIG_TARGET_PRODUCT_MYRON=' + target,
                            *([] if os.name == 'nt' else ['-fsanitize=undefined', '-fno-sanitize-recover=all']),
                            str(c), '-o', str(exe)], env=env, check=True, timeout=45)
            subprocess.run([str(exe)], env=env, check=True, timeout=20)


if __name__ == '__main__':
    main()
