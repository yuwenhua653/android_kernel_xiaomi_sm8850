#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run production PMIC threshold helpers with fault-injected register access.

This checks arithmetic/register selection and error propagation on a host;
it does not emulate PMIC silicon, IRQ delivery or the thermal framework.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile


def function(src, name):
    at = src.index('static int ' + name + '(')
    start = src.index('{', at)
    end, depth = start + 1, 1
    while depth:
        depth += (src[end] == '{') - (src[end] == '}')
        end += 1
    return src[at:end]


p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--kernel-root', type=Path, required=True)
a = p.parse_args()
src = (a.kernel_root / 'drivers/thermal/qcom/qcom-spmi-temp-alarm.c').read_text()
pre = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
#define BIT(n) (1U << (n))
#define GENMASK(h,l) (((1U << ((h)-(l)+1))-1) << (l))
#define FIELD_GET(m,v) (((v)&(m)) >> __builtin_ctz(m))
#define FIELD_PREP(m,v) (((v) << __builtin_ctz(m)) & (m))
#define WARN_ON(x) assert(!(x))
#define dev_err(...) ((void)0)
#define dev_warn(...) ((void)0)
#define THERMAL_TEMP_INVALID -274000
struct mutex { int held; };
static int mutex_is_locked(struct mutex *m) { return m->held; }
'''
# Keep the production constants, tables and private structs unchanged.
pre += src[src.index('#define QPNP_TM_REG_DIG_MINOR'):src.index('static int qpnp_tm_read(')]
pre += r'''
static u8 regs[256];
static int read_error, write_error, reads, writes;
static int qpnp_tm_read(struct qpnp_tm_chip *chip, u16 addr, u8 *val) {
 (void)chip; assert(addr < sizeof(regs)); reads++;
 if(read_error) return read_error;
 *val=regs[addr]; return 0;
}
static int qpnp_tm_write(struct qpnp_tm_chip *chip, u16 addr, u8 val) {
 (void)chip; assert(addr < sizeof(regs)); writes++;
 if(write_error) return write_error;
 regs[addr]=val; return 0;
}
'''
names = ['qpnp_tm_gen1_get_temp_stage', 'qpnp_tm_gen2_get_temp_stage',
         'qpnp_tm_lite_get_temp_stage', 'qpnp_tm_sync_thresholds',
         'qpnp_tm_update_critical_trip_temp',
         'qpnp_tm_gen2_rev2_sync_thresholds', 'qpnp_tm_lite_sync_thresholds',
         'qpnp_tm_gen2_rev2_set_temp_thresh', 'qpnp_tm_lite_set_temp_thresh']
post = r'''
int main(void) {
 struct spmi_temp_alarm_data data={.temp_map=&temp_map_gen1};
 struct qpnp_tm_chip chip={.data=&data,.lock={1}};
 int cases=0;
 const long (*maps[])[THRESH_COUNT][STAGE_COUNT]={&temp_map_gen1,&temp_map_gen2_v1};
 for(int m=0;m<2;m++) for(int t=0;t<4;t++) {
  data.temp_map=maps[m]; regs[QPNP_TM_REG_SHUTDOWN_CTRL1]=0xf0|t;
  assert(!qpnp_tm_sync_thresholds(&chip));
  assert(!memcmp(chip.temp_thresh_map,(*maps[m])[t],sizeof(chip.temp_thresh_map)));
  cases++;
 }
 /* The legacy stage-2 hardware-shutdown erratum must remain protected. */
 for(int m=0;m<2;m++) for(int protect=0;protect<2;protect++) for(int adc=0;adc<2;adc++) {
  data.temp_map=maps[m]; chip.require_stage2_shutdown=protect;
  chip.adc=adc?(void *)&chip:NULL;
  const int temps[]={THERMAL_TEMP_INVALID,0,109999,110000,115000,125000,130000,135000,140000,160000};
  for(unsigned int i=0;i<sizeof(temps)/sizeof(temps[0]);i++) {
   const int temp=temps[i];
   const long low=(*maps[m])[0][1], high=(*maps[m])[3][1];
   assert(!qpnp_tm_update_critical_trip_temp(&chip,temp));
   unsigned int idx=regs[0x40]&3;
   bool override=(temp>=low && (temp<=high || adc)) && !protect;
   assert(!!(regs[0x40]&64)==override);
   assert(regs[0x40]==(8|idx|(override?64:0)));
   assert(!memcmp(chip.temp_thresh_map,(*maps[m])[idx],sizeof(chip.temp_thresh_map)));
   if(temp<low)assert(idx==0);
   if(temp>high)assert(idx==3);
   cases++;
  }
 }
 chip.adc=NULL;chip.require_stage2_shutdown=false;
 /* All status encodings, including unrelated bits. */
 for(int r=0;r<256;r++) {
  const int state[]={0,1,1,2,2,3,3,3};
  regs[QPNP_TM_REG_STATUS]=r; regs[QPNP_TM_REG_IRQ_STATUS]=r;
  assert(qpnp_tm_gen1_get_temp_stage(&chip)==(r&3));
  assert(qpnp_tm_gen2_get_temp_stage(&chip)==state[(r>>4)&7]);
  assert(qpnp_tm_lite_get_temp_stage(&chip)==(r&1)); cases+=3;
 }
 for(int w=0;w<4;w++) for(int s=0;s<4;s++) {
  regs[0x50]=0xf3|(w<<2); regs[0x51]=0xb3|(s<<2);
  chip.temp_thresh_map[1]=42;
  assert(!qpnp_tm_lite_sync_thresholds(&chip));
  assert(chip.temp_thresh_map[0]==temp_lite_warning_map[w]);
  assert(chip.temp_thresh_map[2]==temp_lite_shutdown_map[s]);
  assert(chip.temp_thresh_map[1]==42); cases++;
 }
 /* Exhaust the integer-millidegree ranges: round down, never raise a trip. */
 for(int trip=0;trip<3;trip+=2) {
  const long *map=trip?temp_lite_shutdown_map:temp_lite_warning_map;
  const int addr=trip?0x51:0x50;
  for(int temp=map[0];temp<=map[3];temp++) {
   chip.temp_thresh_map[trip]=-1; regs[addr]=0xa3;
   assert(!qpnp_tm_lite_set_temp_thresh(&chip,trip,temp));
   int idx=(regs[addr]>>2)&3;
   assert((regs[addr]&0xf3)==0xa3);
   assert(map[idx]<=temp && (idx==3 || temp<map[idx+1]));
   assert(chip.temp_thresh_map[trip]==map[idx]); cases++;
  }
  reads=writes=0;
  assert(qpnp_tm_lite_set_temp_thresh(&chip,trip,map[0]-1)==-EINVAL);
  assert(qpnp_tm_lite_set_temp_thresh(&chip,trip,map[3]+1)==-EINVAL);
  assert(!reads && !writes);
 }
 reads=writes=0;
 assert(!qpnp_tm_lite_set_temp_thresh(&chip,1,135000));
 assert(qpnp_tm_lite_set_temp_thresh(&chip,3,145000)==-EINVAL);
 assert(!reads && !writes);
 /* Existing board DT trips: 125C warning, 135C software, 145C shutdown. */
 memset(chip.temp_thresh_map,0,sizeof(chip.temp_thresh_map));
 assert(!qpnp_tm_lite_set_temp_thresh(&chip,0,125000));
 assert(!qpnp_tm_lite_set_temp_thresh(&chip,1,135000));
 assert(!qpnp_tm_lite_set_temp_thresh(&chip,2,145000));
 assert((regs[0x50]&12)==4 && (regs[0x51]&12)==4);
 reads=writes=0;
 assert(!qpnp_tm_lite_set_temp_thresh(&chip,0,125000));
 assert(!reads && !writes);
 /* No cached threshold update after a failed register operation. */
 for(int err=-EIO;err>=-EIO-1;err--) {
  chip.temp_thresh_map[0]=125000; read_error=err; writes=0;
  assert(qpnp_tm_lite_set_temp_thresh(&chip,0,135000)==err);
  assert(chip.temp_thresh_map[0]==125000 && !writes);
  assert(qpnp_tm_lite_sync_thresholds(&chip)==err);
  assert(qpnp_tm_sync_thresholds(&chip)==err);
  assert(qpnp_tm_lite_get_temp_stage(&chip)==err);
  read_error=0; write_error=err;
  assert(qpnp_tm_lite_set_temp_thresh(&chip,0,135000)==err);
  assert(chip.temp_thresh_map[0]==125000);
  assert(qpnp_tm_gen2_rev2_set_temp_thresh(&chip,0,100000)==err);
  assert(chip.temp_thresh_map[0]==125000); write_error=0;
 }
 for(int trip=0;trip<3;trip++) {
  for(int temp=80000;temp<=temp_dac_max[trip];temp++) {
   assert(!qpnp_tm_gen2_rev2_set_temp_thresh(&chip,trip,temp));
   long actual=80000+regs[0x47+trip]*5000/8;
   assert(chip.temp_thresh_map[trip]==actual && actual<=temp && temp-actual<=625);
   cases++;
  }
  writes=0;
  assert(qpnp_tm_gen2_rev2_set_temp_thresh(&chip,trip,79999)==-EINVAL);
  assert(qpnp_tm_gen2_rev2_set_temp_thresh(&chip,trip,temp_dac_max[trip]+1)==-EINVAL);
  assert(!writes);
 }
 regs[0x47]=0;regs[0x48]=64;regs[0x49]=128;
 assert(!qpnp_tm_gen2_rev2_sync_thresholds(&chip));
 assert(chip.temp_thresh_map[0]==80000 && chip.temp_thresh_map[1]==120000 && chip.temp_thresh_map[2]==160000);
 read_error=-EIO;assert(qpnp_tm_gen2_rev2_sync_thresholds(&chip)==-EIO);
 printf("PASS: %d threshold/status cases plus invalid input and I/O failure checks\n",cases);
 puts("Host register simulation only; PMIC hardware and thermal framework not tested.");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c, exe = Path(tmp)/'thermal.c', Path(tmp)/'thermal'
    c.write_text(pre+'\n'.join(function(src,n) for n in names)+post)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror',
                    '-fsanitize=undefined,bounds',str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
