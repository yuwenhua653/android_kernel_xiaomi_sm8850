#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise wired attach ordering, gauge termination and recharge with real driver functions."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1] / "drivers/power/supply/mca"
fg = (root / "mca_strategy/strategy_fg/mca_nezha_fg_psy.c").read_text()
router = (root / "mca_business/business_charger/mca_business_charger.c").read_text()
quick = (root / "mca_strategy/strategy_charger/mca_strategy_quickchg.c").read_text()
qc_header = (root / "mca_strategy/strategy_charger/inc/mca_quick_charger.h").read_text()


def function(source, name):
    match = re.search(r"^static\s+(?:int|void|bool)\s+" + name + r"\([^;{]*?\)\s*\{", source, re.M)
    if not match:
        raise ValueError(name)
    return source[match.start():source.index("\n}", match.end()) + 2]


pre = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#ifndef EOPNOTSUPP
#define EOPNOTSUPP 95
#endif
#ifndef ENOTCONN
#define ENOTCONN 107
#endif
typedef int64_t s64;
#define div_s64(n,d) ((n)/(d))
#define guard(lock) (void)
#define container_of(p,t,f) ((t *)((char *)(p)-offsetof(t,f)))
#define to_delayed_work(p) container_of(p,struct delayed_work,work)
#define system_wq 0
#define msecs_to_jiffies(x) (x)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; };
struct notifier_block { int unused; };
struct mca_votable { int index; };
enum { MAIN_BUCK_CHARGER, NOTIFY_DONE=0, NOTIFY_OK, MCA_EVENT_USB_DISCONNECT,
       MCA_EVENT_USB_CONNECT, MCA_EVENT_CHARGE_TYPE_CHANGE, STRATEGY_FUNC_TYPE_BUCK_CHARGE,
       STRATEGY_FUNC_TYPE_QUICK_CHARGE, STRATEGY_FUNC_TYPE_JEITA, STRATEGY_FUNC_TYPE_FG,
       STRATEGY_FUNC_TYPE_SMARTCHG, STRATEGY_FUNC_TYPE_THERMAL, STRATEGY_FUNC_TYPE_BMD,
       STRATEGY_STATUS_TYPE_ONLINE, ADAPTER_PROTOCOL_BC12, ADAPTER_PROTOCOL_PD,
       POWER_SUPPLY_PROP_ONLINE, CHARGE_DFX_NOT_STANDARD_ADAPTER, MIEVENT_STATE_PLUG,
       STRATEGY_STATUS_TYPE_ENABLE, STRATEGY_STATUS_TYPE_JEITA_NORMAL_VTERM };
#define IS_ENABLED(v) (v)
#define CONFIG_TARGET_PRODUCT_NEZHA 1
#define MCA_BATTERY_TYPE_SINGLE_NUM_MAX 1
enum { MCA_QUICK_CHG_CH_SINGLE, MCA_QUICK_CHG_CH_MULTI };
enum { XM_CHARGER_TYPE_UNKNOW=0, XM_CHARGER_TYPE_DCP=3, XM_CHARGER_TYPE_FLOAT=4, XM_CHARGER_TYPE_PPS=12 };
"""
term_enum = re.search(r"enum nezha_fg_term_state\s*\{[^}]+\};", fg).group()
models = r"""
struct nezha_fg_psy {
    int lock; unsigned int recharge_rsoc; enum nezha_fg_term_state term;
    struct delayed_work recharge_work; struct notifier_block plug_nb; bool stopping;
};
static int rm, fcc, rm_err, fcc_err, online, online_err, mode_err, disabled;
static int vote_errors[2], vote_calls[2], absent, hold, pending;
static struct mca_votable votes[2]={{0},{1}};
static int nezha_fg_rm(void *fg, int *out){*out=rm; return rm_err;}
static int nezha_fg_fcc(void *fg, int *out){*out=fcc; return fcc_err;}
static int platform_class_buckchg_ops_get_online(unsigned role,int *out){*out=online;return online_err;}
static struct mca_votable *mca_find_votable(const char *n){
    if(absent)return NULL;
    return !strcmp(n,"chg_enable") ? &votes[0] : !strcmp(n,"buck_charge_curr") ? &votes[1] : NULL;
}
static int mca_vote(struct mca_votable *v,const char *name,bool on,int val){
    int i=v->index;assert(!val);vote_calls[i]++;
    if(!i){assert(!strcmp(name,"term_recharge"));if(!on)assert(disabled);hold=on;}
    else assert(!strcmp(name,"qc_done")&&!on);
    return vote_errors[i];
}
static int nezha_fg_set_mode_locked(struct nezha_fg_psy *fg,bool on){
    assert(!on); if(!mode_err)disabled=1;return mode_err;
}
static void mod_delayed_work(int queue,struct delayed_work *w,int delay){pending++;}
struct mca_event_notify_data {const char *event;int event_len;};
union power_supply_propval {int intval;};
struct power_supply {int online;};
struct wireless_psy_info {struct power_supply *wireless_psy;};
struct business_charger {int real_type,bc12_type,pd_type,bc12_active,dam_test_flag;
    int wired_qucik_charge_type,wired_power_max;void *usb_psy_info,*online_wake_lock;
    struct wireless_psy_info *wls_psy_info;};
