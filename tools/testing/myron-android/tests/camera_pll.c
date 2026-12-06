/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define EPROBE_DEFER 517
#define GENMASK(h, l) (((1u << ((h) - (l) + 1)) - 1) << (l))
#define FIELD_GET(m, v) (((v) & (m)) >> __builtin_ctz(m))
#define max_t(type, a, b) ((type)(a) > (type)(b) ? (type)(a) : (type)(b))
#define container_of(p, type, member) \
	((type *)((char *)(p) - offsetof(type, member)))
#define pr_warn_ratelimited(...) ((void)0)
#define PLL_OFF_L_VAL 1

struct clk_hw {
	unsigned long hz;
};
struct clk_alpha_pll {
	unsigned int offset;
	unsigned char regs[2];
	struct {
		struct clk_hw hw;
		int *regmap;
	} clkr;
};
struct canoe_vdd_clock {
	unsigned int level;
};

static struct clk_alpha_pll cam_cc_pll0, pll1;
static struct clk_hw xo = { 19200000 }, *parent = &xo;
static struct canoe_vdd_clock voltage;
static int read_error, pll_error, peak_error, peak, enabled, calibrated;
static unsigned long rated_hz;
static struct clk_hw *clk_hw_get_parent(struct clk_hw *hw)
{
	return parent;
}
static unsigned long clk_hw_get_rate(struct clk_hw *hw)
{
	return hw->hz;
}
static struct canoe_vdd_clock *canoe_clock_vote(struct clk_hw *hw)
{
	return &voltage;
}
static int regmap_read(int *map, unsigned int reg, u32 *value)
{
	assert(reg == 4 || reg == 0x1004);
	*value = 0xab44003e;
	return read_error;
}
static int canoe_rate_level(struct canoe_vdd_clock *vote, unsigned long hz)
{
	rated_hz = hz;
	return 4;
}
static int canoe_set_vote(struct canoe_vdd_clock *vote, unsigned int level)
{
	if (level == 4 && peak_error)
		return peak_error;
	vote->level = level;
	if (level > peak)
		peak = level;
	return 0;
}
static int pll_prepare(struct clk_hw *hw)
{
	assert(voltage.level >= 4);
	calibrated++;
	return pll_error;
}
static int pll_enable(struct clk_hw *hw)
{
	assert(voltage.level >= 4);
	enabled++;
	return pll_error;
}
static const struct {
	int (*enable)(struct clk_hw *hw);
	int (*prepare)(struct clk_hw *hw);
} clk_alpha_pll_reset_lucid_evo_ops = { pll_enable, pll_prepare };

/* DRIVER FUNCTIONS */
int main(void)
{
	cam_cc_pll0.regs[1] = pll1.regs[1] = 4;
	pll1.offset = 0x1000;
	voltage.level = 2;
	assert(!cam_pll_prepare(&cam_cc_pll0.clkr.hw));
	assert(rated_hz == 68ul * 19200000 && peak == 4 && voltage.level == 2);
	assert(enabled == 1 && !calibrated);
	voltage.level = 5;
	assert(!cam_pll_prepare(&pll1.clkr.hw) && calibrated == 1 &&
	       voltage.level == 5);
	pll_error = -ETIMEDOUT;
	voltage.level = 2;
	assert(cam_pll_prepare(&pll1.clkr.hw) == -ETIMEDOUT &&
	       voltage.level == 2);
	peak_error = -EBUSY;
	assert(cam_pll_prepare(&pll1.clkr.hw) == -EBUSY && calibrated == 2);
	read_error = -EIO;
	assert(cam_pll_prepare(&pll1.clkr.hw) == -EIO && voltage.level == 2);
	parent = NULL;
	assert(cam_pll_prepare(&pll1.clkr.hw) == -EPROBE_DEFER);
	puts("PASS camera PLL0 stays enabled in prepare, calibration corner and failure rollback");
}
