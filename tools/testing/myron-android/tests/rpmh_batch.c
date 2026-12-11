// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <errno.h>
struct list_head { struct list_head *next; };
#define list_for_each_entry(pos,head,member) \
 for(struct list_head *it=(head)->next;it;it=it->next) \
  for(bool once=true;once;) \
   for(pos=(void*)((char*)it - offsetof(__typeof__(*pos),member));once;once=false)
struct tcs_request { int id; };
struct rpmh_request { struct tcs_request msg; };
struct batch_cache_req { struct list_head list; int count; struct rpmh_request rpm_msgs[2]; };
struct cache_req { struct list_head list; int addr,sleep_val,wake_val; };
struct rpmh_ctrlr { struct list_head batch_cache,cache; bool dirty; int cache_lock; };
#define ctrlr_to_drv(c) (c)
#define RPMH_SLEEP_STATE 0
#define RPMH_WAKE_ONLY_STATE 1
#define lockdep_assert_irqs_disabled() do {} while(0)
#define pr_debug(...) do {} while(0)
static int calls,fail_at,invalidations,wakeups,single_calls;
static bool held,busy;
static bool spin_trylock(int *lock) { (void)lock;if(busy)return false;assert(!held);held=true;return true; }
static void spin_unlock(int *lock) { (void)lock;assert(held);held=false; }
static int rpmh_rsc_write_ctrl_data(struct rpmh_ctrlr *c,const struct tcs_request *m)
{ (void)c;assert(held);assert(m->id>=1&&m->id<=6);calls++;return calls==fail_at?-ENOSPC:0; }
static void rpmh_rsc_invalidate(struct rpmh_ctrlr *c) { (void)c;assert(held);invalidations++; }
static void rpmh_rsc_write_next_wakeup(struct rpmh_ctrlr *c) { (void)c;assert(held);wakeups++; }
static bool is_req_valid(struct cache_req *p) { return p->addr != 0; }
static int send_single(struct rpmh_ctrlr *c,int state,int addr,int val)
{ (void)c;(void)state;(void)addr;(void)val;assert(held);single_calls++;return 0; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct batch_cache_req batch[3]={0};struct cache_req cache={.addr=1};
 struct rpmh_ctrlr c={.batch_cache={&batch[0].list},.cache={&cache.list}};
 for(int i=0;i<3;i++){batch[i].count=2;batch[i].rpm_msgs[0].msg.id=i*2+1;batch[i].rpm_msgs[1].msg.id=i*2+2;if(i<2)batch[i].list.next=&batch[i+1].list;}
 for(int failure=1;failure<=6;failure++) {
  c.dirty=true;calls=invalidations=wakeups=single_calls=0;fail_at=failure;
  assert(rpmh_flush(&c)==-ENOSPC);assert(calls==failure&&c.dirty&&!held);
  assert(invalidations==1&&!wakeups&&!single_calls);
  /* Next idle attempt must invalidate the partial set and retry every vote. */
  fail_at=0;calls=0;assert(!rpmh_flush(&c));
  assert(calls==6&&!c.dirty&&!held&&invalidations==2&&wakeups==1&&single_calls==2);
  calls=0;assert(!rpmh_flush(&c));assert(!calls&&invalidations==2&&wakeups==2);
 }
 busy=true;calls=0;c.dirty=true;assert(rpmh_flush(&c)==-EBUSY);assert(!calls&&c.dirty&&!held);
 puts("PASS RPMh: failure at every message in three batches stops later writes, keeps dirty, prevents wakeup commit; retry invalidates partial TCS and restores all votes; clean/busy paths preserved");
}
