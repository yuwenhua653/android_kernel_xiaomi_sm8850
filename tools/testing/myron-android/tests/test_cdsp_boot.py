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
guard = re.search(r'^static bool canoe_boot_blocked\(.*?^}', source, re.M | re.S)
prepare = re.search(r'^static int qcom_pas_prepare\(.*?^}', source, re.M | re.S)
assert desc and worker and guard and prepare
fixture = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
struct qcom_pas_data {
 unsigned canoe_rails,boot_delay,crash_reason_smem,smem_host_id,minidump_id;
 const char *firmware_name,*dtb_firmware_name;int pas_id,dtb_pas_id;
 bool auto_boot;const char *load_state,*ssr_name,*sysmon_name;int ssctl_id;
};
struct work_struct {int unused;};
struct delayed_work {struct work_struct work;};
struct rproc {struct qcom_pas *priv;};
struct qcom_pas {struct delayed_work deferred_boot;struct rproc *rproc;void *dev;const char *info_name; unsigned canoe_rails;int pas_id;bool main_active,dtb_active;void *crypto;};
#define container_of(ptr,type,member) ((type *)((char *)(ptr)-offsetof(type,member)))
#define to_delayed_work(w) container_of(w,struct delayed_work,work)
#define dev_info(...) ((void)0)
#define dev_info_ratelimited(...) ((void)0)
#define IS_ENABLED(x) (x)
static struct rproc proc;
static int calls,error;
static int rproc_boot(struct rproc *p) {assert(p==&proc);calls++;return error;}
static int effects;
static int qcom_pas_unprepare(struct rproc *p){(void)p;effects++;return 0;}
static int qcom_pas_assign_memory_region(struct qcom_pas *p){(void)p;effects++;return 0;}
static void qcom_pas_unassign_memory_region(struct qcom_pas *p){(void)p;effects++;}
static int icc_set_bw(void *p,unsigned a,unsigned b){(void)p;(void)a;(void)b;effects++;return 0;}
#define UINT_MAX (~0u)
/* PRODUCTION */
int main(void) {
 /* Automatic boot is delayed past the existing ADSP/firmware mount window. */
 assert(canoe_cdsp.auto_boot && canoe_cdsp.boot_delay==36);
 assert(canoe_cdsp.pas_id==18 && canoe_cdsp.dtb_pas_id==0x25);
 assert(!strcmp(canoe_cdsp.firmware_name,"cdsp.mdt"));
 assert(!strcmp(canoe_cdsp.dtb_firmware_name,"cdsp_dtb.mdt"));
 struct qcom_pas pas={.rproc=&proc,.canoe_rails=3,.pas_id=18};
 proc.priv=&pas;
 error=-2;canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==!CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD);
 calls=0;error=0;canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==!CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD);
 effects=0;assert(qcom_pas_prepare(&proc)==(CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD?-EACCES:0));
 assert(effects==(CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD?0:2));
 /* The prepare guard also precedes cleanup if stale active state is present. */
 pas.main_active=true;effects=0;
 assert(qcom_pas_prepare(&proc)==(CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD?-EACCES:0));
 assert(effects==(CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD?0:3));pas.main_active=false;
 for(int id=1;id<=4;id+=3) {
  pas.pas_id=id;calls=0;effects=0;
  canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==1);
  assert(qcom_pas_prepare(&proc)==0 && effects==2);
 }
 pas.pas_id=18;pas.canoe_rails=0;calls=0;effects=0;
 canoe_deferred_boot(&pas.deferred_boot.work);assert(calls==1);
 assert(qcom_pas_prepare(&proc)==0 && effects==0);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp)/'boot.c'
    c.write_text(fixture.replace('/* PRODUCTION */',desc[0]+'\n'+guard[0]+'\n'+worker[0]+'\n'+prepare[0]))
    for profile in (0,1):
        exe = Path(tmp)/f'boot-{profile}'
        subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-Wall','-Wextra','-Werror',
                        '-Wno-unused-but-set-variable','-fsanitize=undefined','-fno-sanitize-recover=all',
                        f'-DCONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD={profile}',str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
assert 'desc->boot_delay && !canoe_boot_blocked(pas)' in source
print('PASS hold off/on: CDSP worker/prepare blocked before effects; normal one-shot boot, ADSP/modem/other-platform paths preserved')
