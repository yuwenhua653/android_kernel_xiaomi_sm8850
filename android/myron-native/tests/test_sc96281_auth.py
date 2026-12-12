#!/usr/bin/env python3
"""Exercise production RX authentication reads and the strategy event preamble."""
import argparse
from pathlib import Path
import subprocess
import tempfile
from test_sc96281_commands import function


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--kernel-root', type=Path, required=True)
    a = p.parse_args()
    mca = a.kernel_root / 'drivers/power/supply/mca'
    driver = (mca / 'mca_hardware_ic/wireless_ic/sc96281/sc96281_core.c').read_text()
    strategy = (mca / 'mca_strategy/strategy_wireless/mca_basic_wireless.c').read_text()
    block = strategy.split('case RX_INT_AUTHEN_FINISH:', 1)[1].split(
        'if (info->proc_data.auth_data != AUTH_STATUS_FAILED)', 1)[0]
    pre = r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define PROJECT_FLAG_ADAPTER_TYPE (1U << 2)
#define PROJECT_FLAG_UUID (1U << 3)
#define ADAPTER_NONE 0
#define ADAPTER_SDP 1
#define ADAPTER_PD 6
#define ADAPTER_XIAOMI_QC3 7
#define ADAPTER_AUTH_FAILED 15
#define AUTH_STATUS_FAILED 0
#define BIT(n) (1U<<(n))
#define WRITE_ONCE(x,v) ((x)=(v))
static bool nezha;
#define IS_ENABLED(x) (nezha)
static int *mock_lock(int *lock) { assert(!*lock); ++*lock; return lock; }
static void mock_unlock(int **lock) { assert(**lock==1); --**lock; }
#define guard(type) __attribute__((cleanup(mock_unlock))) int *held = mock_lock
static u32 get_unaligned_be32(const u8 *p) {
 return (u32)p[0]<<24 | (u32)p[1]<<16 | (u32)p[2]<<8 | p[3];
}
static void put_unaligned_be32(u32 v, u8 *p) {
 p[0]=v>>24; p[1]=v>>16; p[2]=v>>8; p[3]=v;
}
#define WIRELESS_ROLE_MASTER 0
struct sc96281 {
 int fod_lock;
 bool fod_valid, fod_fault;
 struct { bool power_good_flag; int adapter_type; u8 uuid[4], wire_adapter; } proc_data;
};
static void sc96281_fod_failure_locked(struct sc96281 *chip,int error) {
 assert(chip->fod_lock && error==-ENXIO);
 chip->fod_fault=true; chip->fod_valid=false;
}
static uint32_t reads[3];
static int read_count, read_fail, cases;
static int read_field(void *out, size_t size) {
 int i=read_count++;
 if (read_count==read_fail) return -ENXIO;
 assert(i<3); memcpy(out, &reads[i], size); return 0;
}
#define read_cust(chip, field, out) ((void)(chip),read_field(out,sizeof(*(out))))
static int sc96281_read_block(struct sc96281 *chip, uint16_t addr, u8 *out, u8 len) {
 (void)chip; assert(addr==0x01d8 && len==1); return read_field(out,len);
}
'''
    strategy_mocks = r'''
static int sleep_calls, vote_error;
static int platform_class_wireless_set_enable_mode(int role, bool enable) {
 assert(role==0 && !enable); sleep_calls++; return 0;
}
static int mca_rerun_election(void *voter) { assert(voter); return vote_error; }
struct strategy_info {
 void *auth_car_voter;
 struct { int auth_data, adapter_type; u8 uuid[4]; u32 uuid_value; } proc_data;
};
static int event_calls, event_fail, decisions;
static u8 event_uuid[4];
static int platform_class_wireless_get_auth_value(int role, int *out) {
 assert(role==0); if (++event_calls==event_fail) return -EIO;
 *out=12; return 0;
}
static int platform_class_wireless_get_tx_uuid(int role, u8 *out) {
 assert(role==0); if (++event_calls==event_fail) return -EIO;
 memcpy(out,event_uuid,4); return 0;
}
static int platform_class_wireless_get_tx_adapter(int role, int *out) {
 assert(role==0); if (++event_calls==event_fail) return -EIO;
 *out=9; return 0;
}
'''
    pre += '\n'.join(line for line in driver.splitlines()
                     if line.startswith('#define SC96281_OS4_')) + '\n'
    body = '\n'.join(function(driver, n) for n in
                     ['sc96281_adapter_from_wire', 'sc96281_read_auth_locked',
                      'sc96281_get_auth_value', 'sc96281_get_tx_adapter_by_i2c'])
    body += strategy_mocks + '\nstatic void auth_event(struct strategy_info *info) { int ret=0,stop_ret; (void)stop_ret; do {\n'
    body += block + '\ndecisions++;\n} while(0); }\n'
    post = r'''
