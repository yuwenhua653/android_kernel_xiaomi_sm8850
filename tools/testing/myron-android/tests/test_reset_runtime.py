#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Fault injection for the opt-in clock-controller reset runtime reference."""
from pathlib import Path
import re, subprocess, sys, tempfile
k=Path(sys.argv[1] if len(sys.argv)>1 else 'kernel')
src=(k/'drivers/clk/qcom/reset.c').read_text()
names=['update','apply','assert','deassert','pulse']
functions=[]
for name in names:
 m=re.search(r'^static int qcom_reset_runtime_'+name+r'\([^;{]*\)\s*\{.*?^\}',src,re.M|re.S)
 assert m,name
 functions.append(m[0])
stubs=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
typedef uint32_t u32;
#define BIT(x) (1u<<(x))
struct device { int dummy; };
struct regmap { int dummy; };
struct reset_controller_dev {struct device *dev;};
struct qcom_reset_map {unsigned int reg, bit, udelay, bitmask;};
struct qcom_reset_controller {const struct qcom_reset_map *reset_map;struct regmap *regmap;struct reset_controller_dev rcdev;};
static struct qcom_reset_map map={.reg=0x80a0,.bit=2};
static struct qcom_reset_controller ctrl={.reset_map=&map};
#define to_qcom_reset_controller(rcdev) (&ctrl)
static int refs,gets,puts,writes,reads,delays,get_error,write_error_at,read_error_at;
static unsigned int mask_seen,value_seen,delay_seen;
static int pm_runtime_resume_and_get(struct device *d){gets++;if(get_error)return get_error;refs++;return 0;}
static void pm_runtime_put(struct device *d){assert(refs==1);puts++;refs--;}
static int regmap_update_bits(struct regmap *m,unsigned int reg,u32 mask,u32 val){assert(refs==1&&reg==map.reg);writes++;mask_seen=mask;value_seen=val;return writes==write_error_at?-EIO:0;}
static int regmap_read(struct regmap *m,unsigned int reg,u32 *val){assert(refs==1&&reg==map.reg);reads++;*val=value_seen;return reads==read_error_at?-EFAULT:0;}
static void fsleep(unsigned long delay){assert(refs==1);delays++;delay_seen=delay;}
static void clear(void){assert(refs==0);gets=puts=writes=reads=delays=get_error=write_error_at=read_error_at=0;map.bitmask=map.udelay=0;}
'''
tests=r'''
int main(void){
 clear();assert(!qcom_reset_runtime_assert(&ctrl.rcdev,0));assert(gets==1&&puts==1&&writes==1&&reads==1&&delays==1&&delay_seen==4&&mask_seen==4&&value_seen==4);
 clear();map.bitmask=0x30;map.udelay=9;assert(!qcom_reset_runtime_deassert(&ctrl.rcdev,0));assert(mask_seen==0x30&&!value_seen&&delay_seen==9);
 clear();assert(!qcom_reset_runtime_pulse(&ctrl.rcdev,0));assert(gets==1&&puts==1&&writes==2&&reads==2&&delays==2&&!value_seen);
 clear();get_error=-EAGAIN;assert(qcom_reset_runtime_pulse(&ctrl.rcdev,0)==-EAGAIN);assert(gets==1&&!puts&&!writes&&!reads);
 clear();write_error_at=1;assert(qcom_reset_runtime_pulse(&ctrl.rcdev,0)==-EIO);assert(writes==1&&!reads&&!delays&&puts==1);
 clear();read_error_at=1;assert(qcom_reset_runtime_pulse(&ctrl.rcdev,0)==-EFAULT);assert(writes==1&&reads==1&&!delays&&puts==1);
 clear();write_error_at=2;assert(qcom_reset_runtime_pulse(&ctrl.rcdev,0)==-EIO);assert(writes==2&&reads==1&&delays==1&&puts==1);
 clear();read_error_at=2;assert(qcom_reset_runtime_pulse(&ctrl.rcdev,0)==-EFAULT);assert(writes==2&&reads==2&&delays==1&&puts==1);
 clear();puts("PASS runtime reset: reference covers complete pulse, resume refusal prevents MMIO, read/write errors propagate, reference balanced on every exit, native delay and bitmask honored");
}
'''.replace('puts("PASS','printf("PASS').replace('honored");','honored\\n");')
# Avoid the C stdio puts identifier in the counter.
stubs=stubs.replace('puts','put_count');tests=tests.replace('puts','put_count')
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'reset.c';p.write_text(stubs+'\n'.join(functions)+tests)
 subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(p),'-o',str(p.with_suffix(''))],check=True)
 subprocess.run([str(p.with_suffix(''))],check=True)
common=(k/'drivers/clk/qcom/common.c').read_text()
assert 'reset->rcdev.dev = dev;' in common
assert 'desc->reset_ops ?: &qcom_reset_ops' in common
users=[p.name for p in (k/'drivers/clk/qcom').glob('*.c') if '.reset_ops = &qcom_reset_runtime_ops' in p.read_text()]
assert sorted(users)==['evacc-canoe.c', 'videocc-canoe.c'],users
print('PASS runtime reset is opt-in only for Canoe EVACC and VIDEOCC')
