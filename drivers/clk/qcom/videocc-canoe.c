// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/bitfield.h>
#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/clk.h>
#include <linux/regmap.h>

#include <dt-bindings/clock/qcom,videocc-canoe.h>

#include "clk-alpha-pll.h"
#include "clk-branch.h"
#include "clk-pll.h"
#include "clk-rcg.h"
#include "clk-regmap.h"
#include "clk-regmap-divider.h"
#include "clk-regmap-mux.h"
#include "common.h"
#include "gdsc.h"
#include "reset.h"
#include "clk-canoe-vdd.h"

enum {
	P_BI_TCXO,
	P_VIDEO_CC_PLL0_OUT_MAIN,
	P_VIDEO_CC_PLL1_OUT_MAIN,
	P_VIDEO_CC_PLL2_OUT_MAIN,
	P_VIDEO_CC_PLL3_OUT_MAIN,
};

static const struct pll_vco taycan_eko_t_vco[] = {
	{ 249600000, 2500000000, 0 },
};

static struct clk_ops video_pll_ops;

/* 360.0 MHz Configuration */
static struct alpha_pll_config video_cc_pll0_config = {
	.l = 0x12,
	.alpha = 0xc000,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000008,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll video_cc_pll0 = {
	.offset = 0x0,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_pll0",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &video_pll_ops,
		},
	},
};

/* 480.0 MHz Configuration */
static struct alpha_pll_config video_cc_pll1_config = {
	.l = 0x19,
	.alpha = 0x0,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000008,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll video_cc_pll1 = {
	.offset = 0x1000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_pll1",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &video_pll_ops,
		},
	},
};

/* 480.0 MHz Configuration */
static struct alpha_pll_config video_cc_pll2_config = {
	.l = 0x19,
	.alpha = 0x0,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000008,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll video_cc_pll2 = {
	.offset = 0x2000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_pll2",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &video_pll_ops,
		},
	},
};

/* 480.0 MHz Configuration */
static struct alpha_pll_config video_cc_pll3_config = {
	.l = 0x19,
	.alpha = 0x0,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000008,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll video_cc_pll3 = {
	.offset = 0x3000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_pll3",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &video_pll_ops,
		},
	},
};

static const struct parent_map video_cc_parent_map_0[] = {
	{ P_BI_TCXO, 0 },
};

static const struct clk_parent_data video_cc_parent_data_0_ao[] = {
	{ .fw_name = "bi_tcxo_ao" },
};

static const struct parent_map video_cc_parent_map_1[] = {
	{ P_BI_TCXO, 0 },
	{ P_VIDEO_CC_PLL1_OUT_MAIN, 1 },
};

static const struct clk_parent_data video_cc_parent_data_1[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &video_cc_pll1.clkr.hw },
};

static const struct parent_map video_cc_parent_map_2[] = {
	{ P_BI_TCXO, 0 },
	{ P_VIDEO_CC_PLL3_OUT_MAIN, 1 },
};

static const struct clk_parent_data video_cc_parent_data_2[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &video_cc_pll3.clkr.hw },
};

static const struct parent_map video_cc_parent_map_3[] = {
	{ P_BI_TCXO, 0 },
	{ P_VIDEO_CC_PLL2_OUT_MAIN, 1 },
};

static const struct clk_parent_data video_cc_parent_data_3[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &video_cc_pll2.clkr.hw },
};

static const struct parent_map video_cc_parent_map_4[] = {
	{ P_BI_TCXO, 0 },
	{ P_VIDEO_CC_PLL0_OUT_MAIN, 1 },
};

static const struct clk_parent_data video_cc_parent_data_4[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &video_cc_pll0.clkr.hw },
};

static const struct freq_tbl ftbl_video_cc_ahb_clk_src[] = {
	F(19200000, P_BI_TCXO, 1, 0, 0),
	{ }
};

