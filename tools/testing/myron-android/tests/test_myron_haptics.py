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
#define WRITE_ONCE(field,value) ((field)=(value))
struct haptics_chip {
 struct {u32 programmed_mv; uint64_t start_us; int play_rc;} ff_stats;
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
#define dev_info_once(...) ((void)0)
#define get_direct_play_max_amplitude(c) 255U
#define msecs_to_jiffies(ms) (ms)
#define schedule_delayed_work(work,delay) (timer_ms=(delay))
static int haptics_load_constant_effect(struct haptics_chip *c, u8 amplitude, s16 level, u32 ms)
{
 assert(level==0x7fff && ms==25);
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
#define ktime_to_us(x) (x)
#undef dev_info_once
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
 assert(chip->ff_stats.play_rc==-EIO);
 play_rc=0;
 assert(!haptics_playback(&dev,0,1) && started==1 && errors==1);
 assert(!chip->ff_stats.play_rc && chip->ff_stats.start_us==42);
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
 assert(__haptics_set_vmax_mv(&c,0x506)==0 && programmed==25 && c.ff_stats.programmed_mv==1250);
 assert(__haptics_set_vmax_mv(&c,UINT32_MAX)==0 && programmed==200);
 c.is_hv_haptics=false; c.max_vmax_mv=MAX_MV_VMAX_MV;
 assert(__haptics_set_vmax_mv(&c,UINT32_MAX)==0 && programmed==187 && c.ff_stats.programmed_mv==5984);
 err1=-EIO; assert(__haptics_set_vmax_mv(&c,100)==-EIO && checks==3 && c.ff_stats.programmed_mv==5984);
 err1=0; err2=-ENODEV;
 assert(__haptics_set_vmax_mv(&c,100)==-ENODEV && checks==4 && writes==5 && c.ff_stats.programmed_mv==96);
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

# Compile both real register wrappers and the complete HAP530 transaction.
# A bus error can be reported even when a masked write reached the PMIC.
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#define BIT(x) (1U << (x))
#define dev_err(...) ((void)0)
#define dev_err_once(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define mutex_lock(p) assert(++*(p) == 1)
#define mutex_unlock(p) assert(--*(p) == 0)
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
enum { HAP525_HV=4, HAP530_HV=5 };
#define WRITE_ONCE(field,value) ((field)=(value))
struct haptics_chip {
 struct {u32 programmed_mv; uint64_t start_us; int play_rc;} ff_stats;
    u16 cfg_addr_base, ptn_addr_base;
    u32 clamped_vmax_mv, max_vmax_mv;
    int hw_type, vmax_lock;
    bool is_hv_haptics, clamp_at_5v;
    u8 regmap[512];
};
'''
for k in ('MAX_VMAX_MV','MAX_HV_VMAX_MV','CLAMPED_VMAX_MV','VMAX_HV_STEP_MV',
          'VMAX_MV_STEP_MV','HAP_CFG_VMAX_REG','HAP_CFG_ZX_SYNC_CFG',
          'HAP_PTN_CL_VDRIVE_CTL_REG','EN_CL_VDRIVE_BIT','EN_PDN_ZX_TO_FAULT_BIT'):
    code += macro(k)
code += r'''
enum { ZX=HAP_CFG_ZX_SYNC_CFG, CL=256+HAP_PTN_CL_VDRIVE_CTL_REG };
enum { HDR=1, READ_ZX, SET_ZX, READ_CL, STOP_CL, CLEAR_FAULT, VMAX, HPWR,
       RESTORE_ZX, RESTORE_CL };
static int fail, secondary, writes, last;
static int step(int op)
{
    assert(op > last);
    last = op;
    return op == fail ? -EIO : op == secondary ? -ENODEV : 0;
}
static int regmap_bulk_read(u8 *m, u16 addr, u8 *value, u32 n)
{
    assert(n == 1 && (addr == ZX || addr == CL));
    *value = m[addr];
    return step(addr == ZX ? READ_ZX : READ_CL);
}
static int regmap_update_bits(u8 *m, u16 addr, u8 mask, u8 value)
{
    int op;
    if (addr == ZX) {
        assert(mask == EN_PDN_ZX_TO_FAULT_BIT);
        op = last < SET_ZX ? SET_ZX : RESTORE_ZX;
    } else {
        assert(addr == CL && mask == EN_CL_VDRIVE_BIT);
        op = last < STOP_CL ? STOP_CL : RESTORE_CL;
    }
    m[addr] = (m[addr] & ~mask) | (value & mask);
    return step(op);
}
static int regmap_bulk_write(u8 *m, u16 addr, u8 *value, u32 n)
{
    assert(addr == HAP_CFG_VMAX_REG && n == 1);
    m[addr] = *value;
    writes++;
    return step(VMAX);
}
static int haptics_get_lra_nominal_impedance(struct haptics_chip *chip,u32 *ohm)
{
    assert(chip->vmax_lock);
    *ohm = 16;
    return 0;
}
static int haptics_set_vmax_headroom_mv(struct haptics_chip *chip,u32 mv)
{
    assert(chip->vmax_lock && (mv == 500 || mv == 1000));
    return step(HDR);
}
static int haptics_clear_fault(struct haptics_chip *chip)
{
    assert(!(chip->regmap[CL] & EN_CL_VDRIVE_BIT));
    assert(chip->regmap[ZX] & EN_PDN_ZX_TO_FAULT_BIT);
    /* Unrelated state can change during the transaction. */
    chip->regmap[CL] ^= 1;
    chip->regmap[ZX] ^= 1;
    return step(CLEAR_FAULT);
}
static int haptics_check_hpwr_status(struct haptics_chip *chip)
{
    assert(chip->vmax_lock);
    return step(HPWR);
}
'''
for fn in ('haptics_read','haptics_write','haptics_update_bits_checked','haptics_masked_write',
           '__haptics_set_vmax_mv','haptics_set_vmax_mv'):
    code += section('static int '+fn+'(', '\n}')
code += r'''
int main(void)
{
    struct haptics_chip c = {
        .hw_type=HAP530_HV, .ptn_addr_base=256, .is_hv_haptics=true,
        .max_vmax_mv=MAX_HV_VMAX_MV, .clamped_vmax_mv=MAX_HV_VMAX_MV,
    };
    for (int i=0; i<4; i++) {
        u8 zx = 0x20 | ((i&1) ? EN_PDN_ZX_TO_FAULT_BIT : 0);
        u8 cl = 0x20 | ((i&2) ? EN_CL_VDRIVE_BIT : 0);
        for (fail=0; fail<=RESTORE_CL; fail++) {
            int changed = !fail || fail >= CLEAR_FAULT;
            c.regmap[ZX] = zx;
            c.regmap[CL] = cl;
            writes = last = 0;
            assert(haptics_set_vmax_mv(&c,1286) == (fail ? -EIO : 0));
            assert(!c.vmax_lock && c.regmap[ZX] == (zx ^ changed));
            assert(c.regmap[CL] == (cl ^ changed));
            if (!fail || fail >= STOP_CL)
                assert(last == RESTORE_CL);
            assert(writes == (!fail || fail >= VMAX));
            if (writes)
                assert(c.regmap[HAP_CFG_VMAX_REG] == 25);
        }
    }
    /* A failed ancillary update still permits the legacy shutdown path. */
    fail = SET_ZX;
    last = 0;
    assert(!haptics_masked_write(&c,0,ZX,EN_PDN_ZX_TO_FAULT_BIT,0));
    assert(last == SET_ZX);
    fail = HPWR;
    secondary = RESTORE_ZX;
    writes = last = 0;
    assert(haptics_set_vmax_mv(&c,1286) == -EIO);
    assert(!c.vmax_lock && last == RESTORE_CL && writes == 1);
    fail = secondary = last = writes = 0;
    c.clamp_at_5v = true;
    assert(!haptics_set_vmax_mv(&c,9000));
    assert(c.regmap[HAP_CFG_VMAX_REG] == 100 && writes == 1 && c.ff_stats.programmed_mv == 5000);
    c.hw_type = HAP525_HV;
    c.clamped_vmax_mv = 1200;
    last = writes = 0;
    assert(!haptics_set_vmax_mv(&c,9000));
    assert(c.regmap[HAP_CFG_VMAX_REG] == 24 && writes == 1 && c.ff_stats.programmed_mv == 1200);
    assert(last == HPWR && !c.vmax_lock);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    elf=str(Path(tmp)/'test')
    subprocess.run([os.getenv('HOSTCC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined','-fno-sanitize-recover=all','-x','c','-','-o',elf],
                   input=code,text=True,check=True)
    subprocess.run([elf],check=True)
print('PASS HAP530 transient failures, first errno, CL + ZX state and VMAX limits')

# Compile the actual per-device, logarithmic summary policy. The FIFO buffer
# itself may have been freed before erase and is deliberately not available.
code = r'''
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef int16_t s16;
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define atomic_read(p) (*(p))
typedef uint64_t u64;
#define USEC_PER_SEC 1000000U
#define U32_MAX UINT32_MAX
static u64 clock_us;
#define ktime_get_boottime() clock_us
#define ktime_to_us(x) (x)
static int lines;
static char logline[512];
#define dev_info(dev,...) do { lines++; snprintf(logline,sizeof(logline),__VA_ARGS__); } while(0)
'''
for enum in ('pattern_src','myron_ff_mode'):
    code+=section('enum '+enum+' {','\n};')
code+=section('struct myron_ff_stats {','\n};')
code+=r'''
struct fifo {u32 num_s;};
struct effect {struct fifo *fifo;};
struct haptics_play_info {
    enum pattern_src pattern_src;
    struct effect *effect;
    struct {u32 samples_written; int cancelled;} fifo_status;
};
struct haptics_chip {struct myron_ff_stats ff_stats; struct haptics_play_info play;};
'''
for fn in ('myron_ff_loaded','myron_ff_stopping','myron_ff_burst','myron_ff_summary'):
    kind='u32' if fn=='myron_ff_burst' else 'void'
    code+=section('static '+kind+' '+fn+'(', '\n}')
code+=r'''
int main(void)
{
    struct fifo fifo={.num_s=120};
    struct effect effect={.fifo=&fifo};
    struct haptics_chip c={.play={.pattern_src=FIFO,.effect=&effect,.fifo_status={90,1}}};
    c.ff_stats.programmed_mv=1250;
    myron_ff_summary(&c,0);
    assert(!lines);
    for (int i=0;i<1000;i++) {
        myron_ff_loaded(&c,MYRON_FF_CUSTOM,0,32767,39999,1286);
        assert(c.ff_stats.play_rc==-ENODATA);
        c.ff_stats.play_rc=-EIO;
        myron_ff_summary(&c,-EBUSY);
        myron_ff_summary(&c,0);
    }
    assert(lines==10);
    assert(!strcmp(logline,"Myron FF summary mode=2 src=0 id=0 count=512 request=32767 us=39999 "
                    "target_mv=1286 programmed_mv=1250 samples=120 written=90 cancelled=1 "
                    "play_rc=-5 erase_rc=-16 run_us=0 end=0 gain=0 gain_rc=0 burst=0 fast_recheck=0\n"));
    myron_ff_loaded(&c,MYRON_FF_CUSTOM,0,32767,40000,1286);
    myron_ff_summary(&c,0);
    assert(lines==11 && strstr(logline,"count=1 "));
    c.play.pattern_src=PATTERN_MEM;
    c.play.effect=NULL;
    for (int id=1;id<=7;id+=3) {
        myron_ff_loaded(&c,MYRON_FF_PRIMITIVE,id,32767,10000,3600);
        myron_ff_summary(&c,0);
        assert(strstr(logline,"count=1 ") && strstr(logline,"samples=0 written=0 cancelled=0 "));
    }
    assert(lines==14);
    myron_ff_loaded(&c,MYRON_FF_PRESET,1,32767,10000,3600);
    myron_ff_summary(&c,0);
    c.play.pattern_src=DIRECT_PLAY;
    myron_ff_loaded(&c,MYRON_FF_DIRECT,0,12000,25000,1286);
    myron_ff_summary(&c,0);
    assert(lines==16 && strstr(logline,"mode=1 src=1 id=0 count=1 request=12000 us=25000 "));
    c.play.pattern_src=FIFO;
    c.play.effect=&effect;
    c.ff_stats.count[2]=10;
    lines=0;
    for (unsigned int i=0; i<4; i++) {
        clock_us=3000000 + 60000*i;
        myron_ff_loaded(&c,MYRON_FF_CUSTOM,0,32767,16666,1286);
        c.ff_stats.start_us=clock_us;
        c.ff_stats.play_rc=0;
        c.ff_stats.gain=16000;
        c.ff_stats.gain_rc=-EIO;
        clock_us+=16711;
        myron_ff_stopping(&c,1);
        clock_us+=5000;
        myron_ff_stopping(&c,2);
        myron_ff_summary(&c,0);
        assert(c.ff_stats.end==1 && c.ff_stats.run_us==16711);
    }
    assert(lines==3 && strstr(logline,"count=13 "));
    assert(strstr(logline,"run_us=16711 end=1 gain=16000 gain_rc=-5 burst=3"));
    clock_us=6000000;
    myron_ff_loaded(&c,MYRON_FF_CUSTOM,0,32767,16666,1286);
    assert(c.ff_stats.gain==0 && !c.ff_stats.gain_rc);
    c.ff_stats.start_us=clock_us;
    c.ff_stats.play_rc=0;
    clock_us+=8000;
    myron_ff_stopping(&c,2);
    myron_ff_summary(&c,0);
    assert(lines==4 && strstr(logline,"count=15 "));
    assert(strstr(logline,"run_us=8000 end=2 gain=0 gain_rc=0 burst=1"));
    c.ff_stats.start_us=clock_us=6200001;
    assert(!myron_ff_burst(&c.ff_stats));
    c.ff_stats.start_us=clock_us=9000000;
    assert(!myron_ff_burst(&c.ff_stats));
    c.ff_stats.start_us=clock_us=33000000;
    assert(myron_ff_burst(&c.ff_stats)==1);
    c.ff_stats.start_us=clock_us=33200000;
    assert(myron_ff_burst(&c.ff_stats)==2);
    c.ff_stats.start_us=clock_us=33200001;
    assert(!myron_ff_burst(&c.ff_stats));
    c.ff_stats.start_us=clock_us=35200000;
    assert(!myron_ff_burst(&c.ff_stats));
    c.ff_stats.start_us=clock_us=38000000;
    assert(myron_ff_burst(&c.ff_stats)==1);
    myron_ff_loaded(&c,MYRON_FF_DIRECT,0,100,20000,1286);
    myron_ff_stopping(&c,3);
    assert(c.ff_stats.end==3 && !c.ff_stats.run_us);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    elf=str(Path(tmp)/'test')
    subprocess.run([os.getenv('HOSTCC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined','-fno-sanitize-recover=all','-x','c','-','-o',elf],
                   input=code,text=True,check=True)
    subprocess.run([elf],check=True)
print('PASS bounded FF summaries, quiet pairs, run and stop reasons, gain reset and FIFO cancellation')

# Exercise IRQ -> erase with the real wait, play, stop and selection code.
code=r'''
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint8_t u8;
typedef int atomic_t;
#define atomic_read(p) (*(p))
#define atomic_set(p,v) (*(p)=(v))
static int atomic_cmpxchg(int *p,int old,int replacement) {
    int seen=*p; if (old==seen) *p=replacement; return seen;
}
#define dev_dbg(...) ((void)0)
#define dev_err(...) ((void)0)
#define dev_warn(...) ((void)0)
#define FIELD_PREP(mask,v) ((v)&(mask))
#define schedule_delayed_work(...) assert(0)
#define trace_qcom_haptics_play(...) ((void)0)
#define kvfree(p) ((void)0)
static int myron,hiz_error;
#define IS_ENABLED(x) myron
#define get_brake_play_length_us(b,t) 0U
#define haptics_masked_write(c,b,r,m,v) ((void)(v),0)
#define haptics_open_loop_drive_config(c,en) 0
#define haptics_clear_fault(c) 0
#define haptics_ignore_swr_play(c,en) ((void)0)
#define haptics_fifo_empty_irq_config(c,en) ((c)->fifo_empty_irq_en=(en))
#define CAL_RC_CLK_AUTO_VAL 1
#define CAL_RC_CLK_SHIFT 2
#define HPWR_INTF_STATUS_MASK 3
#define DISCHARGE_VNDRV_LDO (1<<9)
enum {HAP525_HV=4,HAP530_HV=5,TOGGLE_MODULE_EN=8,SW_CTRL_HBST=16,IGNORE_SWR_IN_SPMI_PLAY=32};
enum {FIFO=0,PATTERN_MEM=3,F_24KHZ=10,T_LRA=0};
enum {PLAY_EN_BIT=128,BRAKE_EN_BIT=64,PATX_MEM_SEL_MASK=0x0f};
'''
for k in ('HAP_CFG_HPWR_INTF_REG','HPWR_DISABLED','HPWR_READY','HAP_CFG_SPMI_PLAY_REG'):
    code+=macro(k)
for k in ('enum hap_fifo_sync','struct fifo_play_status'):
    code+=section(k+' {','\n};')
code+=r'''
struct brake_cfg {bool disabled;};
struct fifo_cfg {u32 period_per_s,num_s;void *samples;};
struct haptics_effect {struct fifo_cfg *fifo; u32 pat_sel;};
struct haptics_play_info {
    struct haptics_effect *effect;
    struct brake_cfg *brake;
    struct fifo_play_status fifo_status;
    int pattern_src;
    bool in_calibration;
};
struct haptics_chip {
    struct haptics_play_info play;
    struct haptics_effect *custom_effect;
    struct {u32 t_lra_us,cl_t_lra_us;} config;
    struct {u32 fast_recheck;} ff_stats;
    u32 cfg_addr_base,wa_flags;
    int hw_type;
    bool fifo_empty_irq_en;
};
static unsigned int sleeps,discharges,reads,stops,toggles,fail_write;
static int seq[16],swr,replay_on_read,rate_error;
static void usleep_range(u32 low,u32 high) {
    assert(high==low+1);
    if (low==500) discharges++;
    else { assert(low==2941); sleeps++; }
}
static int haptics_read(struct haptics_chip *c,u32 base,u32 reg,u8 *out,int n) {
    assert(!base && reg==HAP_CFG_HPWR_INTF_REG && n==1 && reads<15);
    int v=seq[reads++];
    if (replay_on_read && reads==(unsigned int)replay_on_read)
        atomic_set(&c->play.fifo_status.stop_sync,HAP_SYNC_PLAYED);
    if (v<0) return v;
    *out=v;
    return 0;
}
static int haptics_write(struct haptics_chip *c,u32 base,u32 reg,u8 *out,int n) {
    assert(c && !base && reg==HAP_CFG_SPMI_PLAY_REG && n==1);
    if (!(*out & PLAY_EN_BIT)) {
        stops++;
        if (fail_write==stops) return -EIO;
    }
    return 0;
}
#define is_swr_play_enabled(c) swr
#define haptics_toggle_module_enable(c) (toggles++,0)
#define haptics_set_fifo_playrate(c,r) rate_error
'''
for fn in ('bool haptics_short_fifo','int haptics_wait_brake_complete',
           'int haptics_enable_play','int haptics_stop_fifo_play'):
    code+=section('static '+fn+'(', '\n}')
code+=r'''
static int irq(struct haptics_chip *chip)
{
    struct fifo_play_status *status=&chip->play.fifo_status;
    int rc;
'''
code+=section('if (haptics_short_fifo(chip) && atomic_read(', '\n\t\t}')
code+=r'''
unlock:
    return rc;
}
static int erase(struct haptics_chip *chip)
{
    struct haptics_play_info *play=&chip->play;
    int rc=hiz_error;
'''
code+=section('if (!rc && haptics_short_fifo(chip) && !chip->fifo_empty_irq_en)', 'HAP_SYNC_IDLE, HAP_SYNC_RECHECK);')
code+=section('rc = haptics_enable_play(chip, false);\n\t\tatomic_set(&play->fifo_status.stop_sync,', 'HAP_SYNC_NONE);')
code+=r'''
    return rc;
}
int main(void)
{
    for (int shape=0; shape<2; shape++) for (int k=0; k<=24; k++) {
        u32 n=shape ? 352 : 400;
        struct fifo_cfg fifo={.period_per_s=F_24KHZ,.num_s=n};
        struct haptics_effect custom={.fifo=&fifo};
        struct brake_cfg brake={0};
        struct haptics_chip c={
            .custom_effect=&custom,.play={.effect=&custom,.pattern_src=FIFO,
               .fifo_status={.samples_written=n,.is_busy=1,.written_done=1}},
            .config={.t_lra_us=5882},.hw_type=HAP530_HV,.fifo_empty_irq_en=true,
            .wa_flags=DISCHARGE_VNDRV_LDO|IGNORE_SWR_IN_SPMI_PLAY
        };
        sleeps=discharges=reads=stops=toggles=fail_write=0;
        replay_on_read=rate_error=swr=0;
        for (int i=0;i<16;i++) seq[i]=HPWR_DISABLED;
        myron=1; hiz_error=0;
        switch (k) {
            case 1: fifo.num_s++; c.play.fifo_status.samples_written++; break;
            case 2: fifo.period_per_s++; break;
            case 3: c.play.in_calibration=true; break;
            case 4: c.play.brake=&brake; break;
            case 5: c.play.fifo_status.cancelled=1; break;
            case 6: c.play.fifo_status.samples_written--; break;
            case 7: c.hw_type=HAP525_HV; break;
            case 8: c.play.fifo_status.written_done=0; break;
            case 9: seq[0]=-EIO; break;
            case 10: seq[0]=seq[1]=seq[2]=HPWR_READY; break;
            case 11: seq[0]=seq[1]=seq[2]=HPWR_READY; swr=1; break;
            case 12: seq[1]=-EIO; break;
            case 13: seq[1]=HPWR_READY; break;
            case 14: seq[1]=seq[2]=seq[3]=seq[4]=HPWR_READY; break;
            case 15: replay_on_read=1; break;
            case 16: replay_on_read=2; break;
            case 17: fail_write=1; break;
            case 18: rate_error=-EIO; break;
            case 19: fail_write=2; break;
            case 22: myron=0; break;
            case 23: hiz_error=-EIO; break;
        }
        if (k!=20) assert(!haptics_enable_play(&c,true));
        assert(irq(&c)==((k==17 || k==18)? -EIO:0));
        if (k==17 || k==18) {
            assert(c.play.fifo_status.stop_sync==HAP_SYNC_NONE);
            continue;
        }
        assert(sleeps>=1 && stops==1 && !c.play.fifo_status.is_busy);
        if (k==21) assert(!haptics_enable_play(&c,true));
        if (k==24) c.fifo_empty_irq_en=true;
        assert(erase(&c)==(k==19 ? -EIO:0));
        assert(stops==2 && c.play.fifo_status.stop_sync==HAP_SYNC_NONE);
        assert(c.ff_stats.fast_recheck==(k==0));
        if (k==0) assert(sleeps==1 && discharges==2 && reads==2);
        else if (k==9) assert(sleeps==2 && discharges==1 && reads==2);
        else if (k==10 || k==11) assert(sleeps==4 && discharges==1 && reads==4 && toggles==!swr);
        else if (k==12 || k==13 || k==16) assert(sleeps==2 && discharges==2 && reads==3);
        else if (k==14) assert(sleeps==4 && discharges==1 && reads==5 && toggles==1);
        else if (k==19) assert(sleeps==1 && discharges==1 && reads==1);
        else assert(sleeps==2 && discharges==2 && reads==2);
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    elf=str(Path(tmp)/'test')
    subprocess.run([os.getenv('HOSTCC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined','-fno-sanitize-recover=all','-x','c','-','-o',elf],
                   input=code,text=True,check=True)
    subprocess.run([elf],check=True)
print('PASS HAP530 IRQ/erase recheck, full discharge, replays, timeouts, fallback and I/O errors')
