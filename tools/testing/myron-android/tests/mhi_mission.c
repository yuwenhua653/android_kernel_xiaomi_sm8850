// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
enum { MHI_STATE_RESET, MHI_STATE_READY, MHI_STATE_M0 };
enum { MHI_ER_CTRL, MHI_ER_DATA };
enum { EE_PBL, EE_SBL, EE_AMSS };
struct mhi_ring { void *db_addr; };
struct mhi_event {
	int data_type;
	bool hw_ring, offload_ev, cl_manage, pending;
	struct mhi_ring ring;
};
struct mhi_controller {
	void *mhi_ctxt;
	struct mhi_event *mhi_event;
	int total_ev_rings, dev_state, pm_state, pm_lock, ee, state_event;
	u32 ready_timeout_ms, timeout_ms;
	bool tme_supported_image;
};
#define READ_ONCE(x) (x)
#define MHI_EVENT_ACCESS_INVALID(s) ((s) != 1)
#define MHI_PM_IN_ERROR_STATE(s) ((s) == 2)
#define MHI_IN_MISSION_MODE(e) ((e) == EE_AMSS)
#define read_lock_bh(x) ((void)(x))
#define read_unlock_bh(x) ((void)(x))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define msecs_to_jiffies(x) ((unsigned long)(x))
#define time_after_eq(a,b) ((long)((a)-(b)) >= 0)
#define wait_event_timeout(wq, condition, delta) do { \
	if (!(condition)) jiffies += (delta); } while (0)
static unsigned long jiffies;
static int poll_calls, shutdowns, powerup_error;
static struct mhi_controller *active;
static int mhi_async_power_up(struct mhi_controller *c) { return powerup_error; }
static void mhi_power_down(struct mhi_controller *c, bool graceful) { shutdowns++; }
static int mhi_irq_handler(int irq, struct mhi_event *e)
{
	assert(e->data_type == MHI_ER_CTRL && !e->cl_manage &&
	       !e->offload_ev && !e->hw_ring && e->ring.db_addr);
	poll_calls++;
	if (e->pending) {
		active->ee = EE_AMSS;
		e->pending = false;
	}
	return 0;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct mhi_event rings[5] = {
		{ .data_type=MHI_ER_CTRL, .ring={ (void *)1 } },
		{ .data_type=MHI_ER_DATA, .ring={ (void *)1 } },
		{ .data_type=MHI_ER_CTRL, .hw_ring=true, .ring={ (void *)1 } },
		{ .data_type=MHI_ER_CTRL, .offload_ev=true, .ring={ (void *)1 } },
		{ .data_type=MHI_ER_CTRL, .cl_manage=true, .ring={ (void *)1 } },
	};
	struct mhi_controller c = {
		.mhi_ctxt = &rings, .mhi_event = rings, .total_ev_rings = 5,
		.dev_state = MHI_STATE_RESET, .pm_state = 1, .ee = EE_PBL,
		.ready_timeout_ms = 60, .tme_supported_image = true,
	};
	active = &c;
	mhi_poll_boot_ctrl_events(&c);
	assert(!poll_calls);
	c.dev_state = MHI_STATE_READY;
	rings[0].pending = true;
	assert(!mhi_sync_power_up(&c));
	assert(c.ee == EE_AMSS && poll_calls == 1 && !shutdowns);
	c.ee = EE_SBL; jiffies = 0;
	assert(mhi_sync_power_up(&c) == -ETIMEDOUT);
	assert(c.ee == EE_SBL && jiffies == 60 && shutdowns == 1);
	c.pm_state = 2;
	assert(mhi_sync_power_up(&c) == -EIO && shutdowns == 2);
	c.pm_state = 1; c.tme_supported_image = false; jiffies = 0;
	poll_calls = 0;
	assert(mhi_sync_power_up(&c) == -ETIMEDOUT && !poll_calls);
	puts("PASS MHI boot fallback processes only pending software control events and never invents mission mode");
	return 0;
}
