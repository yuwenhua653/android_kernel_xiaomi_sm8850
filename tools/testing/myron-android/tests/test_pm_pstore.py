#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise actual PM trace callbacks and registration rollback without a backend."""
from pathlib import Path
import re, subprocess, sys, tempfile
k = Path(sys.argv[1] if len(sys.argv) > 1 else 'kernel')
src = (k/'fs/pstore/platform.c').read_text()
names = ['myron_pm_record','myron_pm_phase','myron_pm_device_start','myron_pm_device_end','myron_pm_trace_register','myron_pm_trace_unregister']
functions = []
for name in names:
    match = re.search(r'^static void '+name+r'\([^;{]*\)\s*\{.*?^\}', src, re.M|re.S)
    assert match, name
    functions.append(match[0])
stubs = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#define PSTORE_TYPE_CONSOLE 2
#define pr_err(...) ((void)0)
struct pstore_info;
struct pstore_record {struct pstore_info *psi; int type; char *buf; size_t size;};
struct pstore_info {const char *name; int (*write)(struct pstore_record *);};
static char saved[512]; static int writes;
static int save(struct pstore_record *r) {assert(r->type==2 && r->size<sizeof(saved));memcpy(saved,r->buf,r->size);saved[r->size]=0;writes++;return 0;}
static struct pstore_info psi={"ramoops",save}, *psinfo=&psi;
static void pstore_record_init(struct pstore_record *r,struct pstore_info *p){memset(r,0,sizeof(*r));r->psi=p;}
static unsigned long long ktime_get_mono_fast_ns(void){return 315732919000ULL;}
static int scnprintf(char *b,size_t n,const char *f,...) {va_list a;va_start(a,f);int r=vsnprintf(b,n,f,a);va_end(a);return r<(int)n?r:(int)n-1;}
struct device {char name[512];};
static const char *dev_name(struct device *d){return d->name;}
static const char *dev_driver_string(struct device *d){return "pm-driver";}
static bool myron_pm_trace_active;
static int registered,fail_at,syncs;
static int reg(int mask){if(fail_at==mask)return -ENOMEM;assert(!(registered&mask));registered|=mask;return 0;}
static void unreg(int mask){assert(registered&mask);registered &= ~mask;}
#define register_trace_suspend_resume(f,p) reg(1)
#define register_trace_device_pm_callback_start(f,p) reg(2)
#define register_trace_device_pm_callback_end(f,p) reg(4)
#define unregister_trace_suspend_resume(f,p) unreg(1)
#define unregister_trace_device_pm_callback_start(f,p) unreg(2)
#define unregister_trace_device_pm_callback_end(f,p) unreg(4)
static void tracepoint_synchronize_unregister(void){assert(!registered);syncs++;}
'''
tests = r'''
int main(void){
 psi.name="efi";myron_pm_trace_register();assert(!registered && !myron_pm_trace_active);psi.name="ramoops";
 for(int i=1;i<=4;i*=2) {fail_at=i;int old=syncs;myron_pm_trace_register();assert(!registered && !myron_pm_trace_active);assert(syncs==old+(i!=1));myron_pm_trace_unregister();}
 fail_at=0;myron_pm_trace_register();assert(registered==7 && myron_pm_trace_active);
 myron_pm_phase(psinfo,"dpm_suspend_noirq",2,true);assert(strstr(saved,"phase=dpm_suspend_noirq val=2 begin") && writes==1);
 struct device d={"2400000.eva"};myron_pm_device_start(psinfo,&d,NULL,2);assert(strstr(saved,"dev=2400000.eva driver=pm-driver ops=none event=2 begin"));
 myron_pm_device_end(psinfo,&d,-110);assert(strstr(saved,"rc=-110 end"));
 memset(d.name,'x',sizeof(d.name)-1);myron_pm_device_start(psinfo,&d,"suspend_late",2);assert(strlen(saved)<256 && strstr(saved,"event=2 begin"));
 myron_pm_phase(psinfo,"dpm_suspend_noirq",2,false);assert(strstr(saved,"val=2 end"));
 myron_pm_trace_unregister();assert(!registered && !myron_pm_trace_active);int old=syncs;myron_pm_trace_unregister();assert(syncs==old);
 puts("PASS PM persistent callbacks: phase/device/error records, bounded names and NULL ops");
 puts("PASS ramoops-only registration, all rollback stages, teardown synchronization and repeat cleanup");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c=Path(tmp)/'pm.c'; exe=Path(tmp)/'pm'
    c.write_text(stubs+'\n'.join(functions)+tests)
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
