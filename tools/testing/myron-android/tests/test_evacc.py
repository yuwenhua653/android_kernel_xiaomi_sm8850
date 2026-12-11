#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise Canoe EVACC's actual memory handshake and runtime PM functions."""
from pathlib import Path
import re,subprocess,sys,tempfile
K=Path(sys.argv[1] if len(sys.argv)>1 else 'kernel')
src=(K/'drivers/clk/qcom/evacc-canoe.c').read_text()
def fn(name):
 m=re.search(r'^static [^;{}]*?\b'+name+r'\([^;{]*\)\s*\{.*?^\}',src,re.M|re.S)
 assert m,name
 return m[0]+'\n'
stubs=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
typedef uint32_t u32;
#define BIT(x) (1u<<(x))
#define GENMASK(h,l) (((1u<<((h)+1))-1)&~((1u<<(l))-1))
#define RPMH_REGULATOR_LEVEL_RETENTION 16
#define pr_err_ratelimited(...) ((void)0)
#define dev_err(...) ((void)0)
struct regmap {int dummy;};
struct clk_hw {int dummy;};
struct clk_regmap {struct regmap *regmap;};
static struct clk_regmap rclk;
#define to_clk_regmap(hw) (&rclk)
static u32 control,ack,last_mask;
static int write_err,branch_err,branch_on,branch_off,polls;
static int regmap_update_bits(struct regmap *r,u32 reg,u32 mask,u32 val) {
 assert(reg==0x8090 && mask==BIT(3));last_mask=mask;
 if(write_err)return write_err;
 control=(control&~mask)|(val&mask);return 0;
}
#define regmap_read_poll_timeout_atomic(r,reg,val,cond,a,b) \
 ({ polls++;assert((reg)==0x8090 && (b)==200); (val)=ack; (cond)?0:-ETIMEDOUT; })
static int branch_enable(struct clk_hw *hw){branch_on++;return branch_err;}
static void branch_disable(struct clk_hw *hw){branch_off++;}
static struct {int(*enable)(struct clk_hw*);void(*disable)(struct clk_hw*);} clk_branch2_ops={branch_enable,branch_disable};
struct clk {int dummy;};
struct eva_cc_runtime {struct clk *iface;bool iface_enabled;};
struct device {struct eva_cc_runtime *data;};
static void *dev_get_drvdata(struct device *d){return d->data;}
static int voltage,voltage_err,clk_err,clk_count,disabled;
static int canoe_set_access_level(unsigned int v){if(voltage_err)return voltage_err;voltage=v;return 0;}
static int clk_prepare_enable(struct clk *c){if(clk_err)return clk_err;clk_count++;return 0;}
static void clk_disable_unprepare(struct clk *c){assert(clk_count>0);clk_count--;}
static void pm_runtime_disable(struct device *d){disabled++;}
'''
tests=r'''
int main(void){
 struct clk_hw hw={};
 control=BIT(3)|BIT(7);ack=GENMASK(11,10);
 assert(eva_cc_mem_enable(&hw)==0 && branch_on==1);
 assert(control==BIT(7) && last_mask==BIT(3));
 ack=0;eva_cc_mem_disable(&hw);assert(branch_off==1 && control==(BIT(7)|BIT(3)));
 for(int i=0;i<2;i++) {
  ack=BIT(10+i);int before=branch_on;
  assert(eva_cc_mem_enable(&hw)==-ETIMEDOUT && branch_on==before && (control&BIT(3)));
 }
 ack=0;assert(eva_cc_mem_enable(&hw)==-ETIMEDOUT);
 write_err=-EIO;int before=polls;
 assert(eva_cc_mem_enable(&hw)==-EIO && polls==before);write_err=0;
 ack=GENMASK(11,10);branch_err=-EIO;
 assert(eva_cc_mem_enable(&hw)==-EIO && (control&BIT(3)));branch_err=0;
 before=branch_off;eva_cc_mem_disable(&hw);assert(branch_off==before);
 ack=0;eva_cc_mem_disable(&hw);assert(branch_off==before+1);
 struct clk clk={};struct eva_cc_runtime access={.iface=&clk};struct device dev={&access};
 assert(eva_cc_runtime_resume(&dev)==0 && clk_count==1 && voltage==16 && access.iface_enabled);
 assert(eva_cc_runtime_suspend(&dev)==0 && !clk_count && !voltage && !access.iface_enabled);
 voltage_err=-EIO;assert(eva_cc_runtime_resume(&dev)==-EIO && !clk_count);voltage_err=0;
 clk_err=-EIO;assert(eva_cc_runtime_resume(&dev)==-EIO && !voltage && !clk_count);clk_err=0;
 assert(eva_cc_runtime_resume(&dev)==0);voltage_err=-EIO;
 assert(eva_cc_runtime_suspend(&dev)==-EIO && clk_count==1 && access.iface_enabled);voltage_err=0;
 eva_cc_runtime_cleanup(&dev);assert(disabled==1 && !clk_count && !voltage && !access.iface_enabled);
 puts("PASS EVACC inverted memory control, full/partial ack, bounded timeout, I/O and branch failure unwind");
 puts("PASS EVACC runtime rail/clock ordering, suspend refusal recovery and cleanup");
}
'''
functions=''.join(fn(n) for n in ['eva_cc_mem_set','eva_cc_mem_enable','eva_cc_mem_disable','eva_cc_runtime_resume','eva_cc_runtime_suspend','eva_cc_runtime_cleanup'])
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'test.c';e=p.with_suffix('');p.write_text(stubs+functions+tests)
 subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(p),'-o',str(e)],check=True)
 subprocess.run([str(e)],check=True)
h=(K/'include/dt-bindings/clock/qcom,evacc-canoe.h').read_text()
names=re.findall(r'^#define (EVA_CC_\w+)\s+(\d+)',h,re.M)
clock_names=[n for n,v in names if not n.endswith(('GDSC','BCR','ARES'))]
array=src[src.index('static struct clk_regmap *eva_cc_canoe_clocks[]'):src.index('static struct gdsc *eva_cc_canoe_gdscs[]')]
assert len(clock_names)==16
assert all('['+n+']' in array for n in clock_names)
assert 'CLK_IS_CRITICAL' not in src  # support clocks must not pin runtime PM
assert '.hw_clk_ctrl = true' in src and '&clk_rcg2_shared_ops' in src
assert 'clk_alpha_pll_reset_lucid_evo_ops' in src
print('PASS all 16 clock IDs exported; support-clock policy does not pin runtime PM')
