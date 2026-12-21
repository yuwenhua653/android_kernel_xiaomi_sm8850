#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Production board-temperature sysfs, MCA delivery and init/unwind checks."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile


def function(text, name):
    match = re.search(r'(?:static\s+)?(?:ssize_t|void|int)\s+(?:__init\s+|__exit\s+)?' +
                      name + r'\s*\([^;{}]*\)\s*\{', text)
    if not match:
        raise ValueError(name)
    end, depth = match.end(), 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[match.start():end]


p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--kernel-root', type=Path, required=True)
p.add_argument('--source', type=Path)
a = p.parse_args()
s = (a.source or a.kernel_root / 'drivers/thermal/xiaomi/mi_thermal_interface.c').read_text()
events = (a.kernel_root / 'drivers/power/supply/mca/include/mca/common/mca_event.h').read_text()
consumer = (a.kernel_root / 'drivers/power/supply/mca/mca_hardware_monitor/mca_connector_antiburn.c').read_text()
code = r'''
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#define __init
#define __exit
#define GFP_KERNEL 0
#define NOTIFY_DONE 0
#define NTC_SCALE_TEMP 1000
#define mca_log_info(...) ((void)0)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define sysfs_emit(b,...) snprintf(b,4096,__VA_ARGS__)
struct mutex { pthread_mutex_t p; };
static void mutex_init(struct mutex *m) { assert(!pthread_mutex_init(&m->p,0)); }
static void mutex_lock(struct mutex *m) { assert(!pthread_mutex_lock(&m->p)); }
static void mutex_unlock(struct mutex *m) { assert(!pthread_mutex_unlock(&m->p)); }
struct device { void *data; };
struct device_attribute { int unused; };
struct attribute_group { int unused; };
static const struct attribute_group **mi_board_thermal_groups;
struct device_node { int unused; };
struct notifier_block { int unused; };
struct connector_antiburn { struct notifier_block thermal_board_nb; int thermal_board_temp; };
static struct connector_antiburn conn;
static void *dev_get_drvdata(struct device *d) { return d->data; }
static int kstrtoint(const char *b,unsigned base,int *v) {
 char *end;long val;
 if(!*b || *b==' ' || *b=='\t' || *b=='\n')return -EINVAL;
 errno=0;val=strtol(b,&end,base);
 if(errno==ERANGE || val>INT_MAX || val<INT_MIN)return -ERANGE;
 if(end==b)return -EINVAL;
 if(*end=='\n')end++;
 if(*end)return -EINVAL;
 *v=val;return 0;
}
''' + '\n'.join(re.search(r'enum '+name+r'\s*\{.*?\};', events, re.S)[0]
                 for name in ['mca_event_type', 'mca_event_code']) + '\n' + function(consumer, 'connector_antiburn_thermal_notifier_event') + r'''
static int delivered[4096], deliveries;
static void mca_event_block_notify(unsigned type,unsigned long event,void *data) {
 assert(type==MCA_EVENT_TYPE_THERMAL_TEMP && event==MCA_EVENT_THERMAL_BOARD_TEMP_CHANGE);
 assert(deliveries<4096);
 delivered[deliveries++]=*(int *)data;
 connector_antiburn_thermal_notifier_event(&conn.thermal_board_nb,event,data);
}
''' + re.search(r'struct mi_board_thermal\s*\{.*?\};', s, re.S)[0] + r'''
#define THERMAL_TEMP_INVALID (-274000)
#define THERMAL_EVENT_UNSPECIFIED 0
#define pr_warn(...) ((void)0)
struct thermal_zone_device { void *data; };
struct thermal_zone_device_ops { int (*get_temp)(struct thermal_zone_device *, int *); };
static struct thermal_zone_device skin;
static int zone_error, registrations, unregisters;
static _Atomic int enables, updates;
static void *thermal_zone_device_priv(struct thermal_zone_device *z) {
 assert(z==&skin); return z->data;
}
''' + function(s, 'mi_board_get_temp') + '\n' + re.search(
    r'static const struct thermal_zone_device_ops mi_board_ops\s*=\s*\{.*?\};', s, re.S)[0] + r'''
static struct thermal_zone_device *thermal_tripless_zone_device_register(
 const char *label, void *data, const struct thermal_zone_device_ops *ops, void *params) {
 assert(!strcmp(label,"mi-board-skin") && ops==&mi_board_ops && !params);
 if (zone_error) return ERR_PTR(zone_error);
 skin.data=data; registrations++; return &skin;
}
static void thermal_zone_device_unregister(struct thermal_zone_device *z) {
 assert(z==&skin && registrations>unregisters); unregisters++;
}
static void thermal_zone_device_enable(struct thermal_zone_device *z) {
 int temp; assert(!mi_board_ops.get_temp(z,&temp)); enables++;
}
static void thermal_zone_device_update(struct thermal_zone_device *z, int event) {
 int temp; assert(event==THERMAL_EVENT_UNSPECIFIED && !mi_board_ops.get_temp(z,&temp)); updates++;
}
static struct mi_board_thermal board_thermal;
static struct device *thermal_message;
static struct device dev;
static struct device_node node;
static int missing, disabled, read_error, alloc_fail, create_error, node_puts, allocs, frees, creates, removes;
static const char *name="VIRTUAL-SENSOR0";
static struct device_node *of_find_node_by_path(const char *path) {
 assert(!strcmp(path,"/soc/thermal-message"));return missing?NULL:&node;
}
static bool of_device_is_available(struct device_node *n) { return !disabled; }
static int of_property_read_string(struct device_node *n,const char *key,const char **v) {
 assert(n==&node && !strcmp(key,"board-sensor"));if(read_error)return read_error;*v=name;return 0;
}
static char *kstrdup(const char *s,int flags) { if(alloc_fail)return NULL;allocs++;return strdup(s); }
static void of_node_put(struct device_node *n) { assert(n==&node);node_puts++; }
static void kfree(const void *p) { assert(p && allocs>frees);frees++;free((void *)p); }
static struct device *thermal_auxiliary_device_create(const char *n,void *data,const struct attribute_group **groups) {
 assert(!strcmp(n,"thermal_message") && data==&board_thermal);creates++;
 if(create_error)return ERR_PTR(create_error);dev.data=data;return &dev;
}
static int screen_active;
static int dev_attr_context_scene, mi_context_work;
static bool context_drained;
static void device_remove_file(struct device *d, int *attr) {
 assert(d==&dev && attr==&dev_attr_context_scene && !removes);
 context_drained=true;
}
static void cancel_delayed_work_sync(int *work) {
 assert(work==&mi_context_work && context_drained && !removes);
 context_drained=false;
}
static void mi_screen_start(struct device *d) { assert(!screen_active && d==&dev); screen_active=1; }
static void mi_screen_stop(void) { assert(screen_active && !removes); screen_active=0; }
static void device_unregister(struct device *d) { assert(d==&dev && allocs>frees && !screen_active);removes++; }
static struct mutex mi_scene_lock = { PTHREAD_MUTEX_INITIALIZER };
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define IS_REACHABLE(x) 1
static int mi_scene, mi_power_scene, mi_context_scene, scene_log[16], nscene;
static unsigned int mi_scene_seq, traces, last_seq;
static bool mi_scene_read_pending;
#define current NULL
#define task_tgid_nr(p) 909
static int mca_smartchg_get_scene(void) { return nscene?scene_log[nscene-1]:0; }
static void trace_scene(struct device *dev,const char *msg,unsigned int seq,int val,...) {
 assert(seq>0 && val==mi_scene && dev);
 if(strstr(msg," request "))assert(seq==++last_seq);
 else assert(strstr(msg," read ") && seq==last_seq);
 traces++;
}
#define dev_info_ratelimited trace_scene
static void mca_smartchg_set_scene(int scene) { assert(nscene<16); scene_log[nscene++]=scene; }
''' + '\n'.join(function(s, n) for n in ['sconfig_show','sconfig_store','board_sensor_show','board_sensor_temp_show',
    'board_sensor_temp_store','mi_board_thermal_init','mi_board_thermal_exit']) + r'''
static int cases;
static void reset(void) {
 memset(&board_thermal,0,sizeof(board_thermal));missing=disabled=read_error=alloc_fail=create_error=0;
 zone_error=registrations=unregisters=enables=updates=0;
 node_puts=allocs=frees=creates=removes=deliveries=0;name="VIRTUAL-SENSOR0";
}
static void init_tests(void) {
 reset();missing=1;assert(mi_board_thermal_init()==-ENODEV && !node_puts && !allocs && !creates);cases++;
 reset();disabled=1;assert(mi_board_thermal_init()==-ENODEV && node_puts==1 && !allocs && !creates);cases++;
 reset();read_error=-EINVAL;assert(mi_board_thermal_init()==-EINVAL && node_puts==1 && !allocs && !creates);cases++;
 reset();name="";assert(mi_board_thermal_init()==-EINVAL && node_puts==1 && !allocs && !creates);cases++;
 reset();alloc_fail=1;assert(mi_board_thermal_init()==-ENOMEM && node_puts==1 && !allocs && !creates);cases++;
 reset();create_error=-EEXIST;assert(mi_board_thermal_init()==-EEXIST && node_puts==1 && allocs==1 && frees==1 && !removes);
 assert(registrations==1 && unregisters==1);
 pthread_mutex_destroy(&board_thermal.lock.p);cases++;
 reset();zone_error=-ENOMEM;assert(!mi_board_thermal_init() && !board_thermal.zone);
 assert(board_sensor_temp_store(&dev,0,"22300",5)==5 && deliveries==1 && delivered[0]==22300);
 assert(!enables && !updates && !unregisters);
 mi_board_thermal_exit();assert(removes==1 && frees==1 && !unregisters);
 pthread_mutex_destroy(&board_thermal.lock.p);cases++;
 reset();assert(!mi_board_thermal_init() && node_puts==1 && allocs==1 && !frees && creates==1);
 char b[4096];assert(board_sensor_show(&dev,0,b)>0 && !strcmp(b,"VIRTUAL-SENSOR0\n"));
 int temp=0;assert(registrations==1 && !mi_board_get_temp(&skin,&temp) && temp==THERMAL_TEMP_INVALID);
 assert(board_sensor_temp_show(&dev,0,b)==-ENODATA && !deliveries);cases++;
}
static void *writer(void *arg) {
 intptr_t base=(intptr_t)arg;
 for(int i=0;i<500;i++) { char b[32];snprintf(b,sizeof(b),"%ld\n",(long)(base+i));
  assert(board_sensor_temp_store(&dev,0,b,strlen(b))==(ssize_t)strlen(b)); }
 return NULL;
}
int main(void) {
 init_tests();
 assert(screen_active);
 char sc[4096];
 assert(sconfig_show(&dev,0,sc)==2 && !strcmp(sc,"0\n"));
 const char *bad_scene[]={"","-1","1","6","18","20","1000","2048","2147483648","15x","19\n\n"};
 for (unsigned j=0;j<sizeof(bad_scene)/sizeof(*bad_scene);j++) {
  assert(sconfig_store(&dev,0,bad_scene[j],strlen(bad_scene[j]))<0 && !mi_scene && !nscene); cases++;
 }
 assert(sconfig_store(&dev,0,"15\00019",5)<0 && !nscene);cases++;
 int scenes[]={19,15,19,0,15,0};
 for(unsigned j=0;j<sizeof(scenes)/sizeof(*scenes);j++){
  char in[8]; int n=snprintf(in,sizeof(in),"%d\n",scenes[j]);
  assert(sconfig_store(&dev,0,in,n)==n && sconfig_store(&dev,0,in,n)==n);
  assert(nscene==(int)j+1 && scene_log[j]==scenes[j]);
  assert(sconfig_show(&dev,0,sc)==n && !strcmp(sc,in));cases++;
 }
 assert(mi_scene_seq==12 && !mi_scene_read_pending && traces==18);
 assert(sconfig_show(&dev,0,sc)==2 && traces==18);
 assert(sconfig_store(&dev,0,"-1",2)<0 && !mi_scene_read_pending && traces==18);cases++;
 char empty_read[4096];
 assert(board_sensor_temp_store(&dev,0,"invalid",7)==-EINVAL);
 assert(!board_thermal.valid && !deliveries);
 assert(board_sensor_temp_show(&dev,0,empty_read)==-ENODATA);cases++;
 int valid[]={INT_MIN,-40000,-1001,-1,0,1,37000,55000,125000,INT_MAX};
 char b[4096],out[4096];
 for(unsigned i=0;i<sizeof(valid)/sizeof(valid[0]);i++) {
  snprintf(b,sizeof(b),"%d\n",valid[i]);int old=deliveries;
  assert(board_sensor_temp_store(&dev,0,b,strlen(b))==(ssize_t)strlen(b));
  int temp=0;
  if(valid[i]<=THERMAL_TEMP_INVALID) {
   assert(!mi_board_get_temp(&skin,&temp) && temp==THERMAL_TEMP_INVALID && !enables && !updates);
  } else {
   assert(!mi_board_get_temp(&skin,&temp) && temp==valid[i] && enables==1 && updates==(int)i-1);
  }
  assert(deliveries==old+1 && delivered[old]==valid[i]);
  assert(conn.thermal_board_temp==valid[i]/1000);
  assert(board_sensor_temp_show(&dev,0,out)==(ssize_t)strlen(b) && !strcmp(b,out));cases++;
 }
 const char *bad[]={"","\n","x","1x","1\n2","2147483648","-2147483649","99999999999999999999999999"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
  int before=deliveries,temperature=board_thermal.temperature;
  assert(board_sensor_temp_store(&dev,0,bad[i],strlen(bad[i]))<0);
  assert(deliveries==before && board_thermal.temperature==temperature);cases++;
 }
 pthread_t t[4];
 for(int i=0;i<4;i++)assert(!pthread_create(&t[i],NULL,writer,(void *)(intptr_t)(i*1000)));
 for(int i=0;i<4;i++)assert(!pthread_join(t[i],NULL));
 assert(deliveries==2010 && board_thermal.temperature==delivered[deliveries-1]);
 assert(conn.thermal_board_temp==board_thermal.temperature/1000);cases++;
 int before=deliveries, prior_updates=updates;
 snprintf(b,sizeof(b),"%d\n",board_thermal.temperature);
 assert(board_sensor_temp_store(&dev,0,b,strlen(b))==(ssize_t)strlen(b));
 assert(deliveries==before+1 && delivered[before]==board_thermal.temperature);cases++;
 assert(updates==prior_updates && enables==1);
 int temp;assert(!mi_board_get_temp(&skin,&temp) && temp==board_thermal.temperature);
 assert(board_sensor_temp_store(&dev,0,"-274000",7)==7);
 assert(!mi_board_get_temp(&skin,&temp) && temp==THERMAL_TEMP_INVALID);
 assert(enables==1 && updates==prior_updates);cases++;
 assert(board_sensor_temp_store(&dev,0,"25000",5)==5);
 assert(!mi_board_get_temp(&skin,&temp) && temp==25000);
 assert(enables==1 && updates==prior_updates+1);cases++;
 mi_board_thermal_exit();assert(removes==1 && frees==1 && unregisters==1);pthread_mutex_destroy(&board_thermal.lock.p);cases++;
 printf("PASS: %d thermal scene/board ABI/init/unwind cases and 2000 concurrent writes\n",cases);
}
'''
with tempfile.TemporaryDirectory() as t:
    c, exe = Path(t)/'test.c', Path(t)/'test'
    c.write_text(code)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror',
                    '-Wno-unused-parameter','-Wno-misleading-indentation',
                    '-fsanitize=undefined','-fno-sanitize-recover=undefined','-pthread',
                    str(c),'-o',str(exe)],check=True)
    subprocess.run([str(exe)],check=True)
