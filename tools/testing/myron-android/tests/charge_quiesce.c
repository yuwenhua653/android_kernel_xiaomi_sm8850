/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#define WRITE_ONCE(p,v) ((p)=(v))
#define CP_ROLE_MASTER 0
#define CP_ROLE_SLAVE 1
#define MCA_QUICK_CHG_CP_DUAL 2
#define MCA_QUICK_CHG_CP_SLAVE 1
#define mca_log_err(...) ((void)0)
struct mca_quick_charge_info {
 bool stopping,force_stop,online;
 int monitor_work,pps_ptf_work,vfc_work;
 struct {int cur_work_cp;} proc_data;
};
static struct mca_quick_charge_info *current;
static int cancel_count,stop_count,fail_master;
static void cancel_delayed_work_sync(int *w)
{ assert(current->stopping && current->force_stop && !current->online);*w=0;cancel_count++; }
static int platform_class_cp_set_charging_enable(int role,bool en)
{ assert(!en && cancel_count%3==0); stop_count++;return !role&&fail_master?-EIO:0; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct mca_quick_charge_info i={.online=true,.monitor_work=1,.pps_ptf_work=1,.vfc_work=1};current=&i;
 mca_quick_charge_quiesce(&i);
 assert(i.stopping && !i.online && stop_count==1 && cancel_count==3);
 i.proc_data.cur_work_cp=MCA_QUICK_CHG_CP_DUAL;fail_master=1;
 mca_quick_charge_quiesce(&i);
 assert(stop_count==3 && cancel_count==6 && !i.monitor_work && !i.vfc_work && !i.pps_ptf_work);
 puts("PASS quick-charge shutdown drains all workers and attempts both CP stops even when master stop fails");
}
