// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
struct device { bool sync; void *of_node; };
static struct { bool sync_gdscs; } canoe_supplies;
static unsigned int pd_calls;
static void *provider;
#define dev_info(...) ((void)0)
struct clk_core;
struct hlist_head { struct clk_core *first; };
struct clk_core {
	struct device *dev;
	bool need_sync, boot_enabled, orphan;
	unsigned int flags, refs;
	struct hlist_head children;
	struct clk_core *next;
};
#define CLK_DONT_HOLD_STATE 1
#define hlist_for_each_entry(pos,head,field) for(pos=(head)->first;pos;pos=pos->next)
#define lockdep_assert_held(x) ((void)0)
#define dev_err(dev, ...) ((void)(dev))
static struct hlist_head clk_root_list, clk_orphan_list;
static bool canoe_handoff, rail_locked;
static unsigned int sync_calls, apply_calls;
#define mutex_lock(x) do { assert(!rail_locked); rail_locked=true; } while (0)
#define mutex_unlock(x) do { assert(rail_locked); rail_locked=false; } while (0)
static int dev_has_sync_state(struct device *d) { return d && d->sync; }
static int clk_core_prepare_enable(struct clk_core *c) { c->refs++; return 0; }
static void clk_core_disable_unprepare(struct clk_core *c)
{
	/* unprepare can recurse into rail voting: no voltage lock may be held. */
	assert(!rail_locked && canoe_handoff && c->refs);
	c->refs--;
}
static void clk_prepare_lock(void) { sync_calls++; }
static void clk_prepare_unlock(void) {}
static void of_genpd_sync_state(void *np)
{
	assert(np && np == provider && sync_calls == 1 && !pd_calls);
	assert(!rail_locked && canoe_handoff && !apply_calls);
	pd_calls++;
}
static int canoe_apply_votes(void)
{
	assert(rail_locked && !canoe_handoff && sync_calls == 1);
	assert(pd_calls == canoe_supplies.sync_gdscs);
	apply_calls++;
	return 0;
}
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
static void exercise(void (*callback)(struct device *))
{
	struct device target={true, &target}, other={true, &other};
	struct clk_core other_clock={.dev=&other,.boot_enabled=true,.refs=1};
	struct clk_core live={.dev=&target,.boot_enabled=true,.refs=2,.next=&other_clock};
	struct clk_core idle={.dev=&target,.boot_enabled=true,.next=&live};
	struct clk_core off={.dev=&target,.next=&idle};
	struct clk_core nohold={.dev=&target,.boot_enabled=true,.flags=CLK_DONT_HOLD_STATE,.next=&off};
	struct clk_core orphan={.dev=&target,.boot_enabled=true,.orphan=true};
	clk_root_list.first=&nohold;
	clk_orphan_list.first=&orphan;
	for (struct clk_core *c=clk_root_list.first;c;c=c->next)
		clk_core_hold_state(c);
	clk_core_hold_state(&orphan);
	assert(idle.refs==1 && live.refs==3 && other_clock.refs==2);
	assert(!nohold.refs && !off.refs && !orphan.refs);
	canoe_handoff=true;
	provider = target.of_node;
	canoe_supplies.sync_gdscs = callback == gcc_canoe_sync_state ||
				    callback == disp_cc_canoe_sync_state;
	sync_calls=apply_calls=pd_calls=0;
	callback(&target);
	assert(!canoe_handoff && !rail_locked && sync_calls==1 && apply_calls==1);
	assert(!idle.refs && live.refs==2 && other_clock.refs==2);
	assert(!nohold.refs && !off.refs && !orphan.refs);
}
int main(void)
{
	exercise(canoe_release_handoff); /* CAMCC and CAMBIST direct callbacks */
	exercise(gcc_canoe_sync_state);
	exercise(disp_cc_canoe_sync_state);
	exercise(gpu_cc_canoe_sync_state);
	puts("PASS clock handoff: provider-scoped GDSC sync, one CCF release, idle gate off, live/foreign/orphan refs preserved, voltage floor and lock ordering");
}
