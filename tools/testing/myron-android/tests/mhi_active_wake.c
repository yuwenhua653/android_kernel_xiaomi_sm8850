// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the active bus wake path with a simulated M0 control event. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
typedef unsigned int u32;
enum { MHI_PM_DISABLE, MHI_PM_POR, MHI_PM_M0, MHI_PM_M2, MHI_PM_M3_ENTER,
	MHI_PM_M3, MHI_PM_M3_EXIT, MHI_PM_FW_DL_ERR };
enum { MHI_STATE_M0, MHI_STATE_M2, MHI_STATE_M3_FAST };
struct mhi_controller {
	int pm_lock, wlock, votes, gets, ee, dev_state;
	u32 pm_state;
	void (*wake_get)(struct mhi_controller *, bool);
	void (*wake_put)(struct mhi_controller *, bool);
};
struct mhi_device { struct mhi_controller *mhi_cntrl; int dev_wake; };
static struct mhi_controller ctrl;
static struct mhi_device dev = { &ctrl, 0 };
static int scenario, polls;
static bool no_access;
#define MHI_PM_IN_ERROR_STATE(x) ((x) >= MHI_PM_FW_DL_ERR)
#define MHI_IN_MISSION_MODE(x) ((x) == 1)
#define MHI_PM_IN_SUSPEND_STATE(x) ((x) == MHI_PM_M3)
#define mhi_trigger_resume(c) assert(0)
#define READ_ONCE(x) (x)
#define read_lock_bh(l) do { assert(!*(l)); ++*(l); } while (0)
#define read_unlock_bh(l) do { assert(*(l) == 1); --*(l); } while (0)
#define read_lock_irqsave(l, f) do { (f) = 42; read_lock_bh(l); } while (0)
#define read_unlock_irqrestore(l, f) do { assert((f) == 42); read_unlock_bh(l); } while (0)
#define spin_lock_irqsave read_lock_irqsave
#define spin_unlock_irqrestore read_unlock_irqrestore
static void event(void)
{
	assert(!ctrl.pm_lock && !ctrl.wlock && ctrl.votes > 0);
	polls++;
	switch (scenario) {
	case 1: ctrl.pm_state = MHI_PM_M0; ctrl.dev_state = MHI_STATE_M0; break;
	case 2: ctrl.pm_state = MHI_PM_FW_DL_ERR; break;
	case 3: ctrl.pm_state = MHI_PM_M0; ctrl.ee = 0; break;
	case 4: ctrl.pm_state = MHI_PM_M0; break;
	}
}
#define read_poll_timeout_atomic(op, val, cond, delay, budget, before, arg) ({ \
	int left = (budget); assert((delay) && !(before)); \
	for (;;) { (val) = op(arg); if ((cond) || left <= 0) break; \
		event(); left -= (delay); } (cond) ? 0 : -ETIMEDOUT; })
static void get(struct mhi_controller *c, bool force)
{
	assert(force && c->pm_lock && !c->wlock);
	assert(c->pm_state == MHI_PM_M0 || c->pm_state == MHI_PM_M2);
	c->votes++; c->gets++;
}
static void put(struct mhi_controller *c, bool force)
{
	assert(force == no_access && c->pm_lock && !c->wlock && c->votes > 0);
	c->votes--;
}
static int __mhi_device_get_sync(struct mhi_controller *c)
{
	c->votes++;
	return 0;
}
/* DRIVER FUNCTIONS */
static void reset(u32 state)
{
	assert(!ctrl.votes && !dev.dev_wake && !ctrl.pm_lock && !ctrl.wlock);
	ctrl = (struct mhi_controller){ .pm_state = state, .ee = 1,
		.dev_state = state == MHI_PM_M2 ? MHI_STATE_M2 : MHI_STATE_M0,
		.wake_get = get, .wake_put = put };
	polls = scenario = 0;
}
int main(void)
{
	for (int i = MHI_PM_DISABLE; i <= MHI_PM_FW_DL_ERR; ++i) {
		if (i == MHI_PM_M0 || i == MHI_PM_M2) continue;
		reset(i);
		assert(mhi_device_get_active_atomic(&dev, 100) ==
		       (i == MHI_PM_FW_DL_ERR ? -EIO : -EAGAIN));
		assert(!polls && !ctrl.gets);
	}
	reset(MHI_PM_M0);
	assert(mhi_device_get_active_atomic(&dev, 0) == -EINVAL);
	assert(mhi_device_get_active_atomic(&dev, -1) == -EINVAL);
	ctrl.dev_state = MHI_STATE_M3_FAST;
	assert(mhi_device_get_active_atomic(&dev, 100) == -EAGAIN);
	assert(!ctrl.gets);
	for (int i = 0; i < 2; ++i) {
		reset(i ? MHI_PM_M2 : MHI_PM_M0);
		scenario = 1;
		assert(!mhi_device_get_active_atomic(&dev, 100));
		assert(polls == i && dev.dev_wake == 1 && ctrl.votes == 1);
		assert(!mhi_device_get_sync(&dev));
		assert(!mhi_device_get_active_atomic(&dev, 100));
		assert(dev.dev_wake == 3 && ctrl.votes == 3);
		for (int j = 0; j < 3; ++j) mhi_device_put(&dev);
	}
	for (int i = 0; i < 5; i++) {
		if (i == 1) continue;
		reset(MHI_PM_M2);
		scenario = i;
		assert(mhi_device_get_active_atomic(&dev, 100) ==
		       (i == 0 ? -ETIMEDOUT : i == 4 ? -EAGAIN : -EIO));
		assert(ctrl.gets == 1 && polls == (i ? 1 : 10));
	}
	reset(MHI_PM_M0);
	assert(!mhi_device_get_active_atomic(&dev, 100));
	assert(!mhi_device_get_sync(&dev));
	no_access = true;
	assert(!mhi_device_put_no_access(&dev));
	assert(ctrl.votes == 1 && dev.dev_wake == 1);
	ctrl.pm_state = MHI_PM_FW_DL_ERR;
	assert(!mhi_device_put_no_access(&dev));
	assert(mhi_device_put_no_access(&dev) == -EINVAL);
	no_access = false;
	reset(MHI_PM_M0);
	puts("PASS MHI active wake: M0/M2, nested votes, timeout, recovery and M3 isolation");
}