static unsigned int pd,bc; static int pd_err,bc_err,published=-1,ncalls,lookups,sequence;
static int attach_seen[32],typed[32],type_pos[32];
static int protocol_class_get_adapter_type(unsigned int proto,unsigned int *out){
    lookups++;*out=proto==ADAPTER_PROTOCOL_BC12?bc:pd;
    return proto==ADAPTER_PROTOCOL_BC12?bc_err:pd_err;
}
static int thermal_ok,thermal_error,jeita_mv,jeita_error;
static int mca_strategy_func_get_status(int who,int what,int *value){
    if(who==STRATEGY_FUNC_TYPE_THERMAL){assert(what==STRATEGY_STATUS_TYPE_ENABLE);*value=thermal_ok;return thermal_error;}
    if(who==STRATEGY_FUNC_TYPE_JEITA){assert(what==STRATEGY_STATUS_TYPE_JEITA_NORMAL_VTERM);*value=jeita_mv;return jeita_error;}
    *value=online;return online_err;
}
static int mca_strategy_func_process(int who,int what,int value){
    ++sequence;
    if(what==MCA_EVENT_USB_CONNECT)attach_seen[who]=sequence;
    if(what==MCA_EVENT_CHARGE_TYPE_CHANGE){typed[who]=value;type_pos[who]=sequence;}
    return 0;
}
static void business_charger_update_usb_psy(int type,void *info){published=type;ncalls++;}
static void business_charger_process_usb_sns_func(struct business_charger *c,int event,int *flag){}
static struct power_supply receiver;
static int receiver_missing,receiver_error,refs,gets,resets;
static struct power_supply *power_supply_get_by_name(const char *name){
    assert(!strcmp(name,"wireless"));gets++;
    if(receiver_missing)return NULL;
    refs++;return &receiver;
}
static void power_supply_put(struct power_supply *psy){assert(psy==&receiver&&refs==1);refs--;}
static int power_supply_get_property(struct power_supply *psy,int prop,union power_supply_propval *val){
    assert(psy&&prop==POWER_SUPPLY_PROP_ONLINE);
    if(receiver_error)return -EIO;
    val->intval=psy->online;return 0;
}
#define __pm_relax(p) ((void)0)
#define __pm_stay_awake(p) ((void)0)
#define mca_charge_mievent_set_state(...) ((void)0)
#define mca_charge_mievent_report(...) ((void)0)
#define mca_event_report_uevent(...) (++resets)
struct mca_quick_charge_info {int cp_type,cp_switch_pmic_th;struct {int soc,thermal_cur[2];} proc_data;};
static int soc_rc;
static int mca_quick_charge_update_system_soc(struct mca_quick_charge_info *info){return soc_rc;}
"""
real = [function(fg,n) for n in ("nezha_fg_recharge_due","nezha_fg_apply_term",
        "nezha_fg_release_term","nezha_fg_set_done","nezha_fg_recharge_work","nezha_fg_plug_event")]
real += [function(router,n) for n in ("update_usb_pd_type","business_charger_wireless_offline",
                                      "business_charger_process_online_change")]
real += [re.search(r"^#define ALLOW_ENABLE_CP_BATT_SOC_THR\s+\d+",qc_header,re.M).group(),
         function(quick,"mca_quick_charge_judge_soc"),function(quick,"mca_quick_charge_judge_thermal_vote")]
checks = r"""
int main(void){
    struct nezha_fg_psy f={0};bool due=false;
    struct wireless_psy_info w={0};struct business_charger c={0};struct mca_quick_charge_info q={0};
    const int buck=STRATEGY_FUNC_TYPE_BUCK_CHARGE,fast=STRATEGY_FUNC_TYPE_QUICK_CHARGE;
    c.wls_psy_info=&w;w.wireless_psy=&receiver;
    assert(nezha_fg_set_done(&f,true)==-EOPNOTSUPP&&!hold&&!pending);
    f.recharge_rsoc=9700;fcc=6000000;rm=6000000;
    assert(nezha_fg_set_done(&f,true)==-ENOTCONN);
    online=1;online_err=-EIO;assert(nezha_fg_set_done(&f,true)==-EIO&&!hold);
    online_err=0;absent=1;assert(nezha_fg_set_done(&f,true)==-ENODEV);
    absent=0;vote_errors[0]=-EIO;assert(nezha_fg_set_done(&f,true)==-EIO&&hold&&!vote_calls[1]);
    vote_errors[0]=0;vote_errors[1]=-EIO;
    assert(nezha_fg_set_done(&f,true)==-EIO&&f.term==NEZHA_TERM_APPLY);
    vote_errors[1]=0;nezha_fg_recharge_work(&f.recharge_work.work);
    assert(f.term==NEZHA_TERM_HELD&&hold&&pending);
    rm=5821000;assert(!nezha_fg_recharge_due(&f,&due)&&!due);
    nezha_fg_recharge_work(&f.recharge_work.work);assert(hold&&!disabled);
    rm=5820000;assert(!nezha_fg_recharge_due(&f,&due)&&due);
    fcc_err=-EIO;nezha_fg_recharge_work(&f.recharge_work.work);assert(hold&&!disabled);
    fcc_err=0;rm_err=-EIO;assert(nezha_fg_recharge_due(&f,&due)==-EIO);rm_err=0;
    rm=-1;assert(nezha_fg_recharge_due(&f,&due)==-ERANGE);
    rm=6000001;assert(nezha_fg_recharge_due(&f,&due)==-ERANGE);
    rm=0;fcc=0;assert(nezha_fg_recharge_due(&f,&due)==-ERANGE);
    rm=5820000;fcc=6000000;mode_err=-EIO;
    nezha_fg_recharge_work(&f.recharge_work.work);assert(hold&&f.term==NEZHA_TERM_RELEASE);
    assert(nezha_fg_set_done(&f,true)==-EAGAIN);
    mode_err=0;vote_errors[0]=-EIO;nezha_fg_recharge_work(&f.recharge_work.work);
    assert(f.term==NEZHA_TERM_RELEASE&&disabled);
    vote_errors[0]=0;nezha_fg_recharge_work(&f.recharge_work.work);assert(!hold&&f.term==NEZHA_TERM_IDLE);
    disabled=0;assert(!nezha_fg_set_done(&f,true)&&hold);
    assert(nezha_fg_plug_event(&f.plug_nb,MCA_EVENT_USB_DISCONNECT,NULL)==NOTIFY_OK);
    assert(nezha_fg_set_done(&f,true)==-EAGAIN);
    nezha_fg_recharge_work(&f.recharge_work.work);assert(!hold&&disabled);
    assert(!nezha_fg_set_done(&f,true));online=0;nezha_fg_recharge_work(&f.recharge_work.work);assert(!hold);
    f.stopping=true;assert(nezha_fg_set_done(&f,true)==-ENODEV);
    online=1;bc=XM_CHARGER_TYPE_DCP;pd=XM_CHARGER_TYPE_PPS;
    business_charger_process_online_change(&c,MCA_EVENT_USB_CONNECT);
    assert(typed[buck]==pd&&typed[fast]==pd&&type_pos[fast]>attach_seen[fast]&&published==pd);
    pd_err=-EIO;update_usb_pd_type(&c);assert(c.real_type==bc&&c.pd_type==0);
    bc_err=-EIO;update_usb_pd_type(&c);assert(!c.real_type&&!c.bc12_type);
    bc_err=pd_err=0;update_usb_pd_type(&c);int old_lookups=lookups;
    online=0;business_charger_process_online_change(&c,MCA_EVENT_USB_DISCONNECT);
    assert(!c.real_type&&!c.pd_type&&!c.bc12_type&&!published&&lookups==old_lookups);
    online=1;pd=0;business_charger_process_online_change(&c,MCA_EVENT_USB_CONNECT);
    assert(published==bc&&typed[fast]==bc);
    assert(!gets&&resets==1);
    c.wls_psy_info=NULL;
    business_charger_process_online_change(&c,MCA_EVENT_USB_CONNECT);
    assert(!gets&&typed[fast]==bc);
    online=0;receiver.online=1;
    business_charger_process_online_change(&c,MCA_EVENT_USB_DISCONNECT);
    assert(gets==1&&!refs&&resets==1);
    receiver.online=0;receiver_error=1;
    business_charger_process_online_change(&c,MCA_EVENT_USB_DISCONNECT);
    assert(gets==2&&!refs&&resets==1);
    receiver_error=0;receiver_missing=1;
    business_charger_process_online_change(&c,MCA_EVENT_USB_DISCONNECT);
    assert(gets==3&&!refs&&resets==1);
    receiver_missing=0;business_charger_process_online_change(&c,MCA_EVENT_USB_DISCONNECT);
    assert(gets==4&&!refs&&resets==2);
    q.proc_data.soc=90;assert(!mca_quick_charge_judge_soc(&q));
    q.proc_data.soc=91;assert(mca_quick_charge_judge_soc(&q));soc_rc=-EIO;assert(mca_quick_charge_judge_soc(&q)==-EIO);
    jeita_mv=4400;q.cp_switch_pmic_th=1000;
    assert(mca_quick_charge_judge_thermal_vote(&q,true)==-EAGAIN);
    thermal_ok=1;thermal_error=-ENODEV;assert(mca_quick_charge_judge_thermal_vote(&q,false)==-EAGAIN);
    thermal_error=0;jeita_error=-ENODEV;assert(mca_quick_charge_judge_thermal_vote(&q,true)==-EAGAIN);
    jeita_error=0;jeita_mv=0;assert(mca_quick_charge_judge_thermal_vote(&q,false)==-EAGAIN);
    jeita_mv=4400;q.proc_data.thermal_cur[0]=500;assert(mca_quick_charge_judge_thermal_vote(&q,true));
    q.proc_data.thermal_cur[0]=2000;assert(!mca_quick_charge_judge_thermal_vote(&q,false));
    return 0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    src=d/"wired.c"
    src.write_text("\n".join([pre,term_enum,models,*real,checks]))
    if os.name == "nt":
        subprocess.run(["cl","/nologo","/std:c11","/Od","/RTC1",src.name,"/Fe:wired.exe"],cwd=d,check=True)
        exe=d/"wired.exe"
    else:
        exe=d/"wired"
        subprocess.run([os.getenv("CC","cc"),"-std=gnu11","-O1","-g","-fsanitize=address,undefined",
                        str(src),"-o",str(exe)],check=True)
    subprocess.run([str(exe)],cwd=d,check=True)
print("PASS wired attach, external receiver, termination/recharge, SOC, JEITA and thermal readiness")
