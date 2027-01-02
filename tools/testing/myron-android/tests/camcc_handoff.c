// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
typedef uint8_t u8;
#define BIT(i) (1U << (i))
#define GENMASK(h, l) ((~0U >> (31 - (h))) & (~0U << (l)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
enum {
	PLL_OFF_OPMODE, PLL_OFF_L_VAL, PLL_OFF_ALPHA_VAL, PLL_OFF_USER_CTL,
	PLL_OFF_USER_CTL_U, PLL_OFF_CONFIG_CTL, PLL_OFF_CONFIG_CTL_U, PLL_OFF_CONFIG_CTL_U1
};
struct clk_alpha_pll { u32 offset; const u8 *regs; };
struct alpha_pll_config {
	u32 l, cal_l, alpha, config_ctl_val, config_ctl_hi_val, config_ctl_hi1_val;
	u32 user_ctl_val, user_ctl_hi_val;
};
struct reg_sequence { u32 reg, def; };
struct regmap { u32 base, words[12], ops, fail, writes; };
static int access_reg(struct regmap *m, u32 addr)
{
	assert(addr >= m->base && addr <= m->base + 0x28 && !(addr & 3));
	return ++m->ops == m->fail ? -EIO : 0;
}
static int regmap_read(struct regmap *m, u32 addr, u32 *val)
{
	if (access_reg(m, addr))
		return -EIO;
	*val = m->words[(addr - m->base) / 4];
	return 0;
}
static int regmap_update_bits(struct regmap *m, u32 addr, u32 mask, u32 val)
{
	u32 *word;
	if (access_reg(m, addr))
		return -EIO;
	word = &m->words[(addr - m->base) / 4];
	*word = (*word & ~mask) | (val & mask);
	m->writes++;
	return 0;
}
static int regmap_multi_reg_write(struct regmap *m, const struct reg_sequence *s, int n)
{
	for (int i = 0; i < n; ++i) {
		assert(s[i].reg >= m->base + 0x10);
		if (regmap_update_bits(m, s[i].reg, ~0U, s[i].def))
			return -EIO;
	}
	return 0;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	const u8 offs[] = { 4, 16, 20, 24, 28, 32, 36, 40 };
	const struct alpha_pll_config cfg = {
		0x25, 0, 0x8777, 0x25c400e7, 0x0a8062e0, 0xf51dea20, 0x408, 2
	};
	for (u32 n = 3; n <= 5; ++n) {
		struct clk_alpha_pll pll = { n << 12, offs };
		struct regmap m = { .base = pll.offset, .words = { 5, 0 } };

		assert(!cam_crm_pll_configure(&m, &pll, &cfg));
		assert(m.words[0] == 4 && !m.words[1] && m.writes == 9);
		assert(m.words[4] == 0x44440025 && m.words[5] == cfg.alpha);
		assert(m.words[6] == 0x40f && m.words[7] == 2);
		assert(m.words[8] == cfg.config_ctl_val && m.words[9] == cfg.config_ctl_hi_val);
		assert(m.words[10] == cfg.config_ctl_hi1_val);
		for (u32 i = 1; i <= m.ops; i++) {
			struct regmap broken = { .base = pll.offset, .fail = i };
			assert(cam_crm_pll_configure(&broken, &pll, &cfg) == -EIO);
			assert(broken.ops == i);
		}
		m = (struct regmap){ .base = pll.offset, .words = { 1, 1, [6] = 0x800 } };
		assert(!cam_crm_pll_configure(&m, &pll, &cfg) && m.writes == 1);
		assert(m.words[6] == 0x807 && m.words[0] == 1 && m.words[1] == 1);
		m = (struct regmap){ .base = pll.offset, .words = { [4] = 0x1234, [5] = 42 } };
		assert(!cam_crm_pll_configure(&m, &pll, &cfg) && m.writes == 1);
		assert(m.words[4] == 0x1234 && m.words[5] == 42 && m.words[6] == 7);
	}
	puts("PASS Canoe TFE CRM PLLs 3..5, cold, active, preloaded and regmap errors");
	return 0;
}