int main(void) {
 struct sc96281 sc={.proc_data={.power_good_flag=true,.adapter_type=7,.uuid={1,2,3,4}}};
 int out;
 reads[0]=12; reads[1]=9; reads[2]=0x89abcdef;
 for(int i=1;i<=3;i++) {
  sc.fod_fault=false; sc.fod_valid=true;
  read_count=0; read_fail=i; out=-123;
  assert(sc96281_get_auth_value(&out,&sc)==-ENXIO);
  assert(sc.fod_fault && !sc.fod_valid && !sc.fod_lock);
  assert(sc96281_get_auth_value(&out,&sc)==-ENOTCONN);
  assert(out==-123 && read_count==i && sc.proc_data.adapter_type==7);
  assert(memcmp(sc.proc_data.uuid,"\1\2\3\4",4)==0); cases++;
 }
 sc.fod_fault=false; read_fail=0; read_count=0;
 assert(sc96281_get_auth_value(&out,&sc)==0 && out==12);
 assert(sc.proc_data.adapter_type==9);
 assert(memcmp(sc.proc_data.uuid,"\x89\xab\xcd\xef",4)==0); cases++;
 reads[0]=PROJECT_FLAG_ADAPTER_TYPE; reads[1]=ADAPTER_NONE; read_count=0;
 assert(sc96281_get_auth_value(&out,&sc)==0 && read_count==2);
 assert(sc.proc_data.adapter_type==ADAPTER_AUTH_FAILED); cases++;
 reads[0]=0; read_count=0;
 assert(sc96281_get_auth_value(&out,&sc)==0 && read_count==1 && out==0); cases++;
 out=-123; sc.proc_data.adapter_type=7; read_fail=1; read_count=0;
 assert(sc96281_get_tx_adapter_by_i2c(&out,&sc)==-ENXIO);
 assert(out==-123 && sc.proc_data.adapter_type==7); cases++;
 read_fail=0; read_count=0; reads[0]=9;
 assert(sc96281_get_tx_adapter_by_i2c(&out,&sc)==0);
 assert(out==9 && sc.proc_data.adapter_type==9); cases++;
 nezha=true;
 reads[0]=SC96281_OS4_UUID_READY; reads[1]=9; reads[2]=0x89abcdef;
 read_count=0; sc.proc_data.wire_adapter=0; sc.fod_valid=true;
 assert(sc96281_get_auth_value(&out,&sc)==0 && out==4 && read_count==3);
 assert(!sc.fod_valid && sc.proc_data.wire_adapter==9);
 assert(sc.proc_data.adapter_type==ADAPTER_XIAOMI_QC3);
 assert(get_unaligned_be32(sc.proc_data.uuid)==0x89abcdefU); cases++;
 read_count=0; reads[0]=0; sc.fod_valid=true;
 assert(sc96281_get_auth_value(&out,&sc)==0 && out==2 && read_count==2);
 assert(!sc.fod_valid && !get_unaligned_be32(sc.proc_data.uuid)); cases++;
 read_count=0; reads[1]=0;
 assert(sc96281_get_auth_value(&out,&sc)==0 && out==0);
 assert(sc.proc_data.adapter_type==ADAPTER_AUTH_FAILED && !sc.fod_lock); cases++;
 struct strategy_info info={0};
 for(int i=1;i<=3;i++) {
  event_calls=decisions=0; event_fail=i; auth_event(&info);
  assert(event_calls==i && decisions==0 && sleep_calls==i);
  assert(info.proc_data.auth_data==AUTH_STATUS_FAILED);
  assert(info.proc_data.adapter_type==ADAPTER_AUTH_FAILED); cases++;
 }
 event_fail=event_calls=decisions=0;
 memset(event_uuid,0xff,4); auth_event(&info);
 assert(decisions==1 && info.proc_data.uuid_value==0xffffffffU); cases++;
 event_calls=0; memcpy(event_uuid,"\x80\x02\x03\x04",4); auth_event(&info);
 assert(decisions==2 && info.proc_data.uuid_value==0x80020304U); cases++;
 info.auth_car_voter=&info; event_calls=0; vote_error=-EIO;
 auth_event(&info);
 assert(event_calls==3 && sleep_calls==4 && decisions==2);
 assert(info.proc_data.auth_data==AUTH_STATUS_FAILED); cases++;
 printf("PASS: %d production auth cases; read failures; cache; event errors; repeated UUID\n",cases);
}
'''
    with tempfile.TemporaryDirectory() as tmp:
        c, exe = Path(tmp)/'test.c', Path(tmp)/'test'
        c.write_text(pre + body + post)
        subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', str(c), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
