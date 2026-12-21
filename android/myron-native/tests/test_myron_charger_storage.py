#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host-only gate and ownership tests using in-memory substitutes for all storage I/O."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def production(root):
    text = (root / 'drivers/power/supply/mca/mca_shared_memory/charger_partition.c').read_text(encoding='utf8')
    if not re.search(r'static int verified_header_version = -1;', text):
        raise ValueError('unverified header gate must remain closed')
    if not re.search(r'static bool allow_verified_writes;', text):
        raise ValueError('writes must remain opt-in')
    for tag, typ in [('verified_header_version', 'int'), ('allow_verified_writes', 'bool')]:
        if f'module_param({tag}, {typ}, 0444);' not in text:
            raise ValueError('gate must be immutable after load: ' + tag)

    def extract(name):
        matches = re.findall(r'^(?:static )?(?:int |bool |void \*?)' + name +
                             r'\([^;]+?\n\{.*?^\}', text, re.M | re.S)
        if len(matches) != 1:
            raise ValueError('ambiguous function: ' + name)
        return matches[0]

    gate = extract('myron_charger_storage_status')
    functions = ['validate_header', 'transaction_matches', 'finish_transaction',
                 'alloc', 'dealloc', 'read', 'read_record', 'get_eu_model',
                 'read_ocd_count', 'probe']
    return ('#if CONFIG_TARGET_PRODUCT_MYRON\n' + gate + '\n#endif\n'
            + '\n'.join(extract('charger_partition_' + name) for name in functions))


STUBS = r'''
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define EPROBE_DEFER 517
#ifndef ESTALE
#define ESTALE 116
#endif
#ifndef EPROTO
#define EPROTO 71
#endif
#define IS_ENABLED(v) (v)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define CHARGER_PARTITION_MAGIC 0x20240725U
#define CHARGER_PARTITION_RWSIZE 4096
#define CHARGER_PARTITION_HOST_KERNEL 4
#define CHARGER_PARTITION_HOST_LAST 8
#define CHARGER_PARTITION_HEADER 0
#define CHARGER_PARTITION_INFO_LAST 11
#define CHARGER_PARTITION_INFO_2 2
#define GFP_KERNEL 0
#define kzalloc(n,f) calloc(1,n)
#define kfree(p) free(p)
#define devm_kzalloc(d,n,f) (&provider)
#define INIT_DELAYED_WORK(w,f) ((void)0)
#define schedule_delayed_work(w,d) ((void)++queued)
#define platform_set_drvdata(p,d) ((void)0)
#define charger_partition_sysfs_create_group(dev) sysfs_ret
#define mca_log_info(...) ((void)0)
#define dev_info(...) ((void)0)
typedef uint8_t u8;
typedef uint32_t u32;
typedef struct { u32 magic,version,initialized,avaliable,reserved; } charger_partition_header;
typedef struct { u32 eu_mode,ocd_count[2],cuv_count[2],hscd_count,test,reserved; } charger_partition_info_2;
struct platform_device { int dev; };
struct ChargerPartition { int *dev; void *sdev; bool is_charger_partition_rdy,not_notify_module; };
static struct ChargerPartition provider, *charger_partition;
static struct { u32 part_start; } part_info;
static int verified_header_version = -1;
static bool allow_verified_writes;
static void *rw_buf, *rw_owner;
static const int task;
#define current ((void *)&task)
static u8 rw_host,rw_type;
static u32 rw_size;
static int partition_lock;
static void mutex_lock(int *l) { assert(!*l); *l=1; }
static void mutex_unlock(int *l) { assert(*l); *l=0; }
static charger_partition_header disk;
static charger_partition_info_2 record;
static int io_err, writes, reads, queued, sysfs_ret;
static int charger_scsi_read_partition(void *dev,void *data,u32 lba,u32 n)
{
    assert(partition_lock && !dev && n==1);
    reads++;
    if (io_err) return io_err;
    if (lba == 0) memcpy(data,&disk,sizeof(disk));
    else { assert(lba == 2); memcpy(data,&record,sizeof(record)); }
    return 0;
}
static int charger_scsi_write_partition(void *dev,void *data,u32 lba,u32 n)
{
    assert(partition_lock && !dev && n==1 && lba==0);
    assert(allow_verified_writes && verified_header_version >= 0);
    writes++;
    memcpy(&disk,data,sizeof(disk));
    return 0;
}
'''

