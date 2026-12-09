/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#define WRITE_ONCE(x,v) ((x)=(v))
#define mca_log_err(...) ((void)0)
#define MCA_EVENT_TYPE_PANEL 1
#define MCA_EVENT_TYPE_THERMAL_TEMP 2
#define STRATEGY_FUNC_TYPE_BUCK_CHARGE 3
#define spin_lock_irqsave(l,f) do {(void)(f);assert(!(*(l))++);}while(0)
#define spin_unlock_irqrestore(l,f) do {(void)(f);assert((*(l))--==1);}while(0)
struct delayed_work { int queued; };
enum buck_work_queue { BUCK_WORK_SYSTEM, BUCK_WORK_MOD, BUCK_WORK_MCA };
struct strategy_buckchg_dev {
 int work_lock,strategy_init_done,panel_nb,thermal_board_nb,charge_if_ops,smartchg_ops;
 bool stopping,owns_controls,panel_registered,thermal_registered;
 bool strategy_registered,charge_if_registered,smartchg_registered;
 struct delayed_work monitor_work,sw_cv_work,base_flip_sw_cv_work,wls_revchg_monitor_work;
 struct delayed_work csd_pulse_process_work,source_status_monitor_work,check_pd_secret_work;
 struct delayed_work rerun_handle_pd_auth_work,soc_limit_stepper_work;
};
static int system_wq,queues,drains,unregisters,hardware,detaches;
static struct strategy_buckchg_dev *current;
static void schedule_delayed_work(struct delayed_work *w,unsigned long d) { w->queued=1;queues++; }
static void mod_delayed_work(int q,struct delayed_work *w,unsigned long d) { schedule_delayed_work(w,d); }
static void mca_queue_delayed_work(struct delayed_work *w,unsigned long d) { schedule_delayed_work(w,d); }
static void strategy_buckchg_queue(struct strategy_buckchg_dev *,struct delayed_work *,unsigned long,enum buck_work_queue);
static void cancel_delayed_work_sync(struct delayed_work *w)
{
 assert(current->stopping && !current->work_lock);
 w->queued=0;drains++;
 /* A callback that was running before shutdown tries to requeue an already drained worker. */
 strategy_buckchg_queue(current,&current->monitor_work,0,BUCK_WORK_SYSTEM);
 assert(!current->monitor_work.queued);
}
static void mca_event_block_notify_unregister(int t,int *n) { assert(current->stopping);unregisters++; }
static void mca_strategy_ops_unregister(int t,void *p) { unregisters++; }
static void mca_charge_if_ops_unregister(int p) { unregisters++; }
static void mca_smartchg_if_ops_unregister(int p) { unregisters++; }
static void strategy_buckchg_detach_voters(void *p) { detaches++; }
static int strategy_class_buckchg_ops_set_chg(void *p,bool on)
{ assert(!on && drains%9==0);hardware++;return hardware==1?-EIO:0; }
static int strategy_class_buckchg_ops_adc_enable(void *p,bool on)
{ assert(!on && drains%9==0);hardware++;return 0; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct strategy_buckchg_dev s={.strategy_init_done=1,.owns_controls=true,.panel_registered=true,
 .thermal_registered=true,.strategy_registered=true,.charge_if_registered=true,.smartchg_registered=true};
 current=&s;
 for(int q=0;q<3;q++) strategy_buckchg_queue(&s,&s.monitor_work,0,q);
 assert(queues==3);
 strategy_buckchg_quiesce(&s);
 assert(drains==9 && hardware==2 && unregisters==5 && !s.strategy_init_done && detaches==1);
 strategy_buckchg_quiesce(&s);
 assert(drains==18 && hardware==4 && unregisters==5 && !s.owns_controls);
 strategy_buckchg_quiesce(&s);
 assert(drains==27 && hardware==4 && unregisters==5);
 for(int q=0;q<3;q++) strategy_buckchg_queue(&s,&s.monitor_work,0,q);
 assert(queues==3);
 /* Failure before acquiring any voter must not stop another live provider. */
 struct strategy_buckchg_dev partial={0};current=&partial;
 strategy_buckchg_quiesce(&partial);
 assert(drains==36 && hardware==4 && unregisters==5);
 puts("PASS buck teardown: all nine workers, requeue exclusion, partial ownership, repeated cleanup and stop error retry");
}
