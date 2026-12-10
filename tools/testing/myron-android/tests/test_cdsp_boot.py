#!/usr/bin/env python3
"""Check Canoe CDSP policy and execute its production one-shot boot worker."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[4]
source = (root / 'drivers/remoteproc/qcom_q6v5_pas.c').read_text()
desc = re.search(r'^static const struct qcom_pas_data canoe_cdsp = \{.*?^};', source, re.M | re.S)
worker = re.search(r'^static void canoe_deferred_boot\(.*?^}', source, re.M | re.S)
assert desc and worker
fixture = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
struct qcom_pas_data {
 unsigned canoe_rails,boot_delay,crash_reason_smem,smem_host_id,minidump_id;
 const char *firmware_name,*dtb_firmware_name;int pas_id,dtb_pas_id;
 bool auto_boot;const char *load_state,*ssr_name,*sysmon_name;int ssctl_id;
};
struct work_struct {int unused;};
struct delayed_work {struct work_struct work;};
struct rproc {int unused;};
struct qcom_pas {struct delayed_work deferred_boot;struct rproc *rproc;void *dev;const char *info_name;};
#define container_of(ptr,type,member) ((type *)((char *)(ptr)-offsetof(type,member)))
#define to_delayed_work(w) container_of(w,struct delayed_work,work)
#define dev_info(...) ((void)0)
#define IS_ENABLED(x) (x)
static struct rproc proc;
static int calls,error;
static int rproc_boot(struct rproc *p) {assert(p==&proc);calls++;return error;}
/* PRODUCTION */
int main(void) {
 /* Automatic boot is delayed past the existing ADSP/firmware mount window. */
 assert(canoe_cdsp.auto_boot && canoe_cdsp.boot_delay==36);
 assert(canoe_cdsp.pas_id==18 && canoe_cdsp.dtb_pas_id==0x25);
 assert(!strcmp(canoe_cdsp.firmware_name,"cdsp.mdt"));
 assert(!strcmp(canoe_cdsp.dtb_firmware_name,"cdsp_dtb.mdt"));
 struct qcom_pas pas={.rproc=&proc};
 error=-2;canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==1);
 calls=0;error=0;canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==1);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp)/'boot.c'
    c.write_text(fixture.replace('/* PRODUCTION */',desc[0]+'\n'+worker[0]))
    for profile in (0,1):
        exe = Path(tmp)/f'boot-{profile}'
        subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                        '-Wno-unused-but-set-variable','-fsanitize=undefined','-fno-sanitize-recover=all',
                        f'-DCONFIG_QCOM_MYRON_PAS_CDSP={profile}',str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
print('PASS Canoe CDSP enabled/general policy and one-shot boot success/failure')
