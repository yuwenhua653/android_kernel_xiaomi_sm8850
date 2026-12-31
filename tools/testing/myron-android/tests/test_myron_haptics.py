#!/usr/bin/env python3
"""Build the driver's actual duration, rate conversion and VMAX helpers with fake I/O."""
from pathlib import Path
import os, re, subprocess, sys, tempfile
root=Path(sys.argv[1] if len(sys.argv)==2 else '.')
driver=(root/'drivers/input/misc/qcom-hv-haptics.c').read_text()
def section(prefix,end):
    start=driver.index(prefix)
    return driver[start:driver.index(end,start)+len(end)]+'\n'
def macro(k):
    return re.search(r'^#define '+k+r'\s+\S+',driver,re.M)[0]+'\n'
for mark in ('"qcom,hv-haptics"', '"fifo-empty"', '"hap_cfg_sdam"', 'input_ff_create(',
             'input_register_device(', 'MODULE_DEVICE_TABLE(of, haptics_match_table)',
             'haptics_check_hpwr_status(', 'haptics_detect_lra_impedance(',
             'qcom_register_ssr_notifier("lpass"', 'register_hboost_event_notifier('):
    assert mark in driver,mark
for flag in ('FF_CONSTANT','FF_GAIN','FF_PERIODIC','FF_CUSTOM'):
    assert 'input_set_capability(input_dev, EV_FF, '+flag+');' in driver
assert driver.index('input_register_device(input_dev)') < driver.index('Myron FF ready')
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define dev_dbg(...) ((void)0)
#define dev_err(...) ((void)0)
#define USEC_PER_SEC 1000000U
typedef uint32_t u32;
typedef uint8_t u8;
struct haptics_chip {
 struct {u32 t_lra_us;} config;
 u32 max_vmax_mv, cfg_addr_base;
 bool is_hv_haptics;
};
'''
code+=section('enum hap_status_sel {','\n};')
code+=section('static const char *haptics_status_name(', '\n}')
code+=section('enum s_period {','\n};')+section('struct fifo_cfg {','\n};')
code+=section('#define is_between(', '\n\n')
for k in ('F_LRA_VARIATION_HZ','VMAX_HV_STEP_MV','VMAX_MV_STEP_MV','MAX_HV_VMAX_MV','MAX_MV_VMAX_MV','HAP_CFG_VMAX_REG'):
    code+=macro(k)
code+=r'''
static int writes,checks,err1,err2;
static u8 programmed;
static int haptics_write(struct haptics_chip *c,u32 base,u32 off,u8 *v,u32 n)
{
 assert(c && base==c->cfg_addr_base && off==HAP_CFG_VMAX_REG && n==1);
 writes++; programmed=*v;
 return err1;
}
static int haptics_check_hpwr_status(struct haptics_chip *c)
{
 assert(c); checks++; return err2;
}
'''
for func in ('get_fifo_play_length_us','haptics_convert_sample_period','__haptics_set_vmax_mv'):
    code+=section('static int '+func+'(', '\n}')
code+=r'''
int main(void)
{
 struct haptics_chip c={.config={.t_lra_us=0x16fa},.cfg_addr_base=0xf000,.max_vmax_mv=MAX_HV_VMAX_MV,.is_hv_haptics=true};
 u8 samples[]={1,1,0,0};
 for (int i=0;i<=BRAKE_CAL_SCALAR;i++)assert(strcmp(haptics_status_name(i),"UNKNOWN"));
 assert(!strcmp(haptics_status_name(0x8003),"CLAMPED_DUTY_CYCLE_STS"));
 assert(!strcmp(haptics_status_name(0x8005),"FIFO_REAL_TIME_STS"));
 assert(!strcmp(haptics_status_name(0x8006),"AUTO_BRAKE_CAL_STS"));
 assert(!strcmp(haptics_status_name(8),"UNKNOWN"));
 assert(!strcmp(haptics_status_name(0x8004),"UNKNOWN"));
 assert(!strcmp(haptics_status_name((enum hap_status_sel)-1),"UNKNOWN"));
 struct fifo_cfg fifo={.num_s=4,.samples=samples,.period_per_s=T_LRA};
 assert(get_fifo_play_length_us(NULL,1)==-EINVAL);
 assert(get_fifo_play_length_us(&fifo,5882)==11764);
 fifo.period_per_s=T_LRA_DIV_2; assert(get_fifo_play_length_us(&fifo,5882)==5882);
 fifo.period_per_s=T_RESERVED; assert(get_fifo_play_length_us(&fifo,5882)==-EINVAL);
 fifo.period_per_s=F_8KHZ; assert(get_fifo_play_length_us(&fifo,5882)==500);
 assert(haptics_convert_sample_period(&c,170)==T_LRA);
 assert(haptics_convert_sample_period(&c,340)==T_LRA_DIV_2);
 assert(haptics_convert_sample_period(&c,44100)==F_44P1KHZ);
 assert(haptics_convert_sample_period(&c,48000)==F_48KHZ);
 assert(haptics_convert_sample_period(&c,7777)==-EINVAL);
 c.config.t_lra_us=0;assert(haptics_convert_sample_period(&c,170)==-EINVAL);
 assert(__haptics_set_vmax_mv(&c,0x506)==0 && programmed==25);
 assert(__haptics_set_vmax_mv(&c,UINT32_MAX)==0 && programmed==200);
 c.is_hv_haptics=false; c.max_vmax_mv=MAX_MV_VMAX_MV;
 assert(__haptics_set_vmax_mv(&c,UINT32_MAX)==0 && programmed==187);
 err1=-EIO; assert(__haptics_set_vmax_mv(&c,100)==-EIO && checks==3);
 err1=0; err2=-ENODEV;
 assert(__haptics_set_vmax_mv(&c,100)==-ENODEV && checks==4 && writes==5);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    elf=str(Path(tmp)/'test')
    subprocess.run([os.getenv('HOSTCC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined','-fno-sanitize-recover=all','-x','c','-','-o',elf],
                   input=code,text=True,check=True)
    subprocess.run([elf],check=True)
print('PASS PMIH010x status names, FF registration contract, FIFO duration, sample rates, voltage caps and I/O error propagation')
assert driver.count('IRQF_ONESHOT | IRQF_NO_AUTOEN, "fifo-empty"')==2
assert driver.count('disable_irq_nosync(chip->fifo_empty_irq)')==1
