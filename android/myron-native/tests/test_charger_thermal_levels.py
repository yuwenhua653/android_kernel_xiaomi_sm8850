#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise production MCA sysfs/cooling level boundaries and resulting votes."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile
def function(text, name):
    match = re.search(r'(?m)^(?:static\s+)?(?:void|int|ssize_t)\s+' + name +
                      r'\s*\([^;{}]*\)\s*\{', text)
    if not match:
        raise ValueError('Missing function: ' + name)
    start = match.end() - 1
    depth, end = 1, start + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[match.start():end]


p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--kernel-root', type=Path, required=True)
p.add_argument('--source', type=Path)
p.add_argument('--group', choices=['all', 'sysfs', 'cooling', 'consumer', 'wls'], default='all')
a = p.parse_args()
base = a.kernel_root / 'drivers/power/supply/mca/mca_strategy/strategy_charger'
s = (a.source or base / 'mca_charger_thermal.c').read_text()
header = (base / 'inc/mca_charger_thermal.h').read_text()
qcom = (base.parents[1] / 'mca_qcom_sysfs/mca_qcom_sysfs.c').read_text()
qnames = ['wls_quick_chg_control_limit_show', 'wls_quick_chg_control_limit_store']
if '&class_attr_wls_quick_chg_control_limit.attr,' not in qcom:
    raise ValueError('Missing qcom-battery quick charge attribute')
