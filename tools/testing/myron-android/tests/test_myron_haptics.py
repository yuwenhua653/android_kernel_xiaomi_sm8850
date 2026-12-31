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
 struct {u32 t_lra_us; bool measure_lra_impedance;} config;
 bool visense_enabled;
 int pattern_start_time;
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
# Exercise the driver's real IRQ error path and FF_CONSTANT branch with fake I/O.
code+=r'''
#define EPROBE_DEFER 517
#define platform_get_irq_byname(pdev,name) (pdev)
static int try_irq(int pdev)
{
 struct {int fifo_empty_irq;} state, *chip = &state;
 int rc;
'''
code+=section('chip->fifo_empty_irq = platform_get_irq_byname(', '\n\t}')
code+=r'''
 return 0;
free_pbs:
 return rc;
}

typedef int16_t s16;
enum {FF_CONSTANT=0x52};
static int load_rc, timer_ms;
#define get_direct_play_max_amplitude(c) 255U
#define msecs_to_jiffies(ms) (ms)
#define schedule_delayed_work(work,delay) (timer_ms=(delay))
static int haptics_load_constant_effect(struct haptics_chip *c, u8 amplitude)
{
 assert(c && amplitude==255 && !timer_ms);
 return load_rc;
}
static int try_constant(struct haptics_chip *chip)
{
 struct {struct {u32 length;} replay; struct {struct {s16 level;} constant;} u;} e={
     .replay.length=25,.u.constant.level=0x7fff}, *effect=&e;
 u32 length_ms,tmp;
 s16 level;
 u8 amplitude;
 int rc=0;
 switch (FF_CONSTANT) {
'''
code+=section('case FF_CONSTANT:', '\n\t\tbreak;')
code+=r'''
 }
 return 0;
restore:
 return rc;
}

static int play_rc, started, errors;
struct input_dev {struct haptics_chip *chip;};
#define input_get_drvdata(d) ((d)->chip)
#define ktime_get_boottime() 42
#define dev_info_once(...) (started++)
#define dev_err_once(...) (errors++)
static int haptics_enable_play(struct haptics_chip *chip, bool en)
{
 assert(chip && en);
 return play_rc;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
'''
code+=section('static int haptics_playback(', '\n}')
code+=r'''
#pragma GCC diagnostic pop
static void test_ff(struct haptics_chip *chip)
{
 struct input_dev dev={chip};
 assert(try_irq(-EPROBE_DEFER)==-EPROBE_DEFER);
 assert(try_irq(-ENXIO)==-ENXIO && try_irq(0)==-ENXIO && !try_irq(47));
 load_rc=-EBUSY;
 assert(try_constant(chip)==-EBUSY && timer_ms==0);
 load_rc=-EIO;
 assert(try_constant(chip)==-EIO && timer_ms==0);
 load_rc=0;
 assert(!try_constant(chip) && timer_ms==25);
 assert(!haptics_playback(&dev,0,0) && !started && !errors);
 play_rc=-EIO;
 assert(haptics_playback(&dev,0,1)==-EIO && !started && errors==1);
 play_rc=0;
 assert(!haptics_playback(&dev,0,1) && started==1 && errors==1);
}
'''
code+=r'''
int main(void)
{
 struct haptics_chip c={.config={.t_lra_us=0x16fa},.cfg_addr_base=0xf000,.max_vmax_mv=MAX_HV_VMAX_MV,.is_hv_haptics=true};
 u8 samples[]={1,1,0,0};
 test_ff(&c);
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
print('PASS PMIH010x status names, FF registration contract, FIFO duration, sample rates, voltage caps, IRQ deferral, direct upload and playback errors')
assert driver.count('IRQF_ONESHOT | IRQF_NO_AUTOEN, "fifo-empty"')==2
assert driver.count('disable_irq_nosync(chip->fifo_empty_irq)')==1
