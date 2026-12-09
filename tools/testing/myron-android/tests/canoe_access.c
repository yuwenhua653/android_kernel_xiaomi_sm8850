/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#define __maybe_unused
#define BIT(i) (1u << (i))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define max(a,b) ((a) > (b) ? (a) : (b))
#define pr_err_ratelimited(...) ((void)0)
#define CANOE_NUM_RAILS 3
struct vote { unsigned int rails, level; };
static struct vote votes[2];
static struct {
	const char *names[3];
	unsigned int handoff_rail[3], handoff_level;
	struct vote *votes;
	size_t nvotes;
} canoe_supplies = { .names = { "mm", "mx", "mxc" }, .handoff_level = 256,
	.votes = votes, .nvotes = 2 };
static bool canoe_handoff;
static unsigned int canoe_access_level, levels[3];
static int canoe_vdd_lock, fail_rail = -1;
static void mutex_lock(int *p) { assert(!(*p)++); }
static void mutex_unlock(int *p) { assert((*p)-- == 1); }
static int canoe_set_rail(unsigned int id, unsigned int level)
{
	assert(canoe_vdd_lock);
	if (fail_rail == (int)id) { fail_rail = -1; return -EIO; }
	levels[id] = level;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	assert(!canoe_set_access_level(16));
	assert(levels[0] == 16 && levels[1] == 16 && levels[2] == 16);
	votes[0] = (struct vote){ BIT(0) | BIT(2), 192 };
	assert(!canoe_set_access_level(16));
	assert(levels[0] == 192 && levels[1] == 16 && levels[2] == 192);
	assert(!canoe_set_access_level(0));
	assert(levels[0] == 192 && !levels[1] && levels[2] == 192);
	votes[0].level = 0;
	assert(!canoe_set_access_level(0));
	fail_rail = 1;
	assert(canoe_set_access_level(16) == -EIO && !canoe_access_level);
	assert(!levels[0] && !levels[1] && !levels[2]);
	assert(!canoe_set_access_level(16));
	fail_rail = 2;
	assert(canoe_set_access_level(0) == -EIO && canoe_access_level == 16);
	assert(levels[0] == 16 && levels[1] == 16 && levels[2] == 16);
	canoe_handoff = true;
	assert(!canoe_set_access_level(0));
	assert(levels[0] == 256 && levels[1] == 256 && levels[2] == 256);
	canoe_handoff = false;
	assert(!canoe_set_access_level(0));
	assert(!levels[0] && !levels[1] && !levels[2] && !canoe_vdd_lock);
	puts("PASS runtime rail floor aggregates functional/handoff votes and restores partial failures");
}
