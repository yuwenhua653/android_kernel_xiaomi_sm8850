// SPDX-License-Identifier: GPL-2.0-only
/* Host exercise of the production MHI/CESTA handoff with injected races. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>

enum mhi_state { MHI_STATE_RESET, MHI_STATE_M0, MHI_STATE_M2,
		 MHI_STATE_M3, MHI_STATE_M3_FAST };
enum mhi_ee_type { MHI_EE_AMSS, MHI_EE_RDDM, MHI_EE_MAX };
enum { MHI_PM_M0 = 1, MHI_PM_M2, MHI_PM_M3_ENTER, MHI_PM_M3, MHI_PM_SYS_ERR_DETECT };
enum { MHI_CB_LPM_ENTER, MHI_CB_LPM_EXIT, MHI_CB_EE_RDDM, MHI_ER_CTRL };
struct mhi_ctxt { enum mhi_state drv_saved_state; };
struct mhi_event { int task, data_type; bool offload_ev, cl_manage; };
struct mhi_controller {
	struct mhi_event *mhi_event;
	struct mhi_ctxt *mhi_ctxt;
	int total_ev_rings, pm_state, pm_lock, dev_wake, pending_pkts, state_event;
	enum mhi_state dev_state;
	enum mhi_ee_type ee;
	bool rddm_image;
	void (*wake_get)(struct mhi_controller *, bool);
	void (*wake_put)(struct mhi_controller *, bool);
	void (*status_cb)(struct mhi_controller *, int);
};
static struct mhi_controller c;
static struct mhi_event ring;
static struct mhi_ctxt ctx;
static int entered, exited, events, votes, m0, crash, reads, fail_at, inject;
static enum mhi_ee_type hw_ee;
static bool link;
#define MHI_IN_MISSION_MODE(x) ((x) == MHI_EE_AMSS)
#define MHI_PM_IN_ERROR_STATE(x) ((x) >= MHI_PM_SYS_ERR_DETECT)
#define READ_ONCE(x) (x)
#define lockdep_assert_held(p) ((void)0)
#define atomic_read(p) (*(p))
#define mb() assert(!c.pm_lock)
#define wait_event_timeout(ev, cond, timeout) do { if (!(cond)) { \
	assert(!ring.task && !c.pm_lock); if (inject == 1) c.pending_pkts++; \
	if (inject == 2) { c.dev_wake++; } if (inject == 3) c.pm_state = MHI_PM_SYS_ERR_DETECT; \
} } while (0)
#define wake_up_all(p) assert(!c.pm_lock)
#define write_lock_irq(p) do { assert(ring.task && !*(p)); *(p) = 1; } while (0)
#define write_unlock_irq(p) do { assert(*(p)); *(p) = 0; } while (0)
#define read_lock_bh write_lock_irq
#define read_unlock_bh write_unlock_irq
static void tasklet_disable(int *t) { assert(!*t && !c.pm_lock); ++*t; }
static void tasklet_enable(int *t) { assert(*t == 1 && !c.pm_lock); --*t; }
static void mhi_irq_handler(int irq, struct mhi_event *ev)
{
	assert(!ev->task && !c.pm_lock); events++;
}
static int mhi_tryset_pm_state(struct mhi_controller *p, int s)
{
	assert(p->pm_lock && ring.task);
	if (s == fail_at) return p->pm_state;
	assert((p->pm_state == MHI_PM_M2 && s == MHI_PM_M0) ||
	       (p->pm_state == MHI_PM_M0 && s == MHI_PM_M3_ENTER) ||
	       (p->pm_state == MHI_PM_M3_ENTER && s == MHI_PM_M3) ||
	       (p->pm_state == MHI_PM_M3 && s == MHI_PM_SYS_ERR_DETECT));
	return p->pm_state = s;
}
static void mhi_drv_notify(struct mhi_controller *p, int code)
{
	assert(!p->pm_lock && !ring.task);
	if (code == MHI_CB_LPM_ENTER) {
		assert(p->dev_state == MHI_STATE_M3_FAST && entered == exited);
		entered++;
	} else {
		assert(code == MHI_CB_LPM_EXIT && entered == exited + 1);
		exited++;
	}
}
static enum mhi_ee_type mhi_get_exec_env(struct mhi_controller *p)
{
	assert(link && ring.task && p->pm_lock);
	reads++;
	return hw_ee;
}
static void get(struct mhi_controller *p, bool force)
{
	assert(link && p->pm_lock && p->pm_state == MHI_PM_M2 && force);
	votes++;
}
static void put(struct mhi_controller *p, bool force)
{
	assert(link && votes == 1 && force); votes--;
}
static int mhi_pm_m0_transition(struct mhi_controller *p)
{
	assert(link && !p->pm_lock && ring.task && p->pm_state == MHI_PM_M0);
	m0++;
	return 0;
}
static void report(struct mhi_controller *p, int cb)
{
	assert(!ring.task && !p->pm_lock && cb == MHI_CB_EE_RDDM); crash++;
}
/* DRIVER FUNCTIONS */
static void init(bool m2)
{
	assert(!c.pm_lock && !ring.task && !votes);
	link = true; hw_ee = MHI_EE_AMSS;
	ring = (struct mhi_event){ .data_type = MHI_ER_CTRL };
	ctx = (struct mhi_ctxt){0};
	c = (struct mhi_controller){ .mhi_event = &ring, .mhi_ctxt = &ctx,
		.pm_state = m2 ? MHI_PM_M2 : MHI_PM_M0, .total_ev_rings = 2,
		.dev_state = m2 ? MHI_STATE_M2 : MHI_STATE_M0, .ee = hw_ee,
		.wake_get = get, .wake_put = put, .status_cb = report, .rddm_image = true };
	entered = exited = events = fail_at = inject = reads = m0 = crash = 0;
}
int main(void)
{
	for (int mode = 0; mode < 2; mode++) {
		init(mode);
		for (int i = 0; i < 100; ++i) {
			assert(!mhi_pm_drv_suspend(&c, 25));
			assert(c.pm_state == MHI_PM_M3 && c.dev_state == MHI_STATE_M3_FAST);
			assert(entered == i + 1 && exited == i && reads == i);
			/* Link handoff failed or sleep ended, restore exactly once. */
			assert(!mhi_pm_drv_resume(&c));
			assert(c.pm_state == (mode ? MHI_PM_M2 : MHI_PM_M0));
			assert(c.dev_state == (mode ? MHI_STATE_M2 : MHI_STATE_M0));
			assert(events == (i + 1) * 2 && exited == entered && !votes);
			assert(m0 == (mode ? 0 : i + 1));
			assert(mhi_pm_drv_resume(&c) == -EINVAL && reads == i + 1);
		}
	}
	for (int i = 1; i <= 3; ++i) {
		init(false); inject = i;
		assert(mhi_pm_drv_suspend(&c, 25) == (i == 3 ? -EIO : -EBUSY));
		assert(!entered && !reads && !ctx.drv_saved_state);
	}
	for (int i = MHI_PM_M0; i <= MHI_PM_M3; ++i) {
		if (i == MHI_PM_M2) continue;
		init(true); fail_at = i;
		assert(mhi_pm_drv_suspend(&c, 25) == -EIO);
		assert(!entered && !ctx.drv_saved_state && c.pm_state == MHI_PM_M2);
		fail_at = 0; assert(!mhi_pm_drv_suspend(&c, 25)); assert(!mhi_pm_drv_resume(&c));
	}
	init(true); ring.offload_ev = true;
	assert(mhi_pm_drv_suspend(&c, 25) == -EINVAL);
	init(true); c.dev_wake = 1;
	assert(mhi_pm_drv_suspend(&c, 25) == -EBUSY);
	init(true); c.dev_state = MHI_STATE_M0;
	assert(mhi_pm_drv_suspend(&c, 25) == -EBUSY);
	init(true); c.dev_state = MHI_STATE_M3; c.pm_state = MHI_PM_M3;
	link = false; assert(mhi_pm_drv_resume(&c) == -EINVAL && !reads);
	init(true); assert(!mhi_pm_drv_suspend(&c, 25)); link = false;
	assert(mhi_pm_drv_suspend(&c, 25) == -EBUSY && entered == 1);
	link = true; hw_ee = MHI_EE_MAX;
	assert(mhi_pm_drv_resume(&c) == -EIO && !exited && ctx.drv_saved_state == MHI_STATE_M2);
	hw_ee = MHI_EE_AMSS; assert(!mhi_pm_drv_resume(&c) && exited == 1);
	init(false); assert(!mhi_pm_drv_suspend(&c, 25)); hw_ee = MHI_EE_RDDM;
	assert(mhi_pm_drv_resume(&c) == -EIO && crash == 1 && !exited && !m0);
	assert(mhi_pm_drv_resume(&c) == -EIO && crash == 1 && reads == 1);
	assert(!ring.task && !c.pm_lock);
	puts("PASS MHI DRV: M0/M2 200 cycles, active votes, races, failed handoff, M3 isolation, retry and RDDM");
}
