// SPDX-License-Identifier: GPL-2.0-only
/* Host fixture for read-only PMIC transport state changes. */
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#define U32_MAX UINT32_MAX
#define MR_REPORT_INTERVAL_MS 2000U
#define MR_NOTIFY_MS 1000U
#define msecs_to_jiffies(ms) (ms)
enum pmic_glink_state { PMIC_GLINK_STATE_DOWN, PMIC_GLINK_STATE_UP };
#define spin_lock_irqsave(lock, flags) do { (flags) = 1; } while (0)
#define spin_unlock_irqrestore(lock, flags) assert((flags) == 1)
#define WRITE_ONCE(x, v) ((x) = (v))
enum { POWER_SUPPLY_TYPE_USB = 4, POWER_SUPPLY_TYPE_USB_PD = 9 };
struct mr_device {
	struct { int type; } supply_desc;
	bool reporting, stopping, finished, link_up, initial_link_assumed;
	bool notify_ready, pending, active, notify_pending;
	uint32_t stop_reason, generation, next_seq, requests_sent, consecutive_timeouts;
	uint64_t run_end_ms;
	int pending_error;
	unsigned int work, notify_work, ack;
	struct { bool valid; } supply;
};
static int system_freezable_wq;
static void queue_delayed_work(int wq, unsigned int *w, unsigned ms)
{
	assert(wq == system_freezable_wq);
	assert(ms == MR_REPORT_INTERVAL_MS || ms == MR_NOTIFY_MS);
	++*w;
}
static void mr_extra_stop(struct mr_device *m, int err) { assert(err == -ESTALE || err == -ENODATA); }
static void complete(unsigned int *c) { ++*c; }
static void mr_queue_notify(struct mr_device *m) { assert(!m->supply.valid); }
/* DRIVER FUNCTIONS */
static struct mr_device timed_out(void)
{
	return (struct mr_device){.reporting=true, .notify_ready=true, .finished=true,
		.stop_reason=2, .link_up=true, .generation=1, .run_end_ms=7, .next_seq=90,
		.requests_sent=88, .consecutive_timeouts=3};
}
static void cycle(struct mr_device *m)
{
	mr_state(m, PMIC_GLINK_STATE_DOWN);
	assert(!m->work && !m->notify_work);
	mr_state(m, PMIC_GLINK_STATE_UP);
}
int main(void)
{
	struct mr_device m = timed_out();
	mr_state(&m, PMIC_GLINK_STATE_UP);
	assert(!m.work && !m.notify_work && m.finished);
	m.supply_desc.type = POWER_SUPPLY_TYPE_USB_PD;
	m.supply.valid = true;
	cycle(&m);
	assert(m.supply_desc.type == POWER_SUPPLY_TYPE_USB);
	assert(m.work == 1 && m.notify_work == 1 && !m.finished && !m.supply.valid);
	assert(!m.stop_reason && !m.run_end_ms && !m.consecutive_timeouts);
	assert(m.next_seq == 90 && m.requests_sent == 88 && m.generation == 4);
	mr_state(&m, PMIC_GLINK_STATE_UP);
	assert(m.work == 1 && m.notify_work == 1);
	for (int i = 0; i < 10; ++i) {
		m = timed_out();
		switch (i) {
		case 0: m.stopping=true; break;
		case 1: m.reporting=false; break;
		case 2: m.notify_ready=false; break;
		case 3: m.stop_reason=1; break;
		case 4: m.stop_reason=3; break;
		case 5: m.stop_reason=4; break;
		case 6: m.generation=U32_MAX-1; break;
		case 7: m.next_seq=U32_MAX; break;
		case 8: m.requests_sent=U32_MAX; break;
		case 9: m.finished=false; m.pending=true; m.active=true; break;
		}
		cycle(&m);
		assert(!m.work && !m.notify_work);
		if (i == 9) assert(!m.pending && m.ack == 1 && m.pending_error == -ENOTCONN);
	}
	puts("PASS read-only USB reporting can recover on a real link cycle after timeouts");
	return 0;
}
