/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
typedef uint64_t u64;
#define CAM_SMMU_CB_MAX 6
#define GFP_ATOMIC 1
#define READ_ONCE(x) (x)
#define NOTIFY_OK 1
#define CAM_ERR(...) ((void)0)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
struct list_head { struct list_head *next, *prev; };
static void list_init(struct list_head *h) { h->next=h->prev=h; }
static void list_add_tail(struct list_head *n,struct list_head *h) {n->prev=h->prev;n->next=h;h->prev->next=n;h->prev=n;}
static void list_del(struct list_head *n) {n->prev->next=n->next;n->next->prev=n->prev;}
#define list_first_entry_or_null(h,t,m) ((h)->next==(h)?NULL:container_of((h)->next,t,m))
static int irq_context, lock_held, allocated, oom, registered, reg_fail, reg_calls, processed, snapshots;
#define spin_lock_irqsave(p,f) do { assert(!lock_held); lock_held=1;(f)=0;} while(0)
#define spin_unlock_irqrestore(p,f) do { assert(lock_held);lock_held=0;} while(0)
struct iommu_domain {int cookie, id;};
struct device {int id;};
struct cam_smmu_pf_info {int bid, pid, mid;};
struct notifier_block {int (*notifier_call)(struct notifier_block *,unsigned long,void *);};
struct work_struct {bool queued;};
struct cam_context_bank_info {
 struct iommu_domain *domain;struct device *dev;
 const char *name[1];int pf_count;bool io_support;
 struct notifier_block fault_notifier;bool fault_notifier_registered;
};
struct cam_smmu_work_payload {
 struct cam_smmu_pf_info fault;int idx;struct iommu_domain *domain;struct device *dev;
 unsigned long iova;int flags;void *token;struct list_head list;
};
static struct {struct cam_context_bank_info *cb_info;int cb_num,payload_list_lock;
 struct list_head payload_list;struct work_struct smmu_work;bool fault_work_initialized;} iommu_cb_set;
static int g_num_pf_handled=3;
static void *kzalloc(size_t size,int flags) {assert(flags==GFP_ATOMIC);if(oom)return NULL;allocated++;return calloc(1,size);}
static void kfree(void *p) {assert(p && allocated>0);allocated--;free(p);}
static void cam_check_iommu_faults(struct iommu_domain *d,struct cam_smmu_pf_info *p)
{assert(irq_context);p->bid=d->id;p->pid=++snapshots;p->mid=42;}
static void schedule_work(struct work_struct *w) {assert(!lock_held);w->queued=true;}
static unsigned long addresses[8];static int pids[8];
static void cam_smmu_process_fault(struct cam_smmu_work_payload *p)
{assert(!irq_context && !lock_held);assert(p->domain->cookie==77 && p->fault.bid==p->domain->id);
 assert(p->fault.mid==42 && p->dev==iommu_cb_set.cb_info[p->idx].dev);
 addresses[processed]=p->iova;pids[processed++]=p->fault.pid;kfree(p);}
static int qcom_smmu_register_fault_notifier(struct iommu_domain *d,struct notifier_block *n)
{assert(!irq_context && d->cookie==77);if(++reg_calls==reg_fail)return -EIO;registered++;return 0;}
static void qcom_smmu_unregister_fault_notifier(struct iommu_domain *d,struct notifier_block *n)
{assert(!irq_context && d->cookie==77 && registered>0);registered--;}
static void cam_smmu_page_fault_work(struct work_struct *w);
static void flush_work(struct work_struct *w)
{assert(!irq_context && !registered);if(w->queued){w->queued=false;cam_smmu_page_fault_work(w);}}
/* DRIVER FUNCTIONS */
static void irq(struct cam_context_bank_info *cb,u64 addr)
{assert(cb->fault_notifier_registered);irq_context=1;
 assert(cb->fault_notifier.notifier_call(&cb->fault_notifier,3,&addr)==NOTIFY_OK);irq_context=0;}
int main(void)
{
 struct iommu_domain d[2]={{77,4},{77,5}};struct device dev[2]={{1},{2}};
 struct cam_context_bank_info cb[3]={
  {.domain=&d[0],.dev=&dev[0],.name={"cdm"},.io_support=true},
  {.domain=&d[1],.dev=&dev[1],.name={"ife"},.io_support=true},
  {.name={"secure"}},
 };
 iommu_cb_set.cb_info=cb;iommu_cb_set.cb_num=3;iommu_cb_set.fault_work_initialized=true;list_init(&iommu_cb_set.payload_list);
 reg_fail=2;
 assert(cam_smmu_start_faults()==-EIO && !registered);
 assert(!cb[0].fault_notifier_registered && !cb[1].fault_notifier_registered);
 reg_calls=reg_fail=0;
 assert(!cam_smmu_start_faults() && registered==2);
 irq(&cb[0],0x1000);irq(&cb[1],0x2000);irq(&cb[0],0x3000);
 assert(!processed && allocated==3); /* no callbacks in the IRQ */
 assert(d[0].cookie==77 && d[1].cookie==77); /* DMA cookie preserved */
 cam_smmu_stop_faults();
 assert(!registered && !allocated && processed==3);
 assert(addresses[0]==0x1000 && addresses[1]==0x2000 && addresses[2]==0x3000);
 assert(pids[0]==1 && pids[1]==2 && pids[2]==3); /* snapshot did not change in worker */
 cam_smmu_stop_faults(); /* idempotent stop */
 assert(!cam_smmu_start_faults());
 oom=1;irq(&cb[1],0x4000);assert(cb[1].pf_count==1 && !allocated);oom=0;
 irq(&cb[1],0x5000);irq(&cb[1],0x6000);irq(&cb[1],0x7000);
 assert(cb[1].pf_count==3 && allocated==2); /* excess fault freed, budget bounded */
 cam_smmu_stop_faults();assert(processed==5 && !allocated && !registered);
 assert(addresses[3]==0x5000 && addresses[4]==0x6000);
 puts("PASS camera SMMU DMA-cookie preservation, deferred FIFO snapshots, coalesced work drain, OOM, fault budget, registration rollback, stop/restart");
}
