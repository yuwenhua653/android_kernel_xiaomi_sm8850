#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile the real wired parser and selector for P1 and legacy products."""
import os
import re
import subprocess as sp
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
charger = root / 'drivers/power/supply/mca/mca_strategy/strategy_charger'
source = (charger / 'mca_strategy_quickchg.c').read_text(encoding='utf8')
header = (charger / 'inc/mca_quick_charger.h').read_text(encoding='utf8')
# MiCode/kernel_devicetree:nezha-w-oss, qcom/nezha-charger-common.dtsi
# vstep_para and qcom/mca.dtsi vstep_dec_para, in device-tree order.
UP = [
    1, 300, 2000, 0, 2,
    2, 300, 2000, 0, 4,
    4, 300, 8000, 0, 30,
    4, 300, 3000, 0, 25,
    4, 300, 1500, 0, 13,
    4, 300, 1000, 0, 10,
    4, 300, 500, 0, 5,
    1, 800, 2000, 0, 2,
    2, 800, 2000, 0, 4,
    4, 800, 8000, 0, 10,
    4, 800, 6000, 0, 5,
    4, 800, 4000, 0, 2,
]
DOWN = [
    1, 0, 2000, 0, 2,
    2, 0, 2000, 0, 4,
    2, 0, 0, 0, 2,
    4, 0, 8000, 0, 20,
    4, 0, 4000, 0, 10,
    4, 0, 1000, 0, 5,
    4, 0, 0, 0, 2,
]

def between(code, first, last):
    start = code.index(first)
    return code[start:code.index(last, start)]

def program():
    rows = between(header, '/* volt step para */', '/* single cp limit para */')
    selector = between(source, '#ifdef CONFIG_TARGET_PRODUCT_NEZHA\n/* The two P1', '#define QUICK_CHARGE_TERMATIN_TIMEOUT')
    selector += between(source, 'static int mca_quick_charge_get_vstep(s64', '#define OVER_VOLATGE_COUNT')
    parser = between(source, '#ifdef CONFIG_TARGET_PRODUCT_NEZHA\n#define NEZHA_VSTEP_COLS',
                     'static void mca_quick_charge_parse_pmic_single_cp_charging_info')
    step = re.search(r'^#define MCA_QUICK_CHG_DEFAULT_VSTEP .+$', header, re.M)[0]
    assert 'mca_quick_charge_get_vstep((s64)cur_max - ibat, info, vbat_th)' in source
    return '\n'.join([PRE, step, rows, STUBS, selector, parser,
                      'static const int up[] = {' + ','.join(map(str, UP)) + '};',
                      'static const int down[] = {' + ','.join(map(str, DOWN)) + '};', TEST])

