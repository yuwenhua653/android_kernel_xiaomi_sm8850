/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
typedef uint32_t u32;
typedef int irqreturn_t;
#define BIT(x) (1U << (x))
#define IS_ENABLED(x) 0
#define IRQ_HANDLED 1
#define IRQ_CLEAR_BIT 1
#define BW_VOTE_RESP_REQ BIT(31)
#define BW_PT_VOTE_TRIGGER 1
#define CRM_TIMEOUT_MS 5000
#define MAX_VCD_TYPE 3
enum { PERF_OL_VCD, BW_VOTE_VCD, BW_PT_VOTE_VCD };
enum { CRM_ACTIVE_STATE, CRM_SLEEP_STATE, CRM_WAKE_STATE };
enum { PWR_ST0, PWR_ST1, PWR_ST2, IRQ_STATUS, IRQ_CLEAR, CRMB_PT_TRIGGER, IRQ_ENABLE };
struct mutex { int held; };
struct completion { int done; };
struct crm_cmd { u32 resource_idx; union { u32 hw, sw; } pwr_state; u32 data; bool wait; };
struct crm_sw_votes { struct crm_cmd cmd; struct completion compl; bool in_progress; struct mutex submit_lock; };
struct crm_vcd { struct crm_sw_votes *sw_votes; int num_resources; };
struct crm_drv { bool initialized; int irq, lock; const char *name; struct crm_vcd vcd[3]; };
struct crm_desc { u32 crm_capability; };
struct crm_drv_top { int num_sw_drvs; struct crm_drv *sw_drvs; struct crm_desc *desc; void *dev; };
static unsigned statuses[3][2], writes, dumps;
static u32 last_data;
static int ack;
static struct crm_drv_top *top;
static irqreturn_t crm_vote_complete_irq(int irq, void *p);
static void mutex_lock(struct mutex *m) { assert(!m->held); m->held=1; }
static void mutex_unlock(struct mutex *m) { assert(m->held); m->held=0; }
#define spin_lock(l) assert(!(*(l))++)
#define spin_unlock(l) assert((*(l))-- == 1)
#define spin_lock_irqsave(l,f) do { (f)=0; spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l,f) do { (void)(f); spin_unlock(l); } while (0)
#define WARN_ON(x) assert(!(x))
#define trace_crm_irq(...) ((void)0)
#define trace_crm_write_vcd_votes(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
#define udelay(x) ((void)0)
static void init_completion(struct completion *c) { c->done=0; }
static void complete(struct completion *c) { c->done=1; }
static u32 crm_get_pwr_state(struct crm_drv *d, const struct crm_cmd *c) { return c->pwr_state.sw; }
static u32 read_crm_reg(struct crm_drv *d, int reg, int ch, int vcd, int idx)
{ assert(d->lock && d->initialized && (reg==IRQ_STATUS || reg==IRQ_ENABLE));
  return reg==IRQ_ENABLE ? 1 : d->irq == 17 ? statuses[vcd][idx] : 0; }
static void write_crm_reg(struct crm_drv *d, int reg, int ch, int vcd, int idx, u32 data)
{
 assert(d->lock);
 if(reg==IRQ_CLEAR) { statuses[vcd][idx]=0; return; }
 if(reg==PWR_ST0) { writes++; last_data=data; if(ack) statuses[vcd][idx]=1; }
}
static int wait_for_completion_timeout(struct completion *c, int timeout)
{ assert(timeout==5000); if(ack) crm_vote_complete_irq(17,top); return c->done; }
static void _crm_dump_drv_regs(struct crm_drv *d, struct crm_drv_top *t) { dumps++; }
static void _crm_dump_regs(struct crm_drv_top *t) { dumps++; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct crm_sw_votes v[3][2]={0};
 struct crm_drv drv[3]={{.initialized=true,.irq=17},{.initialized=true,.irq=18},{.irq=17}};
 struct crm_desc desc={7};
 struct crm_drv_top t={3,drv,&desc,NULL}; top=&t;
 for(int i=0;i<3;i++) { drv[0].vcd[i].sw_votes=v[i];drv[0].vcd[i].num_resources=2; }
 struct crm_cmd c={.wait=true,.data=2};
 ack=1;
 assert(!crm_send_cmd(&t,drv,PERF_OL_VCD,&c,false));
 assert(writes==1 && !v[0][0].in_progress && !v[0][0].submit_lock.held);
 ack=0;
 assert(crm_send_cmd(&t,drv,PERF_OL_VCD,&c,false)==-ETIMEDOUT);
 assert(v[0][0].in_progress && !v[0][0].submit_lock.held && dumps==2);
 assert(crm_send_cmd(&t,drv,PERF_OL_VCD,&c,false)==-EBUSY && writes==2);
 statuses[0][0]=1;
 crm_vote_complete_irq(18,&t); /* wrong IRQ cannot consume the pending ACK */
 assert(v[0][0].in_progress && statuses[0][0]);
 crm_vote_complete_irq(17,&t);
 assert(!v[0][0].in_progress && !statuses[0][0]);
 ack=1;
 assert(!crm_send_cmd(&t,drv,PERF_OL_VCD,&c,false));
 c.wait=false;ack=0;
 assert(!crm_send_cmd(&t,drv,BW_VOTE_VCD,&c,false));
 assert(last_data & BW_VOTE_RESP_REQ);
 assert(crm_send_cmd(&t,drv,BW_VOTE_VCD,&c,false)==-EBUSY);
 statuses[1][0]=1;crm_vote_complete_irq(17,&t);
 assert(!v[1][0].in_progress);
 c.wait=true;c.pwr_state.sw=CRM_SLEEP_STATE;
 assert(!crm_send_cmd(&t,drv,PERF_OL_VCD,&c,false));
 puts("PASS CRM active ACK, timeout without panic, pending-slot exclusion, late ACK, IRQ ownership and asynchronous retirement");
}
