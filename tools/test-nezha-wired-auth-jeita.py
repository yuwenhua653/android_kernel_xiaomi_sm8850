#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the actual buck authentication and single-pack JEITA paths against failing providers."""
import os
from pathlib import Path
import subprocess
import tempfile

base = Path(__file__).resolve().parents[1]/'drivers/power/supply/mca/mca_strategy/strategy_charger'
jeita = (base/'mca_buckchg_jeita.c').read_text()
buck = (base/'mca_strategy_buckchg.c').read_text()
header = (base/'inc/mca_buckchg_jeita.h').read_text()

def function(text, name):
    start = text.index(name)
    return text[start:text.index('\n}', start)+2]

preamble = r'''
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
#define IS_ENABLED(c) 1
#define min(a,b) ((a)<(b)?(a):(b))
#define READ_ONCE(x) (x)
#define mca_smartchg_is_extreme_cold_enabled() false
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define min_t(t,a,b) min(a,b)
enum { STRATEGY_FUNC_TYPE_FG, STRATEGY_STATUS_TYPE_FG_BATT_MATCH, ABNORMAL_BATT_FV_MAX=4200,
    MCA_DTPT_MOLECULE_SCALE=8, MCA_DTPT_DENOM_SCALE=10, JEITA_HOT_RECHARGE_VBAT_HYS=150, JEITA_COLD_ZONE_INDEX=1 };
enum {AUTH_VBUS, AUTH_CURRENT, ENABLE, FV, ITERM, FCC, VOTERS};
struct mca_votable {int id,last; bool enabled;}; struct mutex {int unused;}; struct delayed_work {int unused;};
struct strategy_buckchg_dev {struct mca_votable *input_voltage_voter,*charge_limit_voter;int chg_batt_auth_failed,batt_auth;};
static int matched,match_rc,mode,off_rc,temp_rc,volt_rc,temp=250,mv=3900,voltage_reads,fail=-1,events;
static bool hot,normal,armed_early;
static struct mca_votable votes[VOTERS];
static int mca_strategy_func_get_status(int who,int what,int *out)
{assert(who==STRATEGY_FUNC_TYPE_FG&&what==STRATEGY_STATUS_TYPE_FG_BATT_MATCH);*out=matched;return match_rc;}
static int strategy_class_fg_ops_get_voltage(int *out){voltage_reads++;*out=mv;return volt_rc;}
static int strategy_class_fg_ops_get_temperature(int *out){*out=temp;return temp_rc;}
static int strategy_class_fg_get_fastcharge(void){return mode;}
static int strategy_class_fg_set_fastcharge(bool on){assert(!on);if(!off_rc)mode=0;return off_rc;}
static int mca_vote(struct mca_votable *v,const char *n,bool en,int value)
{
    events++;
    if(v->id==fail){fail=-1;return -EIO;}
    if(!strcmp(n,"jeita-hot")) {hot=value!=0;return 0;}
    if(v->id==ENABLE){normal=value!=0;if(normal&&(!votes[FCC].last||!votes[ITERM].last)) armed_early=true;}
    v->last=value;v->enabled=en;return 0;
}
'''
parts = [preamble, header[header.index('struct mca_buckchg_jeita_volt_data {'):header.index('#endif /* __MCA_BUCKCHG_JEITA_H__ */')],
    function(buck,'static void strategy_buckchg_refresh_pack_auth('),
    function(jeita,'static int mca_buckchg_jeita_get_curr('),
    function(jeita,'static bool mca_jeita_above_lower_step('),
    '''static unsigned int mca_jeita_weak_limits(struct mca_buckchg_jeita_dev *d,int *v,int *i){return 0;}''',
    function(jeita,'static int mca_jeita_vote_termination('),
    function(jeita,'static void mca_buckchg_jeita_update('),
    r'''
int main(void) {
    for (int i=0;i<VOTERS;i++)votes[i].id=i;
    struct strategy_buckchg_dev b={.input_voltage_voter=&votes[AUTH_VBUS],
        .charge_limit_voter=&votes[AUTH_CURRENT],.chg_batt_auth_failed=500};
    strategy_buckchg_refresh_pack_auth(&b);assert(!b.batt_auth&&votes[AUTH_VBUS].enabled&&votes[AUTH_CURRENT].enabled);
    matched=1;strategy_buckchg_refresh_pack_auth(&b);
    assert(b.batt_auth&&!votes[AUTH_VBUS].enabled&&!votes[AUTH_CURRENT].enabled);
    match_rc=-EIO;strategy_buckchg_refresh_pack_auth(&b);
    assert(!b.batt_auth&&votes[AUTH_VBUS].enabled&&votes[AUTH_CURRENT].enabled);
    match_rc=0;fail=AUTH_VBUS;strategy_buckchg_refresh_pack_auth(&b);
    assert(!b.batt_auth&&votes[AUTH_VBUS].enabled&&votes[AUTH_CURRENT].enabled);
    strategy_buckchg_refresh_pack_auth(&b);assert(b.batt_auth);
    matched=0;strategy_buckchg_refresh_pack_auth(&b);
    assert(!b.batt_auth&&votes[AUTH_CURRENT].enabled&&votes[AUTH_CURRENT].last==500);
    struct mca_buckchg_jeita_volt_data vs[2]={{4000,800},{4300,500}};
    struct mca_buckchg_jeita_data rows[2]={{.temp_low=0,.temp_high=45,
        .max_current=1000,.vterm=4400,.iterm=200,.volt_para={2,vs}},
        {.temp_low=0,.temp_high=45,.max_current=2000,.vterm=4500,.iterm=300}};
    struct mca_buckchg_jeita_dev d={.voter_ok=1,.en_voter=&votes[ENABLE],.fcc_voter=&votes[FCC],
        .vterm_voter=&votes[FV],.iterm_voter=&votes[ITERM],.proc_data.cur_jeita_index=-1};
    d.jeita_para.jeita_data=rows;d.jeita_para.size=1;
    d.jeita_para.jeita_ffc_data=&rows[1];d.jeita_para.fcc_size=1;
    mode=-ENODATA;off_rc=-EIO;mca_buckchg_jeita_update(&d);assert(!normal&&!voltage_reads);
    off_rc=0;mca_buckchg_jeita_update(&d);
    assert(normal&&!armed_early&&!mode&&hot&&votes[FCC].last==800&&voltage_reads==1);
    mv=4250;volt_rc=-EIO;mca_buckchg_jeita_update(&d);assert(!normal&&d.proc_data.cur_jeita_index==-1);
    volt_rc=0;mca_buckchg_jeita_update(&d);assert(normal&&votes[FCC].last==500&&voltage_reads==3);
    temp_rc=-EIO;mca_buckchg_jeita_update(&d);assert(!normal);
    temp_rc=0;mode=-EIO;mca_buckchg_jeita_update(&d);assert(!normal&&voltage_reads==3);
    mode=1;fail=ITERM;mca_buckchg_jeita_update(&d);assert(!normal&&d.proc_data.cur_jeita_index==-1);
    mca_buckchg_jeita_update(&d);assert(normal&&votes[FCC].last==2000&&votes[ITERM].last==300);
    mode=0;mca_buckchg_jeita_update(&d);assert(normal&&votes[FCC].last==500&&votes[ITERM].last==200);
    temp=650;mca_buckchg_jeita_update(&d);assert(!normal);
    return 0;
}''']
with tempfile.TemporaryDirectory() as directory:
    path=Path(directory)
    (path/'test.c').write_text('\n'.join(parts))
    subprocess.run([os.environ.get('CC','cc'),'-g','-O1','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer',str(path/'test.c'),'-o',str(path/'test')],check=True)
    subprocess.run([path/'test'],check=True)
print('PASS late battery authentication, revocation, sensor errors, normal/FFC selection and JEITA vote retries')
