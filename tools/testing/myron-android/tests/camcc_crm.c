/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define EPROBE_DEFER 517
#define GENMASK(h, l) (((1u << ((h) - (l) + 1)) - 1) << (l))
#define FIELD_GET(m, v) (((v) & (m)) >> __builtin_ctz(m))
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define CRM_ACTIVE_STATE 0
#define CRM_WAKE_STATE 2
#define CRM_SW_DRV 1
#define pr_err_ratelimited(...) ((void)0)
struct device {
	int active;
};
struct clk_hw {
	int unused;
};
struct clk_rcg2 {
	struct {
		struct clk_hw hw;
	} clkr;
	struct {
		u32 cfg;
	} parent_map[2];
};
struct cam_crm_clock {
	struct clk_rcg2 *rcg;
	unsigned vcd;
	unsigned long rate;
};
static int cam_crmc[8], pm_err, reg_err, missing;
static struct device dev;
static struct clk_hw parent;
static struct device *clk_hw_get_dev(struct clk_hw *hw)
{
	return &dev;
}
static int pm_runtime_resume_and_get(struct device *d)
{
	if (pm_err)
		return pm_err;
	d->active++;
	return 0;
}
static void pm_runtime_put(struct device *d)
{
	assert(d->active-- == 1);
}
static unsigned clk_hw_get_num_parents(struct clk_hw *hw)
{
	return 2;
}
static struct clk_hw *clk_hw_get_parent_by_index(struct clk_hw *hw, unsigned i)
{
	return missing ? NULL : &parent;
}
static int regmap_read(int *r, unsigned off, u32 *v)
{
	assert(dev.active);
	unsigned pos = off - 6 * 0x210 - 0x150;
	if (reg_err)
		return reg_err;
	*v = pos % 0x18 ? (pos / 0x18 > 3 ? 3 : pos / 0x18) : r[pos / 0x18];
	return 0;
}
static unsigned long cam_lut_parent(struct clk_hw *p, u32 pll)
{
	assert(p == &parent);
	return pll * 100000000ul;
}
static unsigned long rates[8];
static int states[8], n, bad = -1;
static int cam_vote(struct cam_crm_clock *c, int type, int id, int state,
		    unsigned long rate)
{
	assert(type == CRM_SW_DRV && !id);
	states[n] = state;
	rates[n++] = rate;
	return state == bad && rate == 300 ? -EIO : 0;
}
enum crm_drv_type { SW = CRM_SW_DRV, HW = 2 };
struct clk {
	struct clk_hw *hw;
};
#define IS_ERR_OR_NULL(p) (!(p))
static struct cam_crm_clock *test_clock;
static struct clk_hw *__clk_get_hw(struct clk *clk)
{
	return clk->hw;
}
static struct cam_crm_clock *cam_crm_clock(struct clk_hw *hw)
{
	return test_clock;
}
static unsigned long avg, peak;
static int cam_vote_bw(enum crm_drv_type t, u32 client, u32 node, u32 state,
		       unsigned long ab, unsigned long ib)
{
	assert(!node && client == 1 && state == 4);
	avg = ab;
	peak = ib;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct clk_rcg2 rcg = { .parent_map = { { 0 }, { 1 } } };
	struct cam_crm_clock c = { &rcg, 6 };
	unsigned long rate = 123;
	assert(cam_crm_level(&c, 0, &rate) == 0 && !rate && !dev.active);
	assert(cam_crm_level(&c, 100000001, &rate) == 2 && rate == 200000000 &&
	       !dev.active);
	assert(cam_crm_level(&c, ULONG_MAX, &rate) == 3 && rate == 300000000);
	cam_crmc[2] = 0x700;
	assert(cam_crm_level(&c, ULONG_MAX, &rate) == -EINVAL && !dev.active);
	cam_crmc[2] = 0;
	missing = 1;
	assert(cam_crm_level(&c, 1, &rate) == -EPROBE_DEFER && !dev.active);
	missing = 0;
	pm_err = -EAGAIN;
	assert(cam_crm_level(&c, 1, &rate) == -EAGAIN && !dev.active);
	pm_err = 0;
	reg_err = -EIO;
	assert(cam_crm_level(&c, 1, &rate) == -EIO && !dev.active);
	assert(!cam_sw_vote(&c, 300, 100) && n == 3);
	n = 0;
	bad = 2;
	assert(cam_sw_vote(&c, 300, 100) == -EIO && n == 5);
	assert(states[3] == 1 && rates[3] == 100 && !states[4] &&
	       rates[4] == 100);
	struct clk clk = { .hw = &rcg.clkr.hw };
	test_clock = &c;
	c.vcd = 8;
	assert(!qcom_clk_crm_set_rate(&clk, SW, 1, 4, 500000000) &&
	       avg == 500000000 && !peak);
	assert(!qcom_clk_crm_set_rate(&clk, HW, 1, 4, 200000000) &&
	       avg == 200000000 && !peak);
	n = 0;
	bad = -1;
	assert(!cam_prepare(clk.hw) && !c.rate && !rates[0] && !rates[1] &&
	       !rates[2]);
	c.vcd = 6;
	n = 0;
	assert(!cam_prepare(clk.hw) && c.rate == 19200000 &&
	       rates[2] == 19200000);
	puts("PASS CAMCC bandwidth votes, zero bandwidth on prepare, firmware LUT rounding, MMRM maximum corner, supplier errors, three-state vote rollback");
}
