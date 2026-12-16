#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile and exercise the real BWMON zone scaler and MON2/MON3 writes."""
import argparse
from pathlib import Path
import subprocess
import tempfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--kernel-root', type=Path, required=True)
p.add_argument('--source', type=Path)
a = p.parse_args()
src = (a.source or a.kernel_root / 'drivers/soc/qcom/dcvs/bwmon.c').read_text()
start = src.index('#define MB_SHIFT')
end = src.rindex('static __always_inline', start, src.index('void mon_set_zones(', start))
production = src[start:end]
pre = r'''
#include <assert.h>
#include <limits.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define U32_MAX UINT32_MAX
#define MSEC_PER_SEC 1000
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define DIV_ROUND_UP_ULL(n,d) DIV_ROUND_UP(n,d)
#define min(a,b) ((a)<(b)?(a):(b))
#define min_t(t,a,b) min((t)(a),(t)(b))
#define unlikely(x) (x)
#define dev_dbg(...) ((void)0)
#define dev_warn_ratelimited(...) (++warnings)
#define pr_warn(...) (++warnings)
#define WARN(...) assert(0)
struct bw_hwmon { unsigned long up_wake_mbps, down_wake_mbps; };
struct bwmon { struct bw_hwmon hw; u8 count_shift; u32 thres_lim; };
enum mon_reg_type { MON1, MON2, MON3 };
static int warnings;
static u32 regs[8], written;
static u32 calc_zone_counts(struct bw_hwmon *hw) { (void)hw; return 0x01ff03ff; }
#define MON2_THRES_HI(m) 0
#define MON2_THRES_MED(m) 1
#define MON2_THRES_LO(m) 2
#define MON2_ZONE_CNT_THRES(m) 3
#define MON3_THRES_HI(m) 4
#define MON3_THRES_MED(m) 5
#define MON3_THRES_LO(m) 6
#define MON3_ZONE_CNT_THRES(m) 7
static void writel_relaxed(u32 v,unsigned idx) {
 assert(idx < 8 && !(written & (1U<<idx)));
 regs[idx]=v;
 written |= 1U<<idx;
}
'''
post = r'''
static void check(enum mon_reg_type t, unsigned long up, unsigned long down,
                  u32 hi, u32 med, int warn) {
 struct bwmon m={.hw={up,down},.count_shift=16,.thres_lim=THRES_LIM(16)};
 int i=t==MON2?0:4;
 warnings=0;
 written=0;
 set_zone_thres(&m,50,t);
 assert(written==(15U<<i));
 assert(regs[i]==hi && regs[i+1]==med && regs[i+2]==0);
 assert(regs[i+3]==0x01ff03ff && med<=hi && hi<=m.thres_lim);
 assert(warnings==warn);
}
int main(void) {
 assert(mbps_to_count(90112,50,16)==72090);
 assert(mbps_to_count(24576,50,16)==19661);
 for (int t=MON2;t<=MON3;++t) {
  check(t,0,1500,0,0,1);
  /* 50 ms at 64 KiB/count reproduces the observed raw 72090/19661. */
  check(t,90112,24576,65535,19661,0);
  check(t,90112,90112,65535,65534,0);
  check(t,0,0,0,0,0);
  check(t,688,1500,551,550,1);
  check(t,688,0,551,0,0);
  check(t,333,0,267,0,0);
  check(t,81918,1500,65535,1200,0);
  check(t,ULONG_MAX,1500,65535,1200,0);
 }
 /* Use wider reference arithmetic and preserve existing rounding. */
 unsigned long rates[]={0,1,267,551,1500,81920,90112,4096000,UINT32_MAX,ULONG_MAX};
 unsigned int ms[]={1,4,8,16,50,1000};
 for (int s=0;s<32;++s)
  for(unsigned i=0;i<sizeof(ms)/sizeof(*ms);++i)
   for(unsigned j=0;j<sizeof(rates)/sizeof(*rates);++j) {
    __uint128_t v=((__uint128_t)rates[j]*ms[i]<<20)>>s;
    v=(v+999)/1000;
    u32 limit=THRES_LIM(s);
    assert(min(mbps_to_count(rates[j],ms[i],s),limit)==min(v,limit));
   }
 return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / 'zones.c'
    c.write_text(pre + production + post)
    exe = c.with_suffix('')
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
                    str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print('PASS BWMON 18 MON2/MON3 register cases and 1920 threshold conversions')