PRE = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
typedef int64_t s64;
typedef uint32_t u32;
#ifndef max
#define max(a,b) ((a)>(b)?(a):(b))
#endif
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define FG_IC_MASTER 0
#define CHECK(x) do {if (!(x)) {fprintf(stderr, "FAIL %d %s\n", __LINE__, #x); exit(1);}} while(0)
'''

STUBS = r'''
struct device_node {int up[85], down[85], n, d, bad; u32 cycle, mv;};
struct device { struct device_node *of_node; };
struct point {int voltage;};
struct mca_quick_charge_volt_para_info {int volt_para_size; struct point *volt_para;};
struct mca_quick_charge_info {
    struct device *dev;
    struct mca_quick_charge_volt_step_para vstep_para[VSTEP_PARA_MAX_GROUP];
#ifdef CONFIG_TARGET_PRODUCT_NEZHA
    struct nezha_vstep_profile steps;
#endif
    struct {
        int cur_stage[1], vbat[1], ratio;
        struct mca_quick_charge_volt_para_info *cur_volt_para[1];
    } proc_data;
};
static int mca_parse_dts_string_array(struct device_node *np, const char *key,
                                      int *data, int nr, int width) {
    int dec = !strcmp(key, "vstep_dec_para");
    int n = dec ? np->d : np->n;
    if (n <= 0 || n > nr*width || n%width || np->bad==3) return -EINVAL;
    memcpy(data, dec ? np->down : np->up, (size_t)n*sizeof(int));
    return n;
}
#ifdef CONFIG_TARGET_PRODUCT_NEZHA
static int cc, failed, calls;
static int strategy_class_fg_ops_get_cyclecount(int *cycles) {
    calls++; *cycles = cc; return failed;
}
static int of_property_count_u32_elems(struct device_node *np, const char *key) {
    (void)key; return np->bad==1 ? 2 : 1;
}
static int of_property_read_u32(struct device_node *np, const char *key, u32 *out) {
    *out = !strcmp(key, "drop_fv_cycle") ? np->cycle : np->mv;
    return np->bad==2 ? -EINVAL : 0;
}
static const void *of_find_property(struct device_node *np, const char *key, void *len) {
    (void)len;
    if (!strcmp(key, "drop_fv_cycle")) return np->cycle ? np : NULL;
    if (!strcmp(key, "drop_fv_value")) return np->mv ? np : NULL;
    CHECK(!strcmp(key, "vstep_dec_para")); return np->d ? np : NULL;
}
#endif
'''

TEST = r'''
static struct device_node dt;
static struct device dev = {&dt};
static struct mca_quick_charge_info i;
static struct point point[] = {{4100}, {4300}, {4500}};
static struct mca_quick_charge_volt_para_info curve = {3,point};
static void reset(void) {
    memset(&i,0,sizeof(i)); memset(&dt,0,sizeof(dt));
    i.dev=&dev; i.proc_data.ratio=4; i.proc_data.vbat[0]=3800;
    i.proc_data.cur_volt_para[0]=&curve;
    dt.cycle=300; dt.mv=20; dt.n=60; dt.d=35;
    memcpy(dt.up, up, sizeof(up)); memcpy(dt.down, down, sizeof(down));
}
static int step(s64 delta) {return mca_quick_charge_get_vstep(delta,&i,4100);}
#ifdef CONFIG_TARGET_PRODUCT_NEZHA
/* Independent 407 boundary oracle for the two P1 tables. */
static int expected(int ratio, int stage, int cycles, int gap, int vbat, int target) {
    int k;
    if (gap<=0) {
        if (ratio==1) return gap<=-2000 ? 40:20;
        if (ratio==2) return gap<=-2000 ? 80:40;
        if (ratio!=4) return 20;
        return gap<=-8000 ? 400 : gap<=-4000 ? 200 : gap<=-1000 ? 100 : 40;
    }
    if (stage==5 || cycles<0 || cycles>=800 || vbat>=(cycles>=300?4420:4400)
        || vbat>target) return 20;
    if (ratio==1 || ratio==2) k=gap>=2000 ? 2*ratio : 1;
    else if (ratio!=4) return 20;
    else if (cycles<=300) k=gap>=8000?30:gap>=3000?25:gap>=1500?13:gap>=1000?10:gap>=500?5:1;
    else k=gap>=8000?10:gap>=6000?5:gap>=4000?2:1;
    if (stage&1) k/=2;
    return k?20*k:20;
}
static void reject(void) {
    mca_quick_charge_parse_vstep_para(&i);
    CHECK(!i.steps.up_count && !i.steps.down_count && step(8000)==20 && step(-8000)==20);
    reset();
}
static void verify(void) {
    int idx,cy,b,g,r,s,t,got,n=0;
    int ratios[]={1,2,3,4}, cs[]={-1,0,299,300,301,799,800,801};
    int volts[]={3800,4099,4100,4101,4299,4300,4399,4400,4419,4420,4500};
    int gaps[]={-8001,-8000,-7999,-4000,-3999,-2000,-1999,-1000,-999,-1,0,1,
                499,500,999,1000,1499,1500,1999,2000,2999,3000,3999,4000,5999,6000,7999,8000,8001};
    reset(); mca_quick_charge_parse_vstep_para(&i);
    CHECK(i.steps.up_count==12 && i.steps.down_count==7);
    for(r=0;r<4;r++) for(cy=0;cy<8;cy++) for(s=0;s<6;s++)
    for(b=0;b<11;b++) for(g=0;g<29;g++) {
        cc=cs[cy]; i.proc_data.ratio=ratios[r]; i.proc_data.cur_stage[0]=s;
        i.proc_data.vbat[0]=volts[b]; t=point[s/2].voltage;
        got=mca_quick_charge_get_vstep(gaps[g],&i,t);
        CHECK(got==expected(ratios[r],s,cc,gaps[g],volts[b],t)); n++;
    }
    reset(); mca_quick_charge_parse_vstep_para(&i);
    cc=0; failed=-1; calls=0;
    CHECK(step(8000)==20 && step(-8000)==400 && calls==1);
    failed=0; i.proc_data.cur_volt_para[0]=NULL; CHECK(step(8000)==20);
    i.proc_data.cur_volt_para[0]=&curve;
    i.proc_data.cur_stage[0]=-1; CHECK(step(8000)==20);
    i.proc_data.cur_stage[0]=6; CHECK(step(8000)==20);
    i.proc_data.cur_stage[0]=0; i.proc_data.vbat[0]=0; CHECK(step(8000)==20);
    i.proc_data.vbat[0]=3800; CHECK(step((s64)INT_MIN-INT_MAX)==400);
    dt.up[13]=301; mca_quick_charge_parse_vstep_para(&i); CHECK(step(8000)==500);
    dt.up[13]=300; mca_quick_charge_parse_vstep_para(&i); CHECK(step(8000)==600);
    dt.down[34]=INT_MAX; reject();
    dt.n=59; reject(); dt.n=85; reject(); dt.d=34; reject(); dt.d=85; reject();
    dt.n=0; reject(); dt.d=0; reject(); dt.n=15; dt.d=0; reject();
    dt.n=3; dt.d=0; reject();
    dt.n=3; dt.d=0; dt.cycle=0; dt.mv=0; i.proc_data.ratio=1; reject();
    dt.n=15; dt.d=0; dt.cycle=0; dt.mv=0; reject();
    dt.up[59]=-1; reject(); dt.up[14]=31; reject(); dt.down[19]=21; reject();
    dt.up[0]=3; reject(); dt.up[1]=-1; reject(); dt.up[2]=-1; reject();
    dt.up[3]=-1; reject(); dt.up[4]=0; reject();
    dt.cycle=299; reject(); dt.mv=21; reject();
    for(idx=1;idx<=3;idx++){dt.bad=idx;reject();}
    printf("PASS Nezha: 12 up + 7 down, %d selection cases, invalid DT and gauge failures\n",n);
}
#endif
int main(void){
#ifdef CONFIG_TARGET_PRODUCT_NEZHA
    verify();
#else
    reset(); mca_quick_charge_parse_vstep_para(&i);
    CHECK(step(8000)==20 && step(-8000)==20);
#endif
    reset(); dt.d=0; dt.n=6; dt.cycle=0; dt.mv=0;
    dt.up[0]=4; dt.up[1]=2000; dt.up[2]=3;
    dt.up[3]=4; dt.up[4]=500; dt.up[5]=2;
    mca_quick_charge_parse_vstep_para(&i);
    CHECK(step(2000)==60 && step(500)==40 && step(-499)==20);
    i.proc_data.cur_stage[0]=1; CHECK(step(2000)==20 && step(-2000)==60);
    puts("PASS legacy three-column CC/CV and decrease");
    return 0;
}
'''

if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        (path/'test.c').write_text(program(), encoding='utf8')
        for nezha in (True, False):
            flags = ['-DCONFIG_TARGET_PRODUCT_NEZHA=1'] if nezha else []
            if os.name == 'nt':
                cmd = ['cl', '/nologo', '/std:c11', '/W3', '/WX', '/utf-8',
                       *flags, 'test.c', '/Fe:test.exe']
                out = 'test.exe'
            else:
                cmd = [os.environ.get('CC','cc'), '-std=gnu11','-Wall','-Wextra',
                       '-Werror','-Wno-unused-parameter', '-fsanitize=address,undefined',
                       '-fno-sanitize-recover=all', '-fno-pie', '-no-pie', *flags,
                       'test.c','-o','test']
                out = 'test'
            sp.run(cmd, cwd=path, check=True)
            sp.run([str(path/out)], cwd=path, check=True, timeout=25)