static struct clk_rcg2 video_cc_ahb_clk_src = {
	.cmd_rcgr = 0x8060,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_0,
	.freq_tbl = ftbl_video_cc_ahb_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_ahb_clk_src",
		.parent_data = video_cc_parent_data_0_ao,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_0_ao),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_video_cc_mvs0_clk_src[] = {
	F(240000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(338000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(420000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(444000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(533000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(630000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(800000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	{ }
};

static const struct freq_tbl ftbl_video_cc_mvs0_clk_src_canoe_v2[] = {
	F(240000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(338000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(420000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(444000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(533000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(630000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(800000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	F(1000000000, P_VIDEO_CC_PLL1_OUT_MAIN, 2, 0, 0),
	{ }
};

static struct clk_rcg2 video_cc_mvs0_clk_src = {
	.cmd_rcgr = 0x8030,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_1,
	.freq_tbl = ftbl_video_cc_mvs0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_mvs0_clk_src",
		.parent_data = video_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_video_cc_mvs0a_clk_src[] = {
	F(240000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	F(338000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	F(420000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	F(444000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	F(533000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	F(630000000, P_VIDEO_CC_PLL3_OUT_MAIN, 2, 0, 0),
	{ }
};

static struct clk_rcg2 video_cc_mvs0a_clk_src = {
	.cmd_rcgr = 0x8000,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_2,
	.freq_tbl = ftbl_video_cc_mvs0a_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_mvs0a_clk_src",
		.parent_data = video_cc_parent_data_2,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_2),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_video_cc_mvs0b_clk_src[] = {
	F(240000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(338000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(420000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(444000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(533000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(630000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	{ }
};

static const struct freq_tbl ftbl_video_cc_mvs0b_clk_src_canoe_v2[] = {
	F(240000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(338000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(420000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(444000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(533000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(630000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	F(850000000, P_VIDEO_CC_PLL2_OUT_MAIN, 2, 0, 0),
	{ }
};

static struct clk_rcg2 video_cc_mvs0b_clk_src = {
	.cmd_rcgr = 0x8018,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_3,
	.freq_tbl = ftbl_video_cc_mvs0b_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_mvs0b_clk_src",
		.parent_data = video_cc_parent_data_3,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_3),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_video_cc_mvs0c_clk_src[] = {
	F(360000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(507000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(630000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(666000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(800000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1104000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1260000000, P_VIDEO_CC_PLL0_OUT_MAIN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 video_cc_mvs0c_clk_src = {
	.cmd_rcgr = 0x8048,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_4,
	.freq_tbl = ftbl_video_cc_mvs0c_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_mvs0c_clk_src",
		.parent_data = video_cc_parent_data_4,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_4),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 video_cc_xo_clk_src = {
	.cmd_rcgr = 0x8194,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = video_cc_parent_map_0,
	.freq_tbl = ftbl_video_cc_ahb_clk_src,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "video_cc_xo_clk_src",
		.parent_data = video_cc_parent_data_0_ao,
		.num_parents = ARRAY_SIZE(video_cc_parent_data_0_ao),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_ops,
	},
};

static struct clk_branch video_cc_mvs0_clk = {
	.halt_reg = 0x80d0,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x80d0,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x80d0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

/* Canoe: bit 3 is active-low memory enable; bits 11:10 are acknowledgments. */
static int video_cc_mem_set(struct clk_hw *hw, bool on)
{
	struct clk_regmap *clkr = to_clk_regmap(hw);
	u32 val, wanted = on ? GENMASK(11, 10) : 0;
	int ret;

	ret = regmap_update_bits(clkr->regmap, 0x80e4, BIT(3), on ? 0 : BIT(3));
	if (ret)
		return ret;
	return regmap_read_poll_timeout_atomic(clkr->regmap, 0x80e4, val,
			(val & GENMASK(11, 10)) == wanted, 0, 200);
}

static int video_cc_mem_enable(struct clk_hw *hw)
{
	int ret = video_cc_mem_set(hw, true);

	if (!ret)
		ret = clk_branch2_ops.enable(hw);
	if (ret && video_cc_mem_set(hw, false))
		pr_err_ratelimited("videocc: memory-enable unwind failed\n");
	return ret;
}

static void video_cc_mem_disable(struct clk_hw *hw)
{
	if (video_cc_mem_set(hw, false)) {
		pr_err_ratelimited("videocc: memory-disable acknowledgment failed\n");
		return;
	}
	clk_branch2_ops.disable(hw);
}

static const struct clk_ops video_cc_mem_ops = {
	.enable = video_cc_mem_enable,
	.disable = video_cc_mem_disable,
	.is_enabled = clk_is_enabled_regmap,
};

static struct clk_branch video_cc_mvs0_freerun_clk = {
	.halt_reg = 0x80e0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80e0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_freerun_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &video_cc_mem_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0_shift_clk = {
	.halt_reg = 0x81b4,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x81b4,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x81b4,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_shift_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0_vpp0_clk = {
	.halt_reg = 0x8134,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x8134,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x8134,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_vpp0_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0_vpp0_freerun_clk = {
	.halt_reg = 0x8144,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x8144,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_vpp0_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0_vpp1_clk = {
	.halt_reg = 0x8108,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x8108,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x8108,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_vpp1_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0_vpp1_freerun_clk = {
	.halt_reg = 0x8118,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x8118,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0_vpp1_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0a_clk = {
	.halt_reg = 0x8090,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x8090,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x8090,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0a_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0a_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0a_freerun_clk = {
	.halt_reg = 0x80a0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80a0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0a_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0a_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0b_clk = {
	.halt_reg = 0x80bc,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x80bc,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x80bc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0b_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0b_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0b_freerun_clk = {
	.halt_reg = 0x80cc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80cc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0b_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0b_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0c_clk = {
	.halt_reg = 0x8164,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x8164,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x8164,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0c_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0c_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0c_freerun_clk = {
	.halt_reg = 0x8174,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x8174,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0c_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_mvs0c_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch video_cc_mvs0c_shift_clk = {
	.halt_reg = 0x81b8,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x81b8,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x81b8,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_mvs0c_shift_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&video_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct gdsc video_cc_mvs0_vpp0_gdsc = {
	.gdscr = 0x8120,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "video_cc_mvs0_vpp0_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc video_cc_mvs0_vpp1_gdsc = {
	.gdscr = 0x80f4,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "video_cc_mvs0_vpp1_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc video_cc_mvs0a_gdsc = {
	.gdscr = 0x807c,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "video_cc_mvs0a_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc video_cc_mvs0c_gdsc = {
	.gdscr = 0x814c,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0x6,
	.pd = {
		.name = "video_cc_mvs0c_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc video_cc_mvs0_gdsc = {
	.gdscr = 0x80a8,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0x6,
	.pd = {
		.name = "video_cc_mvs0_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.parent = &video_cc_mvs0c_gdsc.pd,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.supply = "vdd_mm_mxc_voter",
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch video_cc_ahb_clk = {
	.halt_reg = 0x817c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x817c, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) { &video_cc_ahb_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch video_cc_sleep_clk = {
	.halt_reg = 0x81bc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x81bc, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_sleep_clk",
			.parent_data = &(const struct clk_parent_data) { .fw_name = "sleep_clk" },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch video_cc_ts_xo_clk = {
	.halt_reg = 0x81b0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x81b0, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_ts_xo_clk",
			.parent_hws = (const struct clk_hw *[]) { &video_cc_xo_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch video_cc_xo_clk = {
	.halt_reg = 0x81ac,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x81ac, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "video_cc_xo_clk",
			.parent_hws = (const struct clk_hw *[]) { &video_cc_xo_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

static struct clk_regmap *video_cc_canoe_clocks[] = {
	[VIDEO_CC_AHB_CLK] = &video_cc_ahb_clk.clkr,
	[VIDEO_CC_SLEEP_CLK] = &video_cc_sleep_clk.clkr,
	[VIDEO_CC_TS_XO_CLK] = &video_cc_ts_xo_clk.clkr,
	[VIDEO_CC_XO_CLK] = &video_cc_xo_clk.clkr,

	[VIDEO_CC_AHB_CLK_SRC] = &video_cc_ahb_clk_src.clkr,
	[VIDEO_CC_MVS0_CLK] = &video_cc_mvs0_clk.clkr,
	[VIDEO_CC_MVS0_CLK_SRC] = &video_cc_mvs0_clk_src.clkr,
	[VIDEO_CC_MVS0_FREERUN_CLK] = &video_cc_mvs0_freerun_clk.clkr,
	[VIDEO_CC_MVS0_SHIFT_CLK] = &video_cc_mvs0_shift_clk.clkr,
	[VIDEO_CC_MVS0_VPP0_CLK] = &video_cc_mvs0_vpp0_clk.clkr,
	[VIDEO_CC_MVS0_VPP0_FREERUN_CLK] = &video_cc_mvs0_vpp0_freerun_clk.clkr,
	[VIDEO_CC_MVS0_VPP1_CLK] = &video_cc_mvs0_vpp1_clk.clkr,
	[VIDEO_CC_MVS0_VPP1_FREERUN_CLK] = &video_cc_mvs0_vpp1_freerun_clk.clkr,
	[VIDEO_CC_MVS0A_CLK] = &video_cc_mvs0a_clk.clkr,
	[VIDEO_CC_MVS0A_CLK_SRC] = &video_cc_mvs0a_clk_src.clkr,
	[VIDEO_CC_MVS0A_FREERUN_CLK] = &video_cc_mvs0a_freerun_clk.clkr,
	[VIDEO_CC_MVS0B_CLK] = &video_cc_mvs0b_clk.clkr,
	[VIDEO_CC_MVS0B_CLK_SRC] = &video_cc_mvs0b_clk_src.clkr,
	[VIDEO_CC_MVS0B_FREERUN_CLK] = &video_cc_mvs0b_freerun_clk.clkr,
	[VIDEO_CC_MVS0C_CLK] = &video_cc_mvs0c_clk.clkr,
	[VIDEO_CC_MVS0C_CLK_SRC] = &video_cc_mvs0c_clk_src.clkr,
	[VIDEO_CC_MVS0C_FREERUN_CLK] = &video_cc_mvs0c_freerun_clk.clkr,
	[VIDEO_CC_MVS0C_SHIFT_CLK] = &video_cc_mvs0c_shift_clk.clkr,
	[VIDEO_CC_PLL0] = &video_cc_pll0.clkr,
	[VIDEO_CC_PLL1] = &video_cc_pll1.clkr,
	[VIDEO_CC_PLL2] = &video_cc_pll2.clkr,
	[VIDEO_CC_PLL3] = &video_cc_pll3.clkr,
	[VIDEO_CC_XO_CLK_SRC] = &video_cc_xo_clk_src.clkr,
};

static struct gdsc *video_cc_canoe_gdscs[] = {
	[VIDEO_CC_MVS0A_GDSC] = &video_cc_mvs0a_gdsc,
	[VIDEO_CC_MVS0_GDSC] = &video_cc_mvs0_gdsc,
	[VIDEO_CC_MVS0_VPP1_GDSC] = &video_cc_mvs0_vpp1_gdsc,
	[VIDEO_CC_MVS0_VPP0_GDSC] = &video_cc_mvs0_vpp0_gdsc,
	[VIDEO_CC_MVS0C_GDSC] = &video_cc_mvs0c_gdsc,
};

static const struct qcom_reset_map video_cc_canoe_resets[] = {
	[VIDEO_CC_INTERFACE_BCR] = { 0x8178 },
	[VIDEO_CC_MVS0_BCR] = { 0x80a4 },
	[VIDEO_CC_MVS0_VPP0_BCR] = { 0x811c },
	[VIDEO_CC_MVS0_VPP1_BCR] = { 0x80f0 },
	[VIDEO_CC_MVS0A_BCR] = { 0x8078 },
	[VIDEO_CC_MVS0C_CLK_ARES] = { 0x8164, 2 },
	[VIDEO_CC_MVS0C_BCR] = { 0x8148 },
	[VIDEO_CC_MVS0_FREERUN_CLK_ARES] = { 0x80e0, 2 },
	[VIDEO_CC_MVS0C_FREERUN_CLK_ARES] = { 0x8174, 2 },
	[VIDEO_CC_XO_CLK_ARES] = { 0x81ac, 2 },
};

static const struct regmap_config video_cc_canoe_regmap_config = {
	.reg_bits = 32,
	.reg_stride = 4,
	.val_bits = 32,
	.max_register = 0xa010,
	.fast_io = true,
};

static const struct canoe_rate_limit video_pll_limits[] = {
	{ 621000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D2 },
	{ 1600000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 2000000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 2500000000, RPMH_REGULATOR_LEVEL_TURBO },
};

static const struct canoe_rate_limit video_xo_limits[] = {
	{ 19200000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
};

static const struct canoe_rate_limit video_mvs0_limits[] = {
	{ 240000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 338000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 420000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 444000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 533000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 630000000, RPMH_REGULATOR_LEVEL_TURBO },
	{ 800000000, RPMH_REGULATOR_LEVEL_TURBO_L1 },
};

static const struct canoe_rate_limit video_mvs0_v2_limits[] = {
	{ 240000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 338000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 420000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 444000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 533000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 630000000, RPMH_REGULATOR_LEVEL_TURBO },
	{ 800000000, RPMH_REGULATOR_LEVEL_TURBO_L0 },
	{ 1000000000, RPMH_REGULATOR_LEVEL_TURBO_L1 },
};

static const struct canoe_rate_limit video_mvs0ab_limits[] = {
	{ 240000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 338000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 420000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 444000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 533000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 630000000, RPMH_REGULATOR_LEVEL_TURBO },
};

static const struct canoe_rate_limit video_mvs0b_v2_limits[] = {
	{ 240000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 338000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 420000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 444000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 533000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 630000000, RPMH_REGULATOR_LEVEL_TURBO },
	{ 850000000, RPMH_REGULATOR_LEVEL_TURBO_L1 },
};

static const struct canoe_rate_limit video_mvs0c_limits[] = {
	{ 360000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 507000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 630000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 666000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 800000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 1104000000, RPMH_REGULATOR_LEVEL_TURBO },
	{ 1260000000, RPMH_REGULATOR_LEVEL_TURBO_L1 },
};

static const struct canoe_rate_limit video_mvs0c_v2_limits[] = {
	{ 360000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 507000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 630000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 666000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 800000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 1104000000, RPMH_REGULATOR_LEVEL_TURBO },
	{ 1260000000, RPMH_REGULATOR_LEVEL_TURBO_L0 },
};

static struct canoe_vdd_clock video_votes[] = {
	CANOE_VOTE(video_cc_pll0, BIT(CANOE_MXC), video_pll_limits),
	CANOE_VOTE(video_cc_pll1, BIT(CANOE_MXC), video_pll_limits),
	CANOE_VOTE(video_cc_pll2, BIT(CANOE_MXC), video_pll_limits),
	CANOE_VOTE(video_cc_pll3, BIT(CANOE_MXC), video_pll_limits),
	CANOE_VOTE(video_cc_ahb_clk_src, BIT(CANOE_CX), video_xo_limits),
	CANOE_VOTE(video_cc_xo_clk_src, BIT(CANOE_CX), video_xo_limits),
	CANOE_VOTE(video_cc_mvs0_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), video_mvs0_limits),
	CANOE_VOTE(video_cc_mvs0a_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), video_mvs0ab_limits),
	CANOE_VOTE(video_cc_mvs0b_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), video_mvs0ab_limits),
	CANOE_VOTE(video_cc_mvs0c_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), video_mvs0c_limits),
};

static const struct canoe_supplies canoe_supplies = {
	.names = { [CANOE_CX] = "vdd_mm", [CANOE_MXC] = "vdd_mxc" },
	.handoff_level = RPMH_REGULATOR_LEVEL_NOM,
	.clks = video_cc_canoe_clocks,
	.nclks = ARRAY_SIZE(video_cc_canoe_clocks),
	.votes = video_votes,
	.nvotes = ARRAY_SIZE(video_votes),
};

/* MMRM needs the corner from this controller's own Fmax table. */
int qcom_canoe_video_clk_get_voltage(struct clk_hw *hw, unsigned long rate)
{
	const struct canoe_vdd_clock *vote = canoe_clock_vote(hw);

	return vote ? canoe_rate_level(vote, rate) : -EOPNOTSUPP;
}
EXPORT_SYMBOL_GPL(qcom_canoe_video_clk_get_voltage);

/* Select both the supported rates and their voltage limits before CCF registration. */
static void video_cc_canoe_fixup_v2(void)
{
	struct canoe_vdd_clock *vote;

	video_cc_mvs0_clk_src.freq_tbl = ftbl_video_cc_mvs0_clk_src_canoe_v2;
	video_cc_mvs0b_clk_src.freq_tbl = ftbl_video_cc_mvs0b_clk_src_canoe_v2;

	vote = canoe_clock_vote(&video_cc_mvs0_clk_src.clkr.hw);
	vote->limits = video_mvs0_v2_limits;
	vote->count = ARRAY_SIZE(video_mvs0_v2_limits);
	vote = canoe_clock_vote(&video_cc_mvs0b_clk_src.clkr.hw);
	vote->limits = video_mvs0b_v2_limits;
	vote->count = ARRAY_SIZE(video_mvs0b_v2_limits);
	vote = canoe_clock_vote(&video_cc_mvs0c_clk_src.clkr.hw);
	vote->limits = video_mvs0c_v2_limits;
	vote->count = ARRAY_SIZE(video_mvs0c_v2_limits);
}

static int video_pll_prepare(struct clk_hw *hw)
{
	struct clk_alpha_pll *pll = container_of(hw, struct clk_alpha_pll, clkr.hw);
	struct canoe_vdd_clock *vote = canoe_clock_vote(hw);
	struct clk_hw *xo = clk_hw_get_parent(hw);
	unsigned int saved = vote->level;
	unsigned long hz;
	int ret, level;
	u32 lval;

	if (!xo)
		return -EPROBE_DEFER;
	ret = regmap_read(pll->clkr.regmap, pll->offset + pll->regs[PLL_OFF_L_VAL], &lval);
	if (ret)
		return ret;
	hz = FIELD_GET(GENMASK(23, 16), lval) * clk_hw_get_rate(xo);
	level = canoe_rate_level(vote, hz);
	if (level < 0)
		return level;
	ret = canoe_set_vote(vote, max_t(unsigned int, level, saved));
	if (ret)
		return ret;
	ret = clk_alpha_pll_reset_lucid_evo_ops.prepare(hw);
	/* A failed downvote retains the higher calibration corner. */
	if (canoe_set_vote(vote, saved))
		pr_warn_ratelimited("videocc: retained calibration voltage for %s\n",
				    clk_hw_get_name(hw));
	return ret;
}

static struct qcom_cc_desc video_cc_canoe_desc = {
	.config = &video_cc_canoe_regmap_config,
	.clks = video_cc_canoe_clocks,
	.num_clks = ARRAY_SIZE(video_cc_canoe_clocks),
	.resets = video_cc_canoe_resets,
	.reset_ops = &qcom_reset_runtime_ops,
	.num_resets = ARRAY_SIZE(video_cc_canoe_resets),
	.driver_data = &(struct qcom_cc_driver_data) {
		.register_clk_notifiers = canoe_register_clk_notifiers,
	},
	.gdscs = video_cc_canoe_gdscs,
	.num_gdscs = ARRAY_SIZE(video_cc_canoe_gdscs),
};

static const struct of_device_id video_cc_canoe_match_table[] = {
	{ .compatible = "qcom,canoe-videocc" },
	{ .compatible = "qcom,canoe-videocc-v2" },
	{ }
};
MODULE_DEVICE_TABLE(of, video_cc_canoe_match_table);

struct video_cc_runtime {
	struct clk *iface;
	bool iface_enabled;
};

static int video_cc_runtime_resume(struct device *dev)
{
	struct video_cc_runtime *access = dev_get_drvdata(dev);
	int ret;

	ret = canoe_set_access_level(RPMH_REGULATOR_LEVEL_RETENTION);
	if (ret)
		return ret;
	ret = clk_prepare_enable(access->iface);
	if (!ret) {
		access->iface_enabled = true;
		return 0;
	}
	if (canoe_set_access_level(0))
		dev_err(dev, "failed to unwind access voltage\n");
	return ret;
}

static int video_cc_runtime_suspend(struct device *dev)
{
	struct video_cc_runtime *access = dev_get_drvdata(dev);
	int ret;

	clk_disable_unprepare(access->iface);
	access->iface_enabled = false;
	ret = canoe_set_access_level(0);
	if (ret) {
		if (clk_prepare_enable(access->iface))
			dev_err(dev, "failed to restore interface clock\n");
		else
			access->iface_enabled = true;
	}
	return ret;
}

static void video_cc_runtime_cleanup(void *data)
{
	struct device *dev = data;
	struct video_cc_runtime *access = dev_get_drvdata(dev);

	pm_runtime_disable(dev);
	if (access->iface_enabled) {
		clk_disable_unprepare(access->iface);
		access->iface_enabled = false;
	}
	if (canoe_set_access_level(0))
		dev_err(dev, "failed to release access voltage\n");
}

static int video_cc_canoe_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct video_cc_runtime *access;
	struct regmap *regmap;
	static const u32 support_clocks[] = { 0x817c, 0x81bc, 0x81b0, 0x81ac };
	static const u32 cfg3[] = { 0x8088, 0x80b4, 0x8100, 0x812c, 0x8158 };
	unsigned int i;
	int ret;

	regmap = qcom_cc_map(pdev, &video_cc_canoe_desc);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);
	access = devm_kzalloc(dev, sizeof(*access), GFP_KERNEL);
	if (!access)
		return -ENOMEM;
	access->iface = devm_clk_get(dev, "iface");
	if (IS_ERR(access->iface))
		return dev_err_probe(dev, PTR_ERR(access->iface), "interface clock\n");
	dev_set_drvdata(dev, access);
	if (of_device_is_compatible(dev->of_node, "qcom,canoe-videocc-v2"))
		video_cc_canoe_fixup_v2();
	video_pll_ops = clk_alpha_pll_reset_lucid_evo_ops;
	video_pll_ops.prepare = video_pll_prepare;
	ret = canoe_init_voltage(dev, regmap);
	if (ret)
		return ret;
	pm_runtime_enable(dev);
	ret = devm_add_action_or_reset(dev, video_cc_runtime_cleanup, dev);
	if (ret)
		return ret;
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;

	/* Couple the MVS and VPP clock-on signals during core reset. */
	ret = regmap_update_bits(regmap, 0x9f24, BIT(0), BIT(0));
	if (ret)
		goto out;

	clk_taycan_eko_t_pll_configure(&video_cc_pll3, regmap, &video_cc_pll3_config);
	clk_taycan_eko_t_pll_configure(&video_cc_pll0, regmap, &video_cc_pll0_config);
	clk_taycan_eko_t_pll_configure(&video_cc_pll1, regmap, &video_cc_pll1_config);
	clk_taycan_eko_t_pll_configure(&video_cc_pll2, regmap, &video_cc_pll2_config);

	/* Maximize control download delay and enable memory redundancy. */
	for (i = 0; i < ARRAY_SIZE(cfg3); i++) {
		ret = regmap_update_bits(regmap, cfg3[i], GENMASK(25, 21), GENMASK(25, 21));
		if (ret)
			goto out;
	}
	for (i = 0; i < ARRAY_SIZE(support_clocks); i++) {
		ret = regmap_update_bits(regmap, support_clocks[i], BIT(0), BIT(0));
		if (ret)
			goto out;
	}
	ret = qcom_cc_really_probe(dev, &video_cc_canoe_desc, regmap);
	if (!ret)
		dev_info(dev, "Registered VIDEO CC clocks and power domains\n");
out:
	pm_runtime_put_sync(dev);
	return ret;
}

static const struct dev_pm_ops video_cc_canoe_pm_ops = {
	SET_RUNTIME_PM_OPS(video_cc_runtime_suspend, video_cc_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend, pm_runtime_force_resume)
};

static struct platform_driver video_cc_canoe_driver = {
	.probe = video_cc_canoe_probe,
	.driver = {
		.name = "videocc-canoe",
		.suppress_bind_attrs = true,
		.of_match_table = video_cc_canoe_match_table,
		.sync_state = canoe_release_handoff,
		.pm = &video_cc_canoe_pm_ops,
	},
};
module_platform_driver(video_cc_canoe_driver);

MODULE_DESCRIPTION("Canoe VIDEO clock, reset and power-domain controller");
MODULE_LICENSE("GPL");
