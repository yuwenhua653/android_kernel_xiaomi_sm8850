/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/list.h>
#define BIT(i) (1u<<(i))
#define GFP_ATOMIC 0
#define BUSINESS_CHARGER_THREAD_ACTIVE 1
#define MCA_EVENT_TYPE_CHARGER_CONNECT 0
#define MCA_EVENT_TYPE_CHARGE_TYPE 1
#define MCA_EVENT_TYPE_HW_INFO 2
#define MCA_EVENT_CHARGE_STATUS 3
#define MCA_EVENT_TYPE_CP_INFO 4
#define MCA_EVENT_TYPE_SUBPMIC_INFO 5
#define MCA_CHARGE_LOG_ID_BUSINESS_CHG 0
#define MCA_EVENT_USB_CONNECT 1
#define MCA_EVENT_WIRELESS_CONNECT 2
#define pr_err_ratelimited(...) ((void)0)
struct delayed_work { int queued; };
struct charger_event_lis_node { struct list_head lnode; unsigned int event; void *data; };
struct business_charger {
 int list_lock,wait_que,thread_active,wls_support;
 bool stopping,sysfs_registered,debugfs_registered,log_registered;
 unsigned int notifiers_registered;
 int connect_nb,type_change_nb,hw_info_nb,chg_sts_nb,cp_info_nb,debug_nb;
 void *dev,*event_task,*online_wake_lock;
 struct list_head header;
 struct delayed_work delay_report_status_work,delay_enable_rx_work,reset_rx_work;
 struct delayed_work report_quick_charge_type_work,wireless_rerun_usb_sns_work,pmic_init_done_notify_work,usb_rescan_work;
};
static int allocations,queues,drains,notifiers,task_stops,wake_stops,log_stops,sys_stops,debug_stops;
static int g_business_charger_log_ops,stop_flag,boot_queries,wait_calls;
static struct business_charger *current;
static void spin_lock(int *l) { assert(!(*l)++); }
static void spin_unlock(int *l) { assert((*l)--==1); }
static void *kmalloc(size_t n,int f) { allocations++;return malloc(n); }
static void *kmemdup(const void *p,size_t n,int f) { void *r=kmalloc(n,f);memcpy(r,p,n);return r; }
static void kfree(void *p) { if(p){allocations--;free(p);} }
static void wake_up_interruptible(int *q) { (*q)++; }
static void schedule_delayed_work(struct delayed_work *w,unsigned long d) { w->queued=1;queues++; }
static void business_charger_queue(struct business_charger *,struct delayed_work *,unsigned long);
static void cancel_delayed_work_sync(struct delayed_work *w)
{
 assert(current->stopping && !current->event_task && !current->notifiers_registered);
 w->queued=0;drains++;
 business_charger_queue(current,&current->delay_report_status_work,0);
 assert(!current->delay_report_status_work.queued);
}
static void mca_event_block_notify_unregister(int type,int *nb) { notifiers++; }
static void business_charger_sysfs_remove_group(void *dev) { sys_stops++; }
static void mca_debugfs_remove_group(const char *n,void *owner) { debug_stops++; }
static void mca_log_charge_log_unregister(int t,void *ops,void *owner) { log_stops++; }
static void kthread_stop(void *task) { assert(current->stopping && !current->notifiers_registered);task_stops++; }
static void wakeup_source_unregister(void *wake) { assert(drains%7==0);wake_stops++; }
static bool kthread_should_stop(void) { return stop_flag; }
#define wait_event_interruptible(q,condition) ({wait_calls++;stop_flag=1;assert(condition);0;})
static void business_charger_process_online_change(void *c,int e) { boot_queries++; }
static void business_charger_process_wireless_online_change(void *c,int e) { boot_queries++; }
static void business_charger_process_event(void *c) { assert(!stop_flag); }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct business_charger c={.notifiers_registered=63,.sysfs_registered=true,
 .debugfs_registered=true,.log_registered=true,.event_task=&c,.online_wake_lock=&c};
 current=&c;INIT_LIST_HEAD(&c.header);
 int value=7;
 business_charger_add_event_node(1,&value,sizeof(value),&c);
 business_charger_add_event_node(2,NULL,0,&c);
 assert(allocations==3 && c.thread_active && c.wait_que==2);
 business_charger_add_event_node(3,NULL,4,&c);assert(allocations==3);
 business_charger_queue(&c,&c.delay_report_status_work,0);assert(queues==1);
 business_charger_quiesce(&c);
 assert(allocations==0 && list_empty(&c.header) && drains==7 && notifiers==6);
 assert(task_stops==1 && wake_stops==1 && sys_stops==1 && debug_stops==1 && log_stops==1);
 business_charger_add_event_node(1,&value,sizeof(value),&c);assert(!allocations);
 business_charger_quiesce(&c);
 assert(drains==14 && notifiers==6 && task_stops==1 && queues==1);
 /* A failed probe that published only two notifiers must unwind only those. */
 struct business_charger partial={.notifiers_registered=3};current=&partial;INIT_LIST_HEAD(&partial.header);
 business_charger_add_event_node(1,&value,sizeof(value),&partial);
 business_charger_quiesce(&partial);assert(notifiers==8 && drains==21 && !allocations);
 /* kthread_stop must wake the idle wait and exit without processing another event. */
 stop_flag=0;business_charger_event_thread(&partial);
 assert(wait_calls==1 && boot_queries==1);
 stop_flag=1;business_charger_event_thread(&partial);assert(boot_queries==1);
 puts("PASS business teardown: event ownership, partial notifier unwind, seven workers, idle thread stop and idempotent cleanup");
}