CASES = r'''
static void check_error(int error)
{
    bool eu = true;
    u32 first = 81, second = 63;
    assert(charger_partition_read_ocd_count(&first,&second) == error);
    assert(charger_partition_get_eu_model(&eu) == error);
    assert(eu && first == 81 && second == 63);
    assert(!rw_buf && !partition_lock && !rw_owner && !writes);
}
int main(void)
{
    struct platform_device p = {0};
    assert(charger_partition_alloc(4,0,32) == -EINVAL);
    assert(charger_partition_read_ocd_count(NULL,NULL) == -EINVAL);
    rw_owner = current;
    assert(charger_partition_alloc(4,2,32) == -EDEADLK);
    rw_owner = NULL;
    sysfs_ret = -EIO;
    assert(charger_partition_probe(&p)==-EIO && !charger_partition && !queued);
    sysfs_ret = 0;
    for (int version=-1; version<=0; version++) {
        for (int allow=0; allow<=1; allow++) {
            verified_header_version=version;
            allow_verified_writes=allow;
            charger_partition=NULL;
            provider.is_charger_partition_rdy=false;
            queued=0;
            int gate=version<0 ? -EOPNOTSUPP : !allow ? -EACCES : 0;
            int pending=CONFIG_TARGET_PRODUCT_MYRON && gate ? gate : -EPROBE_DEFER;
            check_error(pending);
            assert(charger_partition_probe(&p)==0 && charger_partition==&provider);
            assert(queued == !(CONFIG_TARGET_PRODUCT_MYRON && gate));
            check_error(pending);
            if (CONFIG_TARGET_PRODUCT_MYRON && gate) {
                provider.is_charger_partition_rdy=true;
                check_error(gate);
            }
            assert(!reads && !writes);
        }
    }
    /* The version below is only a mock fixture, not a device setting. */
    verified_header_version=19;
    allow_verified_writes=true;
    provider.is_charger_partition_rdy=true;
    io_err=-EIO;
    check_error(-EIO);
    io_err=0;
    disk=(charger_partition_header){0,19,1,1,0};
    check_error(-EPROTO);
    disk.magic=CHARGER_PARTITION_MAGIC;
    disk.version++;
    check_error(-EPROTO);
    disk.version--;
    disk.initialized=0;
    check_error(-EPROTO);
    disk.initialized=1;
    disk.avaliable=0;
    check_error(-EBUSY);
    disk.avaliable=1;
    record.ocd_count[0]=7;
    record.ocd_count[1]=99;
    u32 a=0,b=0;
    assert(charger_partition_read_ocd_count(&a,&b)==0 && a==7 && b==99);
    assert(disk.avaliable==1 && writes==2 && !rw_owner && !rw_buf && !partition_lock);
    puts(CONFIG_TARGET_PRODUCT_MYRON ?
         "PASS Myron permanent gates, deferred probe, no disabled I/O, ownership and error propagation" :
         "PASS non-Myron provider semantics and ownership");
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel-root', required=True, type=Path)
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    source = STUBS + production(args.kernel_root.resolve()) + '\n' + CASES
    with tempfile.TemporaryDirectory(prefix='myron-storage-', dir=Path(__file__).resolve().parent
                                     if os.name == 'nt' else None) as temp:
        path = Path(temp)/'storage.c'
        path.write_bytes(source.encode())
        out = path.with_suffix('.exe' if os.name == 'nt' else '')
        env = dict(os.environ, TMPDIR=temp, TEMP=temp, TMP=temp)
        for myron in (0, 1):
            subprocess.run([args.cc, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-O2',
                            '-DCONFIG_TARGET_PRODUCT_MYRON=' + str(myron), str(path),
                            '-o', str(out)], env=env, timeout=45, check=True)
            subprocess.run([str(out)], env=env, timeout=15, check=True)


if __name__ == '__main__':
    main()
