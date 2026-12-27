// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <errno.h>
typedef uint64_t u64;
#define MR_FRESH_MS 15000U
#define MR_NOTIFY_MS 1000U
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
struct work_struct {int unused;};
struct delayed_work {struct work_struct work;unsigned int queued;};
#define to_delayed_work(p) container_of(p,struct delayed_work,work)
#define spin_lock_irqsave(l,f) do {(void)(l);(f)=0;} while(0)
#define spin_unlock_irqrestore(l,f) do {(void)(l);(void)(f);} while(0)
#define msecs_to_jiffies(t) (t)
#define WRITE_ONCE(x, v) ((x) = (v))
enum { POWER_SUPPLY_TYPE_USB = 4, POWER_SUPPLY_TYPE_USB_PD = 9 };
struct mr_device {
	struct { int type; } supply_desc;
	int lock;struct delayed_work notify_work;
	bool notify_ready,notify_pending,stopping,finished,link_up;
	struct {bool valid;u64 expires_ms;} supply;
	void *psy;
};
static int freezable_queue;
static void *system_freezable_wq=&freezable_queue;
static u64 now_ms;
static unsigned int events,extra_stops;
static u64 mr_now_ms(void) {return now_ms;}
static void mr_extra_stop(struct mr_device *m,int e) {(void)m;assert(e==-ENODATA || e==-ESHUTDOWN);extra_stops++;}
static void mod_delayed_work(void *q,struct delayed_work *w,unsigned long t)
{assert(q==system_freezable_wq && t==0);w->queued++;}
static void queue_delayed_work(void *q,struct delayed_work *w,unsigned long t)
{assert(q==system_freezable_wq && t==MR_NOTIFY_MS);w->queued++;}
static void power_supply_changed(void *psy) {assert(psy);events++;}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct mr_device m={.notify_ready=true,.notify_pending=true,.link_up=true,.psy=&m};
	m.supply_desc.type = POWER_SUPPLY_TYPE_USB_PD;
	m.supply.valid = true;
	m.supply.expires_ms = 20000;
	now_ms = 6000;
	assert(mr_supply_fresh(&m,now_ms));
	mr_queue_notify(&m);assert(m.notify_work.queued==1);
	/* BOOTTIME advances across suspend even when freezable workers don't run. */
	now_ms=60000;
	assert(!mr_supply_fresh(&m,now_ms));
	mr_notify_work(&m.notify_work.work);
	assert(m.supply_desc.type == POWER_SUPPLY_TYPE_USB);
	assert(!m.supply.valid && !m.notify_pending && events==1 && extra_stops==1);
	assert(m.notify_work.queued==2); /* expiry watchdog rearmed on the same queue */
	m.stopping=true;m.notify_pending=true;
	mr_queue_notify(&m);assert(m.notify_work.queued==2);
	mr_notify_work(&m.notify_work.work);assert(m.notify_work.queued==2);
	m.stopping=false;m.finished=true;
	mr_notify_work(&m.notify_work.work);assert(m.notify_work.queued==2);
	puts("PASS charge freeze: callback/watchdog use freezable queue, BOOTTIME rejects pre-suspend samples, stop prevents rearm");
}