names = ['mca_thermal_record_error', 'mca_thermal_retry',
         'mca_wireless_charger_thermal_handle_limit',
         'mca_charger_thermal_flip_handle_limit',
         'mca_wireless_charger_thermal_flip_handle_limit',
         'mca_charger_thermal_handle_limit',
         'mca_charger_thermal_get_max_level',
         'mca_charger_thermal_get_cur_level',
         'mca_charger_thermal_set_cur_level',
         'mca_thermal_set_wireless_level',
         'mca_get_wls_quick_chg_control_limit',
         'mca_set_wls_quick_chg_control_limit',
         'mca_charger_thermal_wls_super_sts_callback',
         'mca_charger_thermal_sysfs_show',
         'mca_charger_thermal_sysfs_store']
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define smp_load_acquire(ptr) (*(ptr))
#define smp_store_release(ptr,val) (*(ptr)=(val))
#define IS_ENABLED(x) (x)
#define CONFIG_TARGET_PRODUCT_MYRON 1
#define PAGE_SIZE 4096
#define sysfs_emit(buf,...) snprintf(buf,PAGE_SIZE,__VA_ARGS__)
struct class;
struct class_attribute;
static int thermal_info_srcu,locks,retries,allow_retry;
static int srcu_read_lock(int *p) { assert(!locks++); return 17; }
static void srcu_read_unlock(int *p,int idx) { assert(idx==17 && locks--==1); }
#define srcu_dereference(p,d) (assert(locks==1), (p))
#define msecs_to_jiffies(ms) (ms)
#define min(a,b) ((a)<(b)?(a):(b))
#define mca_log_info(...) ((void)0)
static int logged_quick, logged_level, logged_calls, logged_source;
#define dev_info_ratelimited(dev,msg,q,l,rm,rc,source) do { logged_source=(source);logged_quick=(q); logged_level=(l); logged_calls++; } while(0)
#define mca_log_err(...) ((void)0)
#define STRATEGY_FUNC_TYPE_QUICK_WIRELESS 1
#define STRATEGY_FUNC_TYPE_BASIC_WIRELESS 2
#define MCA_EVENT_WIRELESS_THERMAL_PHONE_FLAG 3
#define XM_CHARGER_TYPE_HVDCP3_B 10
#define XM_CHARGER_TYPE_HVDCP3P5 11
#define XM_CHARGER_TYPE_PPS 12
#define XM_CHARGER_TYPE_PD_VERIFY 13
#define MCA_CHARGER_THERMAL_SYSFS_ATTRS_SIZE 8
#define FG_IC_MASTER 0
struct delayed_work { int unused; };
struct device { void *data; };
struct thermal_cooling_device { void *devdata; };
struct device_attribute { struct { const char *name; } attr; };
struct mca_sysfs_attr_info { int sysfs_attr_name; };
struct mca_votable { int value; bool enabled; };
static struct mca_sysfs_attr_info attribute;
static struct mca_sysfs_attr_info mca_charger_thermal_sysfs_field_tbl[8];
static int votes,events;
static void *dev_get_drvdata(struct device *d) { return d->data; }
static int schedule_delayed_work(struct delayed_work *w, int ms) {
 /* Valid votes and invalid requests must never schedule a retry. */
 assert(allow_retry && ms==1000); retries++; return 0;
}
static int mca_strategy_func_process(int s,int e,int v) { events++;return 0; }
static int mca_vote(struct mca_votable *v,const char *name,bool en,int val) {
 assert(v); v->value=val;v->enabled=en;votes++;return 0;
}
static int mca_rerun_election(struct mca_votable *v) { assert(v); return 0; }
static struct mca_sysfs_attr_info *mca_sysfs_lookup_attr(const char *n,void *t,int size) { return &attribute; }
static int platform_fg_ops_get_batt_cell_info(int ic,const char **name) { *name="test";return 0; }
/* Model Linux kstrtoint: bounded conversion, at most one trailing LF. */
static int kstrtoint(const char *s,unsigned base,int *v) {
 char *end;long n;
 if(!*s || *s==' ' || *s=='\t' || *s=='\n') return -EINVAL;
 errno=0;n=strtol(s,&end,base);
 if(errno==ERANGE || n>INT_MAX || n<INT_MIN) return -ERANGE;
 if(end==s) return -EINVAL;
 if(*end=='\n')end++;
 if(*end) return -EINVAL;
 *v=n;return 0;
}
''' + header + r'''
static struct mca_thermal_info info, *g_wlscharger_thermal_info;
static void mca_charger_thermal_update_chg_curr(struct mca_thermal_info *p) { }
''' + '\n'.join(function(s, n) for n in names) + '\n' + '\n'.join(function(qcom, n) for n in qnames) + r'''
static struct mca_votable wired[THERMAL_MODE_MAX],wireless[THERMAL_MODE_WIRELESS_MAX],flip;
static struct device dev={&info};
static struct device_attribute attr={{"test"}};
static struct thermal_cooling_device cdev={&info};
static int cases;
static void reset(int max) {
 memset(&info,0,sizeof(info));memset(wired,0,sizeof(wired));memset(wireless,0,sizeof(wireless));
 info.support_wireless=1;info.wireless_car_column=true;
 info.dev=&dev;info.batt_cell_name="test";info.online=info.wls_online=1;
 info.wired_ctrl_info.voter_ok=info.wireless_ctrl_info.voter_ok=1;
 info.wired_ctrl_info.max_level=info.wireless_ctrl_info.max_level=max;
 info.flip_voter=info.wls_flip_voter=&flip;
 for(int i=0;i<THERMAL_MODE_MAX;i++)info.wired_voter[i]=&wired[i];
 for(int i=0;i<THERMAL_MODE_WIRELESS_MAX;i++)info.wireless_voter[i]=&wireless[i];
 for(int i=0;i<MAX_THERMAL_LEVEL;i++) {
  int *w=(int *)&info.wired_thermal_data[i],*q=(int *)&info.wireless_thermal_data[i];
  for(int j=0;j<THERMAL_MODE_MAX;j++)w[j]=4000-i*100-j;
  for(int j=0;j<THERMAL_MODE_WIRELESS_MAX;j++)q[j]=3000-i*100-j;
  info.wired_flip_thermal_data[i]=2000-i*100;
  info.wireless_flip_thermal_data[i]=1000-i*50;
 }
 votes=events=0;
}
static void test_sysfs(void) {
 const int attrs[]={MCA_THERMAL_WIRED_CTRL_LIMIT,MCA_THERMAL_WIRELESS_CTRL_LIMIT,MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT};
 const char *bad[]={"-1","-2147483648","2147483647","2147483648","4294967296","1garbage","","1\n2"};
 for(int max=0;max<=MAX_THERMAL_LEVEL;max++)for(unsigned a=0;a<3;a++) {
  reset(max);attribute.sysfs_attr_name=attrs[a];
  int *level=a==0?&info.wired_ctrl_info.limit_level:a==1?&info.wireless_ctrl_info.limit_level:&info.wireless_ctrl_info.quickchg_limit_level;
  info.smartchg_data.wls_super_sts=(a==2);
  *level=max;struct mca_thermal_info before=info;
  for(unsigned j=0;j<sizeof(bad)/sizeof(bad[0]);j++) {
   assert(mca_charger_thermal_sysfs_store(&dev,&attr,bad[j],strlen(bad[j]))<0);
   assert(!memcmp(&before,&info,sizeof(info)) && votes==0 && events==0);cases++;
  }
  char buf[32];snprintf(buf,sizeof(buf),"%d\n",max+1);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,strlen(buf))==-EINVAL);
  assert(*level==max && votes==0 && events==0);cases++;
  for(int v=0;v<=max;v++) {
   snprintf(buf,sizeof(buf),"%d\n",v);size_t len=strlen(buf);
   assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,len)==(ssize_t)len);
   assert(*level==v);
   if(v)assert((a==0?wired[0].value:wireless[0].value)==(a==0?4000:3000)-(v-1)*100);
   cases++;
  }
 }
}
/* Even a stale DT maximum cannot authorize writing past either table. */
static void test_absolute_limits(void) {
 const int attrs[]={MCA_THERMAL_WIRED_CTRL_LIMIT,MCA_THERMAL_WIRELESS_CTRL_LIMIT,MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT};
 for(int mode=0;mode<2;mode++)for(unsigned a=0;a<3;a++) {
  reset(MAX_THERMAL_LEVEL+1);info.support_base_flip=mode;
  attribute.sysfs_attr_name=attrs[a];info.smartchg_data.wls_super_sts=(a==2);
  struct mca_thermal_info before=info;
  char buf[32];snprintf(buf,sizeof(buf),"%d",MAX_THERMAL_LEVEL+1-mode);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,strlen(buf))==-EINVAL);
  assert(!memcmp(&before,&info,sizeof(info)) && votes==0 && events==0);cases++;
 }
}
static void test_cooling(void) {
 for(int max=0;max<=MAX_THERMAL_LEVEL+1;max++)for(int mode=0;mode<2;mode++) {
  reset(max);info.support_base_flip=mode;unsigned long limit,cur;
  assert(mca_charger_thermal_get_max_level(&cdev,&limit)==0);
  assert(limit==(unsigned long)min(max,MAX_THERMAL_LEVEL-mode));cases++;
  for(unsigned long v=0;v<=limit;v++) {
   assert(mca_charger_thermal_set_cur_level(&cdev,v)==0);
   assert(mca_charger_thermal_get_cur_level(&cdev,&cur)==0 && cur==v);
   cases++;
  }
  const unsigned long bad[]={limit+1,ULONG_MAX,(unsigned long)INT_MAX+1};
  for(unsigned i=0;i<3;i++) {
   votes=0;int old=info.wired_ctrl_info.limit_level;
   assert(mca_charger_thermal_set_cur_level(&cdev,bad[i])==-EINVAL);
   assert(info.wired_ctrl_info.limit_level==old && votes==0);cases++;
  }
 }
}
static void test_consumer_bounds(void) {
 const int bad[]={-1,INT_MIN,17,INT_MAX};
 for(int max=MAX_THERMAL_LEVEL;max<=MAX_THERMAL_LEVEL+1;max++)
 for(unsigned b=0;b<4;b++)for(int quick=0;quick<2;quick++) {
  reset(max);info.smartchg_data.wls_super_sts=quick;
  if(quick) info.wireless_ctrl_info.quickchg_limit_level=bad[b];
  else info.wireless_ctrl_info.limit_level=bad[b];
  assert(mca_wireless_charger_thermal_handle_limit(&info,&info.wireless_ctrl_info,info.wireless_thermal_data,info.wireless_voter)==-EINVAL);
  assert(!votes && !events);cases++;
  info.wired_ctrl_info.limit_level=bad[b];
  assert(mca_charger_thermal_handle_limit(&info,&info.wired_ctrl_info,info.wired_thermal_data,info.wired_voter)==-EINVAL);
  assert(!votes);cases++;
  info.wireless_ctrl_info.limit_level=bad[b];
  assert(mca_charger_thermal_flip_handle_limit(&info,&info.wired_ctrl_info,info.wired_flip_thermal_data,&flip)==-EINVAL);
  assert(mca_wireless_charger_thermal_flip_handle_limit(&info,&info.wireless_ctrl_info,info.wireless_flip_thermal_data,&flip)==-EINVAL);
  assert(!votes);cases++;
 }
 reset(16);info.wired_ctrl_info.limit_level=info.wireless_ctrl_info.limit_level=16;
 assert(mca_charger_thermal_flip_handle_limit(&info,&info.wired_ctrl_info,info.wired_flip_thermal_data,&flip)==-EINVAL);
 assert(mca_wireless_charger_thermal_flip_handle_limit(&info,&info.wireless_ctrl_info,info.wireless_flip_thermal_data,&flip)==-EINVAL);
 assert(!votes);cases++;
 /* Valid table limits continue to take the lower configured current. */
 reset(16);info.wireless_ctrl_info.limit_level=16;info.wireless_ctrl_info.chg_curr=700;
 assert(mca_wireless_charger_thermal_handle_limit(&info,&info.wireless_ctrl_info,info.wireless_thermal_data,info.wireless_voter)==0);
 for(int i=0;i<THERMAL_MODE_WIRELESS_MAX;i++)assert(wireless[i].enabled && wireless[i].value==700);
 cases++;
 /* A ten-column table must leave the car-only voter untouched. */
 reset(MAX_THERMAL_LEVEL);info.wireless_car_column=false;info.wireless_ctrl_info.limit_level=1;
 assert(mca_wireless_charger_thermal_handle_limit(&info,&info.wireless_ctrl_info,info.wireless_thermal_data,info.wireless_voter)==0);
 assert(votes==THERMAL_MODE_WIRELESS_LEGACY_MAX && !wireless[THERMAL_MODE_WIRELESS_XIAOMI_CAR].enabled);
 cases++;
}
static void test_wls_quick(void) {
 char buf[PAGE_SIZE],input[32];
 const char *bad[]={"-1","16","401","1515","2147483648","1x","1\n2",""};
 reset(15);
 info.wireless_car_column=false;
 assert(!mca_thermal_set_wireless_level(&info,3,false));
 attribute.sysfs_attr_name=MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT;
 for(int mode=0;mode<4;mode++) {
  g_wlscharger_thermal_info=mode==0 ? NULL : &info;
  info.stopping=mode==1;info.support_wireless=mode!=2;info.support_base_flip=mode==3;
  int err=mode<2 ? -ENODEV : -EOPNOTSUPP;
  assert(wls_quick_chg_control_limit_show(NULL,NULL,buf)==err);
  assert(wls_quick_chg_control_limit_store(NULL,NULL,"2",1)==err);
  assert(!locks && !votes && !events && !info.wireless_ctrl_info.quickchg_limit_level);cases++;
 }
 info.support_base_flip=false;
 for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
  assert(wls_quick_chg_control_limit_store(NULL,NULL,bad[i],strlen(bad[i]))<0);
  assert(!locks && !votes && !events && !info.wireless_ctrl_info.quickchg_limit_level);cases++;
 }
 for(int level=0;level<=15;level++) {
  int len=snprintf(input,sizeof(input),"%d\n",level);
  assert(wls_quick_chg_control_limit_store(NULL,NULL,input,len)==len);
  assert(mca_charger_thermal_sysfs_show(&dev,&attr,buf)==len && !strcmp(input,buf));
  assert(info.wireless_ctrl_info.limit_level==3 && wireless[0].value==2800);
  assert(!info.wireless_ctrl_info.wls_thermal_remove && !locks);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,1));
  assert(wireless[0].enabled==(level!=0));
  assert(logged_quick && logged_level==level);
  if(level)assert(wireless[0].value==3000-(level-1)*100);
  assert(!wireless[THERMAL_MODE_WIRELESS_XIAOMI_CAR].enabled);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,"1",1)==1);
  assert(wls_quick_chg_control_limit_show(NULL,NULL,buf)==2 && !strcmp(buf,"1\n"));
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,0));
  assert(wireless[0].value==2800 && !locks);
  assert(!logged_quick && logged_level==3);cases++;
 }
 int before_logs=logged_calls;
 info.wls_online=false;votes=0;
 assert(wls_quick_chg_control_limit_store(NULL,NULL,"15",2)==2 && !votes);
 assert(!mca_charger_thermal_wls_super_sts_callback(&info,1) && !votes);
 assert(before_logs==logged_calls);cases++;
 info.wls_online=true;info.wireless_ctrl_info.chg_curr=700;
 assert(!mca_charger_thermal_wls_super_sts_callback(&info,1));
 assert(wireless[0].enabled && wireless[0].value==700 && !locks);cases++;
 info.wireless_ctrl_info.voter_ok=false;allow_retry=1;votes=0;
 assert(wls_quick_chg_control_limit_store(NULL,NULL,"8",1)==-EAGAIN);
 assert(!locks && !votes && retries==1 && info.wireless_ctrl_info.quickchg_limit_level==8);
 allow_retry=0;cases++;
}
static void test_first_level(void) {
 char buf[20];
 reset(15);g_wlscharger_thermal_info=&info;
 wireless[0].enabled=true;wireless[0].value=525;
 assert(!mca_charger_thermal_wls_super_sts_callback(&info,1));
 assert(!votes && wireless[0].enabled && wireless[0].value==525);
 assert(!mca_charger_thermal_wls_super_sts_callback(&info,0));
 assert(!votes && wireless[0].enabled && wireless[0].value==525);
 attribute.sysfs_attr_name=MCA_THERMAL_WIRELESS_CHG_CURR;
 assert(mca_charger_thermal_sysfs_store(&dev,&attr,"800000",6)==6);
 assert(wireless[THERMAL_MODE_WIRELESS_AUTHEN_20W].enabled);
 assert(wireless[THERMAL_MODE_WIRELESS_AUTHEN_20W].value==800);
 assert(mca_charger_thermal_sysfs_store(&dev,&attr,"0",1)==1);
 assert(!wireless[THERMAL_MODE_WIRELESS_AUTHEN_20W].enabled);cases++;
 for(int initial=0;initial<2;initial++) for(int level=1;level<=15;level++) {
  reset(15);g_wlscharger_thermal_info=&info;info.wireless_car_column=false;
  info.smartchg_data.wls_super_sts=initial;
  attribute.sysfs_attr_name=initial ? MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT : MCA_THERMAL_WIRELESS_CTRL_LIMIT;
  int n=snprintf(buf,sizeof(buf),"%02d\n",level);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,buf,n)==n);
  assert(wireless[0].enabled && logged_level==level && logged_source==initial);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,!initial));
  assert(logged_quick==!initial && logged_level==level && logged_source==initial);
  for(int i=0;i<10;i++)assert(wireless[i].enabled && wireless[i].value==3000-(level-1)*100-i);
  assert(info.wireless_ctrl_info.limit_level==(initial?0:level));
  assert(info.wireless_ctrl_info.quickchg_limit_level==(initial?level:0));
  attribute.sysfs_attr_name=initial ? MCA_THERMAL_WIRELESS_CTRL_LIMIT : MCA_THERMAL_WIRELESS_QUICK_CHG_CTRL_LIMIT;
  int prior=votes;
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,"0\0x",3)==-EINVAL);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,"16",2)==-EINVAL);
  assert(mca_charger_thermal_sysfs_store(&dev,&attr,"0x1",3)<0);
  assert(wls_quick_chg_control_limit_store(NULL,NULL,"0\0x",3)==-EINVAL);
  assert(votes==prior && wireless[0].enabled);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,!initial));
  assert(logged_level==level && logged_source==initial);
  if(initial)assert(mca_charger_thermal_sysfs_store(&dev,&attr,"0",1)==1);
  else assert(wls_quick_chg_control_limit_store(NULL,NULL,"0",1)==1);
  assert(logged_source==!initial && logged_level==0);
  for(int i=0;i<10;i++)assert(!wireless[i].enabled);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,initial));
  assert(logged_level==level && logged_source==initial && wireless[0].enabled);
  assert(!mca_charger_thermal_wls_super_sts_callback(&info,!initial));
  assert(logged_level==0 && !wireless[0].enabled && !locks);cases++;
 }
 reset(15);g_wlscharger_thermal_info=&info;
 info.wls_online=false;
 attribute.sysfs_attr_name=MCA_THERMAL_WIRELESS_CTRL_LIMIT;
 assert(mca_charger_thermal_sysfs_store(&dev,&attr,"010",3)==3);
 assert(wls_quick_chg_control_limit_store(NULL,NULL,"010",3)==3);
 assert(info.wireless_ctrl_info.limit_level==10 && info.wireless_ctrl_info.quickchg_limit_level==10);
 assert(!votes);info.wls_online=true;
 assert(!mca_charger_thermal_wls_super_sts_callback(&info,1));
 assert(wireless[0].enabled && wireless[0].value==2100 && logged_level==10);cases++;
}
int main(int argc, char **argv) {
 assert(argc==2);
 if(!strcmp(argv[1],"all") || !strcmp(argv[1],"wls")) { test_wls_quick(); test_first_level(); }
 if(!strcmp(argv[1],"all") || !strcmp(argv[1],"sysfs")) { test_sysfs(); test_absolute_limits(); }
 if(!strcmp(argv[1],"all") || !strcmp(argv[1],"cooling")) test_cooling();
 if(!strcmp(argv[1],"all") || !strcmp(argv[1],"consumer")) test_consumer_bounds();
 printf("PASS: %d MCA thermal range/rejected-write/cooling/table-vote cases\n",cases);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / 'test.c'
    exe = Path(tmp) / 'test'
    c.write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-parameter', '-Wno-unused-function',
                    '-Wno-sign-compare', '-fsanitize=undefined',
                    '-fno-sanitize-recover=undefined', str(c), '-o', str(exe)], check=True)
    subprocess.run([str(exe), a.group], check=True)
