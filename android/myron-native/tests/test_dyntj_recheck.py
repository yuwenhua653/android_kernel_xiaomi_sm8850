#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the bounded Myron dyntj retry, verified registration and teardown."""
import argparse, subprocess, tempfile
from pathlib import Path
ap=argparse.ArgumentParser()
ap.add_argument('--kernel-root',type=Path,required=True)
args=ap.parse_args()
s=(args.kernel_root/'drivers/thermal/qcom/qti_dynamic_hw_trip.c').read_text()
def between(left,right):
    return s[s.index(left):s.index(right,s.index(left))]
code=r'''
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define THERMAL_NAME_LENGTH 24
#define IS_ENABLED(x) enabled
#define IS_ERR(x) ((uintptr_t)(x)>=(uintptr_t)-4095)
#define PTR_ERR(x) ((long)(intptr_t)(x))
#define GFP_KERNEL 0
#define EPROBE_DEFER 517
#define THERMAL_TRIP_FLAG_RW_TEMP 1
#define THERMAL_TRIP_PASSIVE 2
#define QCOM_PLAT_CPUCP 0
#define QCOM_SCMI_VENDOR_PROTOCOL 128
#define IPC_LOGPAGES 2
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,n) ((x)=(n))
#define dev_info(dev,...) do { if (0) printf(__VA_ARGS__); } while (0)
#define dev_err dev_info
#define dev_warn dev_info
#define sched_clock() 12345
struct work_struct {void (*fn)(struct work_struct *);};
struct delayed_work {struct work_struct work; int delay;};
#define container_of(ptr,typ,member) ((typ*)((char*)(ptr)-offsetof(typ,member)))
#define to_delayed_work(ptr) container_of(ptr,struct delayed_work,work)
#define INIT_DEFERRABLE_WORK(ptr,cb) ((ptr)->work.fn=(cb))
#define msecs_to_jiffies(x) (x)
static int schedule_delayed_work(struct delayed_work *w,int ms){
 assert(!w->delay); w->delay=ms; return 1;
}
static void cancel_delayed_work_sync(struct delayed_work *w){w->delay=0;}
struct thermal_trip { int temperature,type,flags; };
struct thermal_zone_device { int unused; };
struct thermal_zone_device_ops { int get_temp,set_trip_temp; };
#define qcom_dynamic_hw_get_cur_trip 1
static const struct thermal_zone_device_ops tzone_ops={1,1};
static int tzone_params;
struct device_node { int id; };
struct device {struct device_node *of_node;};
struct platform_device {struct device dev;void *data;};
struct scmi_handle {int dummy;};
struct scmi_device {struct scmi_handle *handle;};
static struct scmi_device scmi;
#define platform_get_qcom_scmi_device(x) (&scmi)
#define devm_protocol_get(...) dummy
#define platform_set_drvdata(p,d) ((p)->data=(d))
#define platform_get_drvdata(p) ((p)->data)
static int enabled,get_count,sets,logs,registered,removed,readonly,deny,fw,fail,regerr;
static int stop_get,stop_set,dt_target,post_value,post_error;
static struct thermal_zone_device zone;
static struct device_node node;
static struct platform_device dev;
''' + between('struct dyn_hw_trip {','struct dyn_hw_set_param_payload {') + r'''
static struct dyn_hw_trip d;
#undef devm_protocol_get
static struct qcom_scmi_vendor_ops *fake_proto(void) {
 return (struct qcom_scmi_vendor_ops *)&scmi;
}
#define devm_kzalloc(dev,size,flags) (&d)
#define of_find_property(n,k,l) ((n)!=NULL)
static int of_property_read_u32(struct device_node *np,const char *name,u32 *v) {
 *v=!strcmp(name,"qcom,cpu-cluster-type")?np->id:dt_target;return 0;
}
static void *ipc_log_context_create(int pages,const char *name,int flags) {
 logs++; return &logs;
}
static void ipc_log_context_destroy(void *l){assert(l==&logs && logs==1);logs--;}
static int qcom_scmi_vp_get_trip_temp(struct dyn_hw_trip *p,int *v) {
 assert(!p->stopping && !registered);
 get_count++;
 if(stop_get==get_count)p->stopping=true;
 if(fail)return fail;
 *v=fw;return 0;
}
static int qcom_scmi_vp_set_trip_temp(struct dyn_hw_trip *p,int v) {
 assert(!p->stopping && !registered && v==dt_target);
 sets++;
 if(sets==1)assert(get_count==0);
 else {
  assert(sets==2 && enabled && p->cluster_id==1 && p->checks==1);
  assert(p->readonly_target==95000 && v==95000 && get_count==2);
  assert(!fail && fw==105000);
  fw=post_value;fail=post_error;
  if(stop_set)p->stopping=true;
 }
 return deny;
}
static struct thermal_zone_device *thermal_zone_device_register_with_trips(
 const char *name,const struct thermal_trip *t,int n,void *priv,
 const struct thermal_zone_device_ops *ops,int *params,int passive,int poll) {
 assert(n==1 && priv==&d && t->type==THERMAL_TRIP_PASSIVE && t->temperature==95000);
 assert(!registered && ops->get_temp && ops->set_trip_temp==!!(t->flags&1));
 assert(!d.stopping);
 if(!ops->set_trip_temp)assert(get_count>=sets && fw==95000 && !fail);
 if(sets==2)assert(get_count>=3 && !ops->set_trip_temp);
 if(regerr)return (void *)(intptr_t)-EBUSY;
 readonly=!ops->set_trip_temp;registered++;return &zone;
}
static void thermal_zone_device_unregister(struct thermal_zone_device *z){
 assert(z==&zone && registered==1 && !d.recheck.delay && d.stopping);removed++;
}
''' + between('static const struct thermal_zone_device_ops dyntj_readonly_ops','static const struct of_device_id').replace(
    'dyn_th->sdev->handle->devm_protocol_get(dyn_th->sdev,\n\t\t\tQCOM_SCMI_VENDOR_PROTOCOL, &dyn_th->ph)', 'fake_proto()') + r'''
static void begin(void){
 assert(!logs && registered==removed);
 memset(&d,0,sizeof(d));memset(&dev,0,sizeof(dev));dev.dev.of_node=&node;
 get_count=sets=registered=removed=fail=regerr=stop_get=stop_set=readonly=post_error=0;
 node.id=1;enabled=1;deny=-EACCES;post_value=fw=105000;dt_target=95000;
}
static void pending(void){
 begin();assert(!qcom_dynamic_hw_thermal_trip_probe(&dev));
 assert(!registered && !d.tz && !d.last_thresh_req && get_count==1 && sets==1);
 assert(d.recheck.delay==5000 && d.readonly_target==95000 && dev.data==&d);
}
static void run(int ms,int writes,int reads,int next){
 assert(d.recheck.delay==ms && !registered && dev.data==&d);
 d.recheck.delay=0;d.recheck.work.fn(&d.recheck.work);
 assert(sets==writes && get_count==reads && d.recheck.delay==next);
 assert(!d.last_thresh_req && !d.last_req_ts);
 assert(registered?(readonly && d.tz==&zone && !next):!d.tz);
}
static void finish(void){
 int writes=sets,reads=get_count;
 qcom_dynamic_hw_thermal_trip_remove(&dev);
 assert(sets==writes && get_count==reads && !logs && registered==removed && !d.recheck.delay);
}
int main(void){
 int count=0;
 /* A failed probe outside the exact device, DT and firmware tuple cannot retry. */
 for(int i=0;i<11;i++){
  begin();
  if(i==0)node.id=0;
  if(i==1)enabled=0;
  if(i==2)fw=0;
  if(i==3)fail=-EMSGSIZE;
  if(i==4)deny=-EIO;
  if(i==5)fw=93000;
  if(i==6){deny=0;regerr=1;}
  if(i==7)dt_target=94000;
  if(i==8)deny=-EPERM;
  if(i==9)fw=105001;
  if(i==10)node.id=2;
  assert(qcom_dynamic_hw_thermal_trip_probe(&dev)<0);
  assert(!d.recheck.delay && !logs && !registered && !dev.data && sets==1);count++;
 }
 begin();deny=0;assert(!qcom_dynamic_hw_thermal_trip_probe(&dev));
 assert(!get_count && registered && !readonly && d.last_thresh_req==95000);finish();count++;
 begin();fw=95000;assert(!qcom_dynamic_hw_thermal_trip_probe(&dev));
 assert(get_count==1 && registered && readonly && !d.last_thresh_req);finish();count++;

 /* Firmware may already have changed the threshold, or the first GET may fail. */
 pending();fw=95000;run(5000,1,2,0);assert(registered);finish();count++;
 for(int i=0;i<7;i++){
  pending();
  if(i==0)fw=93000;
  if(i==1)fw=100000;
  if(i==2)fw=0;
  if(i==3)fail=-EMSGSIZE;
  if(i==4)fail=-ETIMEDOUT;
  if(i==5)fw=105001;
  if(i==6){fw=95000;regerr=1;}
  run(5000,1,2,25000);
  fw=105000;fail=regerr=0;
  run(25000,1,3,90000);
  fw=95000;run(90000,1,4,0);assert(registered);finish();count++;
 }

 /* Every retry result requires a fresh GET. Never accept stale or short data. */
 int rc[]={0,-EACCES,-ETIMEDOUT};
 for(int a=0;a<3;a++)for(int b=0;b<7;b++){
  pending();deny=rc[a];
  if(b==0)post_value=95000;
  if(b==1)post_value=93000;
  if(b==2)post_error=-EMSGSIZE;
  if(b==3)post_error=-ETIMEDOUT;
  if(b==4){post_value=95000;regerr=1;}
  if(b==5)post_value=0;
  run(5000,2,3,b==0?0:25000);
  if(b==0)assert(registered);
  else {
   regerr=0;fail=0;
   fw=b==4?95000:105000;
   run(25000,2,4,b==4?0:90000);
   if(b==4)assert(registered);
   else {
    if(b==2)fw=95000;
    if(b==3)fail=-ETIMEDOUT;
    run(90000,2,5,0);
    assert(registered==(b==2));
   }
  }
  finish();count++;
 }
 /* Unbinding before or during either transaction must prevent publication. */
 pending();finish();count++;
 pending();d.stopping=true;run(5000,1,1,0);assert(!registered);finish();count++;
 pending();stop_get=2;run(5000,1,2,0);assert(!registered);finish();count++;
 pending();stop_set=1;run(5000,2,2,0);assert(!registered);finish();count++;
 pending();stop_get=3;post_value=95000;run(5000,2,3,0);assert(!registered);finish();count++;
 pending();run(5000,2,3,25000);finish();count++;
 pending();run(5000,2,3,25000);run(25000,2,4,90000);finish();count++;
 printf("PASS %d dyntj probe, single guarded retry, independent GET, read-only recovery and teardown cases\n",count);
}
'''
with tempfile.TemporaryDirectory() as td:
    src=Path(td)/'recheck.c';exe=Path(td)/'recheck'
    src.write_text(code)
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-fsanitize=undefined','-fno-sanitize-recover=all',src,'-o',exe],check=True)
    subprocess.run([exe],check=True)
