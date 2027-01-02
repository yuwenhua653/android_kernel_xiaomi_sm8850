// SPDX-License-Identifier: (GPL-2.0-only OR BSD-2-Clause)
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/clk-provider.h>
#include <linux/interconnect.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/clk/qcom.h>
#include <linux/mfd/syscon.h>
#include <linux/pm_runtime.h>
#include <soc/qcom/tcs.h>
#include <linux/regmap.h>

#include <dt-bindings/clock/qcom,camcc-canoe.h>

#include "clk-alpha-pll.h"
#include "clk-branch.h"
#include "clk-rcg.h"
#include "clk-regmap.h"
#include "common.h"
#include "gdsc.h"
#include "reset.h"
#include "clk-canoe-vdd.h"

static struct clk_ops cam_pll0_ops, cam_reset_pll_ops;
static const struct clk_ops cam_pll_ro_ops, cam_postdiv_ro_ops, cam_crm_ops;
static const struct clk_ops cam_branch_ro_ops = {
	.is_enabled = clk_is_enabled_regmap,
};

enum {
	P_BI_TCXO,
	P_CAM_CC_PLL0_OUT_EVEN,
	P_CAM_CC_PLL0_OUT_MAIN,
	P_CAM_CC_PLL0_OUT_ODD,
	P_CAM_CC_PLL1_OUT_EVEN,
	P_CAM_CC_PLL2_OUT_EVEN,
	P_CAM_CC_PLL3_OUT_EVEN,
	P_CAM_CC_PLL4_OUT_EVEN,
	P_CAM_CC_PLL5_OUT_EVEN,
	P_CAM_CC_PLL6_OUT_EVEN,
	P_CAM_CC_PLL6_OUT_ODD,
	P_CAM_CC_PLL7_OUT_EVEN,
};

static const struct pll_vco taycan_eko_t_vco[] = {
	{ 249600000, 2500000000, 0 },
};

/* 1200.0 MHz Configuration */
static struct alpha_pll_config cam_cc_pll0_config = {
	.l = 0x3e,
	.alpha = 0x8000,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00008408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll0 = {
	.offset = 0x0,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll0",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_pll0_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll0_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll0_out_even = {
	.offset = 0x0,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll0_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll0_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll0_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll0.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll0_out_odd[] = {
	{ 0x2, 3 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll0_out_odd = {
	.offset = 0x0,
	.post_div_shift = 14,
	.post_div_table = post_div_table_cam_cc_pll0_out_odd,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll0_out_odd),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll0_out_odd",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll0.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

/* 665.0 MHz Configuration */
static struct alpha_pll_config cam_cc_pll1_config = {
	.l = 0x22,
	.alpha = 0xa2aa,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll1 = {
	.offset = 0x1000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll1",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_reset_pll_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll1_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll1_out_even = {
	.offset = 0x1000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll1_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll1_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll1_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll1.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

/* 677.6 MHz Configuration */
static struct alpha_pll_config cam_cc_pll2_config = {
	.l = 0x23,
	.alpha = 0x4aaa,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll2 = {
	.offset = 0x2000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll2",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_reset_pll_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll2_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll2_out_even = {
	.offset = 0x2000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll2_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll2_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll2_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll2.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

/* 720.56 MHz Configuration */
static struct alpha_pll_config cam_cc_pll3_config = {
	.l = 0x25,
	.alpha = 0x8777,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll3 = {
	.offset = 0x3000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll3",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_pll_ro_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll3_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll3_out_even = {
	.offset = 0x3000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll3_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll3_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll3_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll3.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &cam_postdiv_ro_ops,
	},
};

/* 720.56 MHz Configuration */
static struct alpha_pll_config cam_cc_pll4_config = {
	.l = 0x25,
	.alpha = 0x8777,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll4 = {
	.offset = 0x4000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll4",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_pll_ro_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll4_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll4_out_even = {
	.offset = 0x4000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll4_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll4_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll4_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll4.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &cam_postdiv_ro_ops,
	},
};

/* 720.56 MHz Configuration */
static struct alpha_pll_config cam_cc_pll5_config = {
	.l = 0x25,
	.alpha = 0x8777,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll5 = {
	.offset = 0x5000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll5",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_pll_ro_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll5_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll5_out_even = {
	.offset = 0x5000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll5_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll5_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll5_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll5.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &cam_postdiv_ro_ops,
	},
};

/* 960.0 MHz Configuration */
static struct alpha_pll_config cam_cc_pll6_config = {
	.l = 0x32,
	.alpha = 0x0,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00008408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll6 = {
	.offset = 0x6000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll6",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_reset_pll_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll6_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll6_out_even = {
	.offset = 0x6000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll6_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll6_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll6_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll6.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll6_out_odd[] = {
	{ 0x2, 3 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll6_out_odd = {
	.offset = 0x6000,
	.post_div_shift = 14,
	.post_div_table = post_div_table_cam_cc_pll6_out_odd,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll6_out_odd),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll6_out_odd",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll6.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

/* 1000.0 MHz Configuration */
static struct alpha_pll_config cam_cc_pll7_config = {
	.l = 0x34,
	.alpha = 0x1555,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000408,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll cam_cc_pll7 = {
	.offset = 0x7000,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_pll7",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &cam_reset_pll_ops,
		},
	},
};

static const struct clk_div_table post_div_table_cam_cc_pll7_out_even[] = {
	{ 0x1, 2 },
	{ }
};

static struct clk_alpha_pll_postdiv cam_cc_pll7_out_even = {
	.offset = 0x7000,
	.post_div_shift = 10,
	.post_div_table = post_div_table_cam_cc_pll7_out_even,
	.num_post_div = ARRAY_SIZE(post_div_table_cam_cc_pll7_out_even),
	.width = 4,
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_pll7_out_even",
		.parent_hws = (const struct clk_hw *[]) {
			&cam_cc_pll7.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_alpha_pll_postdiv_taycan_eko_t_ops,
	},
};

static const struct parent_map cam_cc_parent_map_0[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL0_OUT_MAIN, 1 },
	{ P_CAM_CC_PLL0_OUT_EVEN, 2 },
	{ P_CAM_CC_PLL0_OUT_ODD, 3 },
	{ P_CAM_CC_PLL6_OUT_ODD, 4 },
	{ P_CAM_CC_PLL6_OUT_EVEN, 5 },
};

static const struct clk_parent_data cam_cc_parent_data_0[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll0.clkr.hw },
	{ .hw = &cam_cc_pll0_out_even.clkr.hw },
	{ .hw = &cam_cc_pll0_out_odd.clkr.hw },
	{ .hw = &cam_cc_pll6_out_odd.clkr.hw },
	{ .hw = &cam_cc_pll6_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_1[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL0_OUT_MAIN, 1 },
	{ P_CAM_CC_PLL0_OUT_EVEN, 2 },
	{ P_CAM_CC_PLL0_OUT_ODD, 3 },
	{ P_CAM_CC_PLL6_OUT_ODD, 4 },
	{ P_CAM_CC_PLL6_OUT_EVEN, 5 },
};

static const struct clk_parent_data cam_cc_parent_data_1[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll0.clkr.hw },
	{ .hw = &cam_cc_pll0_out_even.clkr.hw },
	{ .hw = &cam_cc_pll0_out_odd.clkr.hw },
	{ .hw = &cam_cc_pll6_out_odd.clkr.hw },
	{ .hw = &cam_cc_pll6_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_2[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL0_OUT_MAIN, 1 },
	{ P_CAM_CC_PLL0_OUT_EVEN, 2 },
	{ P_CAM_CC_PLL0_OUT_ODD, 3 },
	{ P_CAM_CC_PLL7_OUT_EVEN, 6 },
};

static const struct clk_parent_data cam_cc_parent_data_2[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll0.clkr.hw },
	{ .hw = &cam_cc_pll0_out_even.clkr.hw },
	{ .hw = &cam_cc_pll0_out_odd.clkr.hw },
	{ .hw = &cam_cc_pll7_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_3[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL1_OUT_EVEN, 4 },
};

static const struct clk_parent_data cam_cc_parent_data_3[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll1_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_4[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL2_OUT_EVEN, 5 },
};

static const struct clk_parent_data cam_cc_parent_data_4[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll2_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_5[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL3_OUT_EVEN, 6 },
};

static const struct clk_parent_data cam_cc_parent_data_5[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll3_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_6[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL4_OUT_EVEN, 6 },
};

static const struct clk_parent_data cam_cc_parent_data_6[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll4_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_7[] = {
	{ P_BI_TCXO, 0 },
	{ P_CAM_CC_PLL5_OUT_EVEN, 6 },
};

static const struct clk_parent_data cam_cc_parent_data_7[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &cam_cc_pll5_out_even.clkr.hw },
};

static const struct parent_map cam_cc_parent_map_8[] = {
	{ P_BI_TCXO, 0 },
};

static const struct clk_parent_data cam_cc_parent_data_8[] = {
	{ .fw_name = "bi_tcxo" },
};

static const struct freq_tbl ftbl_cam_cc_camnoc_rt_axi_clk_src[] = {
	F(19200000, P_BI_TCXO, 1, 0, 0),
	F(200000000, P_CAM_CC_PLL0_OUT_EVEN, 3, 0, 0),
	F(300000000, P_CAM_CC_PLL0_OUT_EVEN, 2, 0, 0),
	F(400000000, P_CAM_CC_PLL0_OUT_EVEN, 1.5, 0, 0),
	F(480000000, P_CAM_CC_PLL0_OUT_MAIN, 2.5, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_camnoc_rt_axi_clk_src = {
	.cmd_rcgr = 0x212cc,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_camnoc_rt_axi_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_camnoc_rt_axi_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_cci_0_clk_src[] = {
	F(37500000, P_CAM_CC_PLL0_OUT_EVEN, 16, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_cci_0_clk_src = {
	.cmd_rcgr = 0x21250,
	.mnd_width = 8,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_cci_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_cci_0_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_cci_1_clk_src = {
	.cmd_rcgr = 0x2126c,
	.mnd_width = 8,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_cci_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_cci_1_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_cci_2_clk_src = {
	.cmd_rcgr = 0x21288,
	.mnd_width = 8,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_cci_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_cci_2_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_cphy_rx_clk_src[] = {
	F(266666667, P_CAM_CC_PLL0_OUT_MAIN, 4.5, 0, 0),
	F(400000000, P_CAM_CC_PLL0_OUT_MAIN, 3, 0, 0),
	F(480000000, P_CAM_CC_PLL0_OUT_MAIN, 2.5, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_cphy_rx_clk_src = {
	.cmd_rcgr = 0x21064,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_cphy_rx_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_cphy_rx_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_cre_clk_src[] = {
	F(137142857, P_CAM_CC_PLL6_OUT_EVEN, 3.5, 0, 0),
	F(200000000, P_CAM_CC_PLL0_OUT_ODD, 2, 0, 0),
	F(400000000, P_CAM_CC_PLL0_OUT_ODD, 1, 0, 0),
	F(480000000, P_CAM_CC_PLL6_OUT_EVEN, 1, 0, 0),
	F(600000000, P_CAM_CC_PLL0_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_cre_clk_src = {
	.cmd_rcgr = 0x211a0,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_cre_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_cre_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_csi0phytimer_clk_src[] = {
	F(400000000, P_CAM_CC_PLL0_OUT_ODD, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_csi0phytimer_clk_src = {
	.cmd_rcgr = 0x20000,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi0phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csi1phytimer_clk_src = {
	.cmd_rcgr = 0x20024,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi1phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csi2phytimer_clk_src = {
	.cmd_rcgr = 0x20044,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi2phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csi3phytimer_clk_src = {
	.cmd_rcgr = 0x20064,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi3phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csi4phytimer_clk_src = {
	.cmd_rcgr = 0x20084,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi4phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csi5phytimer_clk_src = {
	.cmd_rcgr = 0x200a4,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_csi0phytimer_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csi5phytimer_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_csid_clk_src = {
	.cmd_rcgr = 0x212a4,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_cphy_rx_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_csid_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_fast_ahb_clk_src[] = {
	F(213333333, P_CAM_CC_PLL6_OUT_ODD, 1.5, 0, 0),
	F(300000000, P_CAM_CC_PLL0_OUT_EVEN, 2, 0, 0),
	F(400000000, P_CAM_CC_PLL0_OUT_MAIN, 3, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_fast_ahb_clk_src = {
	.cmd_rcgr = 0x200dc,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_fast_ahb_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_fast_ahb_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_icp_0_clk_src[] = {
	F(500000000, P_CAM_CC_PLL7_OUT_EVEN, 1, 0, 0),
	F(600000000, P_CAM_CC_PLL7_OUT_EVEN, 1, 0, 0),
	F(740000000, P_CAM_CC_PLL7_OUT_EVEN, 1, 0, 0),
	F(875000000, P_CAM_CC_PLL7_OUT_EVEN, 1, 0, 0),
	F(1000000000, P_CAM_CC_PLL7_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_icp_0_clk_src = {
	.cmd_rcgr = 0x211f8,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_2,
	.freq_tbl = ftbl_cam_cc_icp_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_icp_0_clk_src",
		.parent_data = cam_cc_parent_data_2,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_2),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_icp_1_clk_src = {
	.cmd_rcgr = 0x21220,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_2,
	.freq_tbl = ftbl_cam_cc_icp_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_icp_1_clk_src",
		.parent_data = cam_cc_parent_data_2,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_2),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_ife_lite_clk_src = {
	.cmd_rcgr = 0x21144,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_cphy_rx_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_ife_lite_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_ife_lite_csid_clk_src = {
	.cmd_rcgr = 0x21170,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_0,
	.freq_tbl = ftbl_cam_cc_cphy_rx_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_ife_lite_csid_clk_src",
		.parent_data = cam_cc_parent_data_0,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_0),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_ipe_nps_clk_src[] = {
	F(332500000, P_CAM_CC_PLL1_OUT_EVEN, 1, 0, 0),
	F(475000000, P_CAM_CC_PLL1_OUT_EVEN, 1, 0, 0),
	F(575000000, P_CAM_CC_PLL1_OUT_EVEN, 1, 0, 0),
	F(675000000, P_CAM_CC_PLL1_OUT_EVEN, 1, 0, 0),
	F(825000000, P_CAM_CC_PLL1_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_ipe_nps_clk_src = {
	.cmd_rcgr = 0x20188,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_3,
	.freq_tbl = ftbl_cam_cc_ipe_nps_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_ipe_nps_clk_src",
		.parent_data = cam_cc_parent_data_3,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_3),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_rcg2 cam_cc_jpeg_clk_src = {
	.cmd_rcgr = 0x211c4,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_cre_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_jpeg_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_ofe_clk_src[] = {
	F(338800000, P_CAM_CC_PLL2_OUT_EVEN, 1, 0, 0),
	F(484000000, P_CAM_CC_PLL2_OUT_EVEN, 1, 0, 0),
	F(586000000, P_CAM_CC_PLL2_OUT_EVEN, 1, 0, 0),
	F(688000000, P_CAM_CC_PLL2_OUT_EVEN, 1, 0, 0),
	F(841000000, P_CAM_CC_PLL2_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_ofe_clk_src = {
	.cmd_rcgr = 0x2011c,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_4,
	.freq_tbl = ftbl_cam_cc_ofe_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_ofe_clk_src",
		.parent_data = cam_cc_parent_data_4,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_4),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_qdss_debug_clk_src[] = {
	F(40000000, P_CAM_CC_PLL6_OUT_ODD, 8, 0, 0),
	F(60000000, P_CAM_CC_PLL6_OUT_EVEN, 8, 0, 0),
	F(120000000, P_CAM_CC_PLL0_OUT_EVEN, 5, 0, 0),
	F(240000000, P_CAM_CC_PLL0_OUT_MAIN, 5, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_qdss_debug_clk_src = {
	.cmd_rcgr = 0x21314,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_qdss_debug_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_qdss_debug_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_slow_ahb_clk_src[] = {
	F(56470588, P_CAM_CC_PLL6_OUT_EVEN, 8.5, 0, 0),
	F(80000000, P_CAM_CC_PLL0_OUT_EVEN, 7.5, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_slow_ahb_clk_src = {
	.cmd_rcgr = 0x20100,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_1,
	.freq_tbl = ftbl_cam_cc_slow_ahb_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_slow_ahb_clk_src",
		.parent_data = cam_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_tfe_0_clk_src[] = {
	F(360280000, P_CAM_CC_PLL3_OUT_EVEN, 1, 0, 0),
	F(480000000, P_CAM_CC_PLL3_OUT_EVEN, 1, 0, 0),
	F(630000000, P_CAM_CC_PLL3_OUT_EVEN, 1, 0, 0),
	F(716000000, P_CAM_CC_PLL3_OUT_EVEN, 1, 0, 0),
	F(833000000, P_CAM_CC_PLL3_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_tfe_0_clk_src = {
	.cmd_rcgr = 0x21018,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_5,
	.freq_tbl = ftbl_cam_cc_tfe_0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_tfe_0_clk_src",
		.parent_data = cam_cc_parent_data_5,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_5),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_tfe_1_clk_src[] = {
	F(360280000, P_CAM_CC_PLL4_OUT_EVEN, 1, 0, 0),
	F(480000000, P_CAM_CC_PLL4_OUT_EVEN, 1, 0, 0),
	F(630000000, P_CAM_CC_PLL4_OUT_EVEN, 1, 0, 0),
	F(716000000, P_CAM_CC_PLL4_OUT_EVEN, 1, 0, 0),
	F(833000000, P_CAM_CC_PLL4_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_tfe_1_clk_src = {
	.cmd_rcgr = 0x21094,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_6,
	.freq_tbl = ftbl_cam_cc_tfe_1_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_tfe_1_clk_src",
		.parent_data = cam_cc_parent_data_6,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_6),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_tfe_2_clk_src[] = {
	F(360280000, P_CAM_CC_PLL5_OUT_EVEN, 1, 0, 0),
	F(480000000, P_CAM_CC_PLL5_OUT_EVEN, 1, 0, 0),
	F(630000000, P_CAM_CC_PLL5_OUT_EVEN, 1, 0, 0),
	F(716000000, P_CAM_CC_PLL5_OUT_EVEN, 1, 0, 0),
	F(833000000, P_CAM_CC_PLL5_OUT_EVEN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_tfe_2_clk_src = {
	.cmd_rcgr = 0x210f8,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_7,
	.freq_tbl = ftbl_cam_cc_tfe_2_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_tfe_2_clk_src",
		.parent_data = cam_cc_parent_data_7,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_7),
		.flags = CLK_GET_RATE_NOCACHE | CLK_SET_RATE_PARENT,
		.ops = &cam_crm_ops,
	},
};

static const struct freq_tbl ftbl_cam_cc_xo_clk_src[] = {
	F(19200000, P_BI_TCXO, 1, 0, 0),
	{ }
};

static struct clk_rcg2 cam_cc_xo_clk_src = {
	.cmd_rcgr = 0x2134c,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = cam_cc_parent_map_8,
	.freq_tbl = ftbl_cam_cc_xo_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "cam_cc_xo_clk_src",
		.parent_data = cam_cc_parent_data_8,
		.num_parents = ARRAY_SIZE(cam_cc_parent_data_8),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_branch cam_cc_cam_top_ahb_clk = {
	.halt_reg = 0x2137c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2137c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cam_top_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cam_top_fast_ahb_clk = {
	.halt_reg = 0x2136c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2136c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cam_top_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_nrt_axi_clk = {
	.halt_reg = 0x212f8,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x212f8,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_nrt_axi_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_camnoc_rt_axi_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_nrt_cre_clk = {
	.halt_reg = 0x211bc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x211bc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_nrt_cre_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cre_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_nrt_ipe_nps_clk = {
	.halt_reg = 0x201b0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201b0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_nrt_ipe_nps_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ipe_nps_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_nrt_ofe_main_clk = {
	.halt_reg = 0x20144,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20144,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_nrt_ofe_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ofe_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_rt_axi_clk = {
	.halt_reg = 0x212e4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x212e4,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_rt_axi_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_camnoc_rt_axi_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_rt_ife_lite_clk = {
	.halt_reg = 0x2116c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2116c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_rt_ife_lite_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ife_lite_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_rt_tfe_0_main_clk = {
	.halt_reg = 0x21040,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21040,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_rt_tfe_0_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_rt_tfe_1_main_clk = {
	.halt_reg = 0x210bc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x210bc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_rt_tfe_1_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_1_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_rt_tfe_2_main_clk = {
	.halt_reg = 0x21120,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21120,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_rt_tfe_2_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_2_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_camnoc_xo_clk = {
	.halt_reg = 0x2130c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2130c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_camnoc_xo_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cci_0_clk = {
	.halt_reg = 0x21268,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21268,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cci_0_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cci_0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cci_1_clk = {
	.halt_reg = 0x21284,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21284,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cci_1_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cci_1_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cci_2_clk = {
	.halt_reg = 0x212a0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x212a0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cci_2_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cci_2_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_core_ahb_clk = {
	.halt_reg = 0x21348,
	.halt_check = BRANCH_HALT_DELAY,
	.clkr = {
		.enable_reg = 0x21348,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_core_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cre_ahb_clk = {
	.halt_reg = 0x211c0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x211c0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cre_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_cre_clk = {
	.halt_reg = 0x211b8,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x211b8,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_cre_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cre_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi0phytimer_clk = {
	.halt_reg = 0x20018,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20018,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi0phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi0phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi1phytimer_clk = {
	.halt_reg = 0x2003c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2003c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi1phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi1phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi2phytimer_clk = {
	.halt_reg = 0x2005c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2005c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi2phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi2phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi3phytimer_clk = {
	.halt_reg = 0x2007c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2007c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi3phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi3phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi4phytimer_clk = {
	.halt_reg = 0x2009c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2009c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi4phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi4phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csi5phytimer_clk = {
	.halt_reg = 0x200bc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200bc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csi5phytimer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csi5phytimer_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csid_clk = {
	.halt_reg = 0x212bc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x212bc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csid_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_csid_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &cam_branch_ro_ops,
		},
	},
};

static struct clk_branch cam_cc_csid_csiphy_rx_clk = {
	.halt_reg = 0x20020,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20020,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csid_csiphy_rx_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy0_clk = {
	.halt_reg = 0x2001c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2001c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy0_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy1_clk = {
	.halt_reg = 0x20040,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20040,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy1_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy2_clk = {
	.halt_reg = 0x20060,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20060,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy2_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy3_clk = {
	.halt_reg = 0x20080,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20080,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy3_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy4_clk = {
	.halt_reg = 0x200a0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200a0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy4_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_csiphy5_clk = {
	.halt_reg = 0x200c0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200c0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_csiphy5_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_icp_0_ahb_clk = {
	.halt_reg = 0x21248,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21248,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_icp_0_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_icp_0_clk = {
	.halt_reg = 0x21210,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21210,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_icp_0_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_icp_0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_icp_1_ahb_clk = {
	.halt_reg = 0x2124c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2124c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_icp_1_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_icp_1_clk = {
	.halt_reg = 0x21238,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21238,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_icp_1_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_icp_1_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ife_lite_ahb_clk = {
	.halt_reg = 0x2119c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2119c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ife_lite_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ife_lite_clk = {
	.halt_reg = 0x2115c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2115c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ife_lite_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ife_lite_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ife_lite_cphy_rx_clk = {
	.halt_reg = 0x21198,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21198,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ife_lite_cphy_rx_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_cphy_rx_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ife_lite_csid_clk = {
	.halt_reg = 0x21188,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21188,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ife_lite_csid_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ife_lite_csid_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ipe_nps_ahb_clk = {
	.halt_reg = 0x201cc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201cc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ipe_nps_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ipe_nps_clk = {
	.halt_reg = 0x201a0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201a0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ipe_nps_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ipe_nps_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ipe_nps_fast_ahb_clk = {
	.halt_reg = 0x201d0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201d0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ipe_nps_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ipe_pps_clk = {
	.halt_reg = 0x201b4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201b4,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ipe_pps_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ipe_nps_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ipe_pps_fast_ahb_clk = {
	.halt_reg = 0x201d4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x201d4,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ipe_pps_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_jpeg_clk = {
	.halt_reg = 0x211dc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x211dc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_jpeg_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_jpeg_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_ahb_clk = {
	.halt_reg = 0x20118,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20118,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_slow_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_anchor_clk = {
	.halt_reg = 0x20148,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20148,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_anchor_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ofe_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_anchor_fast_ahb_clk = {
	.halt_reg = 0x200f8,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200f8,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_anchor_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_hdr_clk = {
	.halt_reg = 0x20158,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20158,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_hdr_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ofe_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_hdr_fast_ahb_clk = {
	.halt_reg = 0x200fc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200fc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_hdr_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_main_clk = {
	.halt_reg = 0x20134,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x20134,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_ofe_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_ofe_main_fast_ahb_clk = {
	.halt_reg = 0x200f4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x200f4,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_ofe_main_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_qdss_debug_clk = {
	.halt_reg = 0x2132c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2132c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_qdss_debug_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_qdss_debug_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_qdss_debug_xo_clk = {
	.halt_reg = 0x21330,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21330,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_qdss_debug_xo_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_0_bayer_clk = {
	.halt_reg = 0x21044,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21044,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_0_bayer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_0_bayer_fast_ahb_clk = {
	.halt_reg = 0x21060,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21060,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_0_bayer_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_0_main_clk = {
	.halt_reg = 0x21030,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21030,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_0_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_0_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_0_main_fast_ahb_clk = {
	.halt_reg = 0x2105c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2105c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_0_main_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_1_bayer_clk = {
	.halt_reg = 0x210c0,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x210c0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_1_bayer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_1_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_1_bayer_fast_ahb_clk = {
	.halt_reg = 0x210dc,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x210dc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_1_bayer_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_1_main_clk = {
	.halt_reg = 0x210ac,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x210ac,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_1_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_1_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_1_main_fast_ahb_clk = {
	.halt_reg = 0x210d8,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x210d8,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_1_main_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_2_bayer_clk = {
	.halt_reg = 0x21124,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21124,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_2_bayer_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_2_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_2_bayer_fast_ahb_clk = {
	.halt_reg = 0x21140,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21140,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_2_bayer_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_2_main_clk = {
	.halt_reg = 0x21110,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21110,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_2_main_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_tfe_2_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tfe_2_main_fast_ahb_clk = {
	.halt_reg = 0x2113c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x2113c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tfe_2_main_fast_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_fast_ahb_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch cam_cc_tracenoc_tpdm_1_cmb_clk = {
	.halt_reg = 0x21394,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x21394,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "cam_cc_tracenoc_tpdm_1_cmb_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&cam_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_regmap *cam_cc_canoe_clocks[] = {
	[CAM_CC_CAM_TOP_AHB_CLK] = &cam_cc_cam_top_ahb_clk.clkr,
	[CAM_CC_CAM_TOP_FAST_AHB_CLK] = &cam_cc_cam_top_fast_ahb_clk.clkr,
	[CAM_CC_CAMNOC_NRT_AXI_CLK] = &cam_cc_camnoc_nrt_axi_clk.clkr,
	[CAM_CC_CAMNOC_NRT_CRE_CLK] = &cam_cc_camnoc_nrt_cre_clk.clkr,
	[CAM_CC_CAMNOC_NRT_IPE_NPS_CLK] = &cam_cc_camnoc_nrt_ipe_nps_clk.clkr,
	[CAM_CC_CAMNOC_NRT_OFE_MAIN_CLK] = &cam_cc_camnoc_nrt_ofe_main_clk.clkr,
	[CAM_CC_CAMNOC_RT_AXI_CLK] = &cam_cc_camnoc_rt_axi_clk.clkr,
	[CAM_CC_CAMNOC_RT_AXI_CLK_SRC] = &cam_cc_camnoc_rt_axi_clk_src.clkr,
	[CAM_CC_CAMNOC_RT_IFE_LITE_CLK] = &cam_cc_camnoc_rt_ife_lite_clk.clkr,
	[CAM_CC_CAMNOC_RT_TFE_0_MAIN_CLK] = &cam_cc_camnoc_rt_tfe_0_main_clk.clkr,
	[CAM_CC_CAMNOC_RT_TFE_1_MAIN_CLK] = &cam_cc_camnoc_rt_tfe_1_main_clk.clkr,
	[CAM_CC_CAMNOC_RT_TFE_2_MAIN_CLK] = &cam_cc_camnoc_rt_tfe_2_main_clk.clkr,
	[CAM_CC_CAMNOC_XO_CLK] = &cam_cc_camnoc_xo_clk.clkr,
	[CAM_CC_CCI_0_CLK] = &cam_cc_cci_0_clk.clkr,
	[CAM_CC_CCI_0_CLK_SRC] = &cam_cc_cci_0_clk_src.clkr,
	[CAM_CC_CCI_1_CLK] = &cam_cc_cci_1_clk.clkr,
	[CAM_CC_CCI_1_CLK_SRC] = &cam_cc_cci_1_clk_src.clkr,
	[CAM_CC_CCI_2_CLK] = &cam_cc_cci_2_clk.clkr,
	[CAM_CC_CCI_2_CLK_SRC] = &cam_cc_cci_2_clk_src.clkr,
	[CAM_CC_CORE_AHB_CLK] = &cam_cc_core_ahb_clk.clkr,
	[CAM_CC_CPHY_RX_CLK_SRC] = &cam_cc_cphy_rx_clk_src.clkr,
	[CAM_CC_CRE_AHB_CLK] = &cam_cc_cre_ahb_clk.clkr,
	[CAM_CC_CRE_CLK] = &cam_cc_cre_clk.clkr,
	[CAM_CC_CRE_CLK_SRC] = &cam_cc_cre_clk_src.clkr,
	[CAM_CC_CSI0PHYTIMER_CLK] = &cam_cc_csi0phytimer_clk.clkr,
	[CAM_CC_CSI0PHYTIMER_CLK_SRC] = &cam_cc_csi0phytimer_clk_src.clkr,
	[CAM_CC_CSI1PHYTIMER_CLK] = &cam_cc_csi1phytimer_clk.clkr,
	[CAM_CC_CSI1PHYTIMER_CLK_SRC] = &cam_cc_csi1phytimer_clk_src.clkr,
	[CAM_CC_CSI2PHYTIMER_CLK] = &cam_cc_csi2phytimer_clk.clkr,
	[CAM_CC_CSI2PHYTIMER_CLK_SRC] = &cam_cc_csi2phytimer_clk_src.clkr,
	[CAM_CC_CSI3PHYTIMER_CLK] = &cam_cc_csi3phytimer_clk.clkr,
	[CAM_CC_CSI3PHYTIMER_CLK_SRC] = &cam_cc_csi3phytimer_clk_src.clkr,
	[CAM_CC_CSI4PHYTIMER_CLK] = &cam_cc_csi4phytimer_clk.clkr,
	[CAM_CC_CSI4PHYTIMER_CLK_SRC] = &cam_cc_csi4phytimer_clk_src.clkr,
	[CAM_CC_CSI5PHYTIMER_CLK] = &cam_cc_csi5phytimer_clk.clkr,
	[CAM_CC_CSI5PHYTIMER_CLK_SRC] = &cam_cc_csi5phytimer_clk_src.clkr,
	[CAM_CC_CSID_CLK] = &cam_cc_csid_clk.clkr,
	[CAM_CC_CSID_CLK_SRC] = &cam_cc_csid_clk_src.clkr,
	[CAM_CC_CSID_CSIPHY_RX_CLK] = &cam_cc_csid_csiphy_rx_clk.clkr,
	[CAM_CC_CSIPHY0_CLK] = &cam_cc_csiphy0_clk.clkr,
	[CAM_CC_CSIPHY1_CLK] = &cam_cc_csiphy1_clk.clkr,
	[CAM_CC_CSIPHY2_CLK] = &cam_cc_csiphy2_clk.clkr,
	[CAM_CC_CSIPHY3_CLK] = &cam_cc_csiphy3_clk.clkr,
	[CAM_CC_CSIPHY4_CLK] = &cam_cc_csiphy4_clk.clkr,
	[CAM_CC_CSIPHY5_CLK] = &cam_cc_csiphy5_clk.clkr,
	[CAM_CC_FAST_AHB_CLK_SRC] = &cam_cc_fast_ahb_clk_src.clkr,
	[CAM_CC_ICP_0_AHB_CLK] = &cam_cc_icp_0_ahb_clk.clkr,
	[CAM_CC_ICP_0_CLK] = &cam_cc_icp_0_clk.clkr,
	[CAM_CC_ICP_0_CLK_SRC] = &cam_cc_icp_0_clk_src.clkr,
	[CAM_CC_ICP_1_AHB_CLK] = &cam_cc_icp_1_ahb_clk.clkr,
	[CAM_CC_ICP_1_CLK] = &cam_cc_icp_1_clk.clkr,
	[CAM_CC_ICP_1_CLK_SRC] = &cam_cc_icp_1_clk_src.clkr,
	[CAM_CC_IFE_LITE_AHB_CLK] = &cam_cc_ife_lite_ahb_clk.clkr,
	[CAM_CC_IFE_LITE_CLK] = &cam_cc_ife_lite_clk.clkr,
	[CAM_CC_IFE_LITE_CLK_SRC] = &cam_cc_ife_lite_clk_src.clkr,
	[CAM_CC_IFE_LITE_CPHY_RX_CLK] = &cam_cc_ife_lite_cphy_rx_clk.clkr,
	[CAM_CC_IFE_LITE_CSID_CLK] = &cam_cc_ife_lite_csid_clk.clkr,
	[CAM_CC_IFE_LITE_CSID_CLK_SRC] = &cam_cc_ife_lite_csid_clk_src.clkr,
	[CAM_CC_IPE_NPS_AHB_CLK] = &cam_cc_ipe_nps_ahb_clk.clkr,
	[CAM_CC_IPE_NPS_CLK] = &cam_cc_ipe_nps_clk.clkr,
	[CAM_CC_IPE_NPS_CLK_SRC] = &cam_cc_ipe_nps_clk_src.clkr,
	[CAM_CC_IPE_NPS_FAST_AHB_CLK] = &cam_cc_ipe_nps_fast_ahb_clk.clkr,
	[CAM_CC_IPE_PPS_CLK] = &cam_cc_ipe_pps_clk.clkr,
	[CAM_CC_IPE_PPS_FAST_AHB_CLK] = &cam_cc_ipe_pps_fast_ahb_clk.clkr,
	[CAM_CC_JPEG_CLK] = &cam_cc_jpeg_clk.clkr,
	[CAM_CC_JPEG_CLK_SRC] = &cam_cc_jpeg_clk_src.clkr,
	[CAM_CC_OFE_AHB_CLK] = &cam_cc_ofe_ahb_clk.clkr,
	[CAM_CC_OFE_ANCHOR_CLK] = &cam_cc_ofe_anchor_clk.clkr,
	[CAM_CC_OFE_ANCHOR_FAST_AHB_CLK] = &cam_cc_ofe_anchor_fast_ahb_clk.clkr,
	[CAM_CC_OFE_CLK_SRC] = &cam_cc_ofe_clk_src.clkr,
	[CAM_CC_OFE_HDR_CLK] = &cam_cc_ofe_hdr_clk.clkr,
	[CAM_CC_OFE_HDR_FAST_AHB_CLK] = &cam_cc_ofe_hdr_fast_ahb_clk.clkr,
	[CAM_CC_OFE_MAIN_CLK] = &cam_cc_ofe_main_clk.clkr,
	[CAM_CC_OFE_MAIN_FAST_AHB_CLK] = &cam_cc_ofe_main_fast_ahb_clk.clkr,
	[CAM_CC_PLL0] = &cam_cc_pll0.clkr,
	[CAM_CC_PLL0_OUT_EVEN] = &cam_cc_pll0_out_even.clkr,
	[CAM_CC_PLL0_OUT_ODD] = &cam_cc_pll0_out_odd.clkr,
	[CAM_CC_PLL1] = &cam_cc_pll1.clkr,
	[CAM_CC_PLL1_OUT_EVEN] = &cam_cc_pll1_out_even.clkr,
	[CAM_CC_PLL2] = &cam_cc_pll2.clkr,
	[CAM_CC_PLL2_OUT_EVEN] = &cam_cc_pll2_out_even.clkr,
	[CAM_CC_PLL3] = &cam_cc_pll3.clkr,
	[CAM_CC_PLL3_OUT_EVEN] = &cam_cc_pll3_out_even.clkr,
	[CAM_CC_PLL4] = &cam_cc_pll4.clkr,
	[CAM_CC_PLL4_OUT_EVEN] = &cam_cc_pll4_out_even.clkr,
	[CAM_CC_PLL5] = &cam_cc_pll5.clkr,
	[CAM_CC_PLL5_OUT_EVEN] = &cam_cc_pll5_out_even.clkr,
	[CAM_CC_PLL6] = &cam_cc_pll6.clkr,
	[CAM_CC_PLL6_OUT_EVEN] = &cam_cc_pll6_out_even.clkr,
	[CAM_CC_PLL6_OUT_ODD] = &cam_cc_pll6_out_odd.clkr,
	[CAM_CC_PLL7] = &cam_cc_pll7.clkr,
	[CAM_CC_PLL7_OUT_EVEN] = &cam_cc_pll7_out_even.clkr,
	[CAM_CC_QDSS_DEBUG_CLK] = &cam_cc_qdss_debug_clk.clkr,
	[CAM_CC_QDSS_DEBUG_CLK_SRC] = &cam_cc_qdss_debug_clk_src.clkr,
	[CAM_CC_QDSS_DEBUG_XO_CLK] = &cam_cc_qdss_debug_xo_clk.clkr,
	[CAM_CC_SLOW_AHB_CLK_SRC] = &cam_cc_slow_ahb_clk_src.clkr,
	[CAM_CC_TFE_0_BAYER_CLK] = &cam_cc_tfe_0_bayer_clk.clkr,
	[CAM_CC_TFE_0_BAYER_FAST_AHB_CLK] = &cam_cc_tfe_0_bayer_fast_ahb_clk.clkr,
	[CAM_CC_TFE_0_CLK_SRC] = &cam_cc_tfe_0_clk_src.clkr,
	[CAM_CC_TFE_0_MAIN_CLK] = &cam_cc_tfe_0_main_clk.clkr,
	[CAM_CC_TFE_0_MAIN_FAST_AHB_CLK] = &cam_cc_tfe_0_main_fast_ahb_clk.clkr,
	[CAM_CC_TFE_1_BAYER_CLK] = &cam_cc_tfe_1_bayer_clk.clkr,
	[CAM_CC_TFE_1_BAYER_FAST_AHB_CLK] = &cam_cc_tfe_1_bayer_fast_ahb_clk.clkr,
	[CAM_CC_TFE_1_CLK_SRC] = &cam_cc_tfe_1_clk_src.clkr,
	[CAM_CC_TFE_1_MAIN_CLK] = &cam_cc_tfe_1_main_clk.clkr,
	[CAM_CC_TFE_1_MAIN_FAST_AHB_CLK] = &cam_cc_tfe_1_main_fast_ahb_clk.clkr,
	[CAM_CC_TFE_2_BAYER_CLK] = &cam_cc_tfe_2_bayer_clk.clkr,
	[CAM_CC_TFE_2_BAYER_FAST_AHB_CLK] = &cam_cc_tfe_2_bayer_fast_ahb_clk.clkr,
	[CAM_CC_TFE_2_CLK_SRC] = &cam_cc_tfe_2_clk_src.clkr,
	[CAM_CC_TFE_2_MAIN_CLK] = &cam_cc_tfe_2_main_clk.clkr,
	[CAM_CC_TFE_2_MAIN_FAST_AHB_CLK] = &cam_cc_tfe_2_main_fast_ahb_clk.clkr,
	[CAM_CC_TRACENOC_TPDM_1_CMB_CLK] = &cam_cc_tracenoc_tpdm_1_cmb_clk.clkr,
	[CAM_CC_XO_CLK_SRC] = &cam_cc_xo_clk_src.clkr,
};

static struct gdsc cam_cc_titan_top_gdsc = {
	.gdscr = 0x21334,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_titan_top_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.supply = "vdd_mm_mxc_voter",
	.path_name = "cam-to-ddr",
};

static struct gdsc cam_cc_ipe_0_gdsc = {
	.gdscr = 0x20174,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_ipe_0_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.parent = &cam_cc_titan_top_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc cam_cc_ofe_gdsc = {
	.gdscr = 0x200c8,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_ofe_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.parent = &cam_cc_titan_top_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc cam_cc_tfe_0_gdsc = {
	.gdscr = 0x21004,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_tfe_0_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.parent = &cam_cc_titan_top_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc cam_cc_tfe_1_gdsc = {
	.gdscr = 0x21080,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_tfe_1_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.parent = &cam_cc_titan_top_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc cam_cc_tfe_2_gdsc = {
	.gdscr = 0x210e4,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0xf,
	.pd = {
		.name = "cam_cc_tfe_2_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.parent = &cam_cc_titan_top_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc *cam_cc_canoe_gdscs[] = {
	[CAM_CC_IPE_0_GDSC] = &cam_cc_ipe_0_gdsc,
	[CAM_CC_OFE_GDSC] = &cam_cc_ofe_gdsc,
	[CAM_CC_TFE_0_GDSC] = &cam_cc_tfe_0_gdsc,
	[CAM_CC_TFE_1_GDSC] = &cam_cc_tfe_1_gdsc,
	[CAM_CC_TFE_2_GDSC] = &cam_cc_tfe_2_gdsc,
	[CAM_CC_TITAN_TOP_GDSC] = &cam_cc_titan_top_gdsc,
};

static const struct qcom_reset_map cam_cc_canoe_resets[] = {
	[CAM_CC_DRV_BCR] = { 0x2138c },
	[CAM_CC_ICP_BCR] = { 0x211f4 },
	[CAM_CC_IPE_0_BCR] = { 0x20170 },
	[CAM_CC_OFE_BCR] = { 0x200c4 },
	[CAM_CC_QDSS_DEBUG_BCR] = { 0x21310 },
	[CAM_CC_TFE_0_BCR] = { 0x21000 },
	[CAM_CC_TFE_1_BCR] = { 0x2107c },
	[CAM_CC_TFE_2_BCR] = { 0x210e0 },
};

static const struct regmap_config cam_cc_canoe_regmap_config = {
	.reg_bits = 32,
	.reg_stride = 4,
	.val_bits = 32,
	.max_register = 0x2601c,
	.fast_io = true,
};

static const struct canoe_rate_limit pll0_limits[] = {
	{ 621000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D2 },
	{ 1600000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 2000000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 2500000000, RPMH_REGULATOR_LEVEL_TURBO },
};

static const struct canoe_rate_limit camnoc_rt_axi_limits[] = {
	{ 200000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 300000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 400000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 480000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
};

static const struct canoe_rate_limit cci_0_limits[] = {
	{ 37500000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
};

static const struct canoe_rate_limit cphy_rx_limits[] = {
	{ 266666667, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 400000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 480000000, RPMH_REGULATOR_LEVEL_SVS },
};

static const struct canoe_rate_limit cre_limits[] = {
	{ 137142857, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 200000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 400000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 480000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 600000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit csi0phytimer_limits[] = {
	{ 400000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
};

static const struct canoe_rate_limit fast_ahb_limits[] = {
	{ 213333333, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 300000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 400000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit icp_0_limits[] = {
	{ 500000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 600000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 740000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 875000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 1000000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit ipe_nps_limits[] = {
	{ 332500000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 475000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 575000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 675000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 825000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit ofe_limits[] = {
	{ 338800000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 484000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 586000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 688000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 841000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit qdss_debug_limits[] = {
	{ 40000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 60000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 120000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 240000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
};

static const struct canoe_rate_limit slow_ahb_limits[] = {
	{ 56470588, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 80000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
};

static const struct canoe_rate_limit tfe_0_limits[] = {
	{ 360280000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 480000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 630000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 716000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 833000000, RPMH_REGULATOR_LEVEL_NOM },
};

static const struct canoe_rate_limit xo_limits[] = {
	{ 19200000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
};

static struct canoe_vdd_clock cam_votes[] = {
	CANOE_VOTE(cam_cc_pll0, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll1, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll2, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll3, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll4, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll5, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll6, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_pll7, BIT(CANOE_MXC), pll0_limits),
	CANOE_VOTE(cam_cc_camnoc_rt_axi_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), camnoc_rt_axi_limits),
	CANOE_VOTE(cam_cc_cci_0_clk_src, BIT(CANOE_CX), cci_0_limits),
	CANOE_VOTE(cam_cc_cci_1_clk_src, BIT(CANOE_CX), cci_0_limits),
	CANOE_VOTE(cam_cc_cci_2_clk_src, BIT(CANOE_CX), cci_0_limits),
	CANOE_VOTE(cam_cc_cphy_rx_clk_src, BIT(CANOE_CX) | BIT(CANOE_MX) | BIT(CANOE_MXC), cphy_rx_limits),
	CANOE_VOTE(cam_cc_cre_clk_src, BIT(CANOE_CX), cre_limits),
	CANOE_VOTE(cam_cc_csi0phytimer_clk_src, BIT(CANOE_MXC), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csi1phytimer_clk_src, BIT(CANOE_MXC), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csi2phytimer_clk_src, BIT(CANOE_MX), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csi3phytimer_clk_src, BIT(CANOE_MXC), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csi4phytimer_clk_src, BIT(CANOE_MX), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csi5phytimer_clk_src, BIT(CANOE_MXC), csi0phytimer_limits),
	CANOE_VOTE(cam_cc_csid_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), cphy_rx_limits),
	CANOE_VOTE(cam_cc_fast_ahb_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), fast_ahb_limits),
	CANOE_VOTE(cam_cc_icp_0_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), icp_0_limits),
	CANOE_VOTE(cam_cc_icp_1_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), icp_0_limits),
	CANOE_VOTE(cam_cc_ife_lite_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), cphy_rx_limits),
	CANOE_VOTE(cam_cc_ife_lite_csid_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), cphy_rx_limits),
	CANOE_VOTE(cam_cc_ipe_nps_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), ipe_nps_limits),
	CANOE_VOTE(cam_cc_jpeg_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), cre_limits),
	CANOE_VOTE(cam_cc_ofe_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), ofe_limits),
	CANOE_VOTE(cam_cc_qdss_debug_clk_src, BIT(CANOE_CX), qdss_debug_limits),
	CANOE_VOTE(cam_cc_slow_ahb_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), slow_ahb_limits),
	CANOE_VOTE(cam_cc_tfe_0_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), tfe_0_limits),
	CANOE_VOTE(cam_cc_tfe_1_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), tfe_0_limits),
	CANOE_VOTE(cam_cc_tfe_2_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), tfe_0_limits),
	CANOE_VOTE(cam_cc_xo_clk_src, BIT(CANOE_CX), xo_limits),
};

static const struct canoe_supplies canoe_supplies = {
	.names = { [CANOE_CX] = "vdd_mm", [CANOE_MX] = "vdd_mx", [CANOE_MXC] = "vdd_mxc" },
	.handoff_level = RPMH_REGULATOR_LEVEL_NOM,
	.handoff_rail = { [CANOE_MX] = RPMH_REGULATOR_LEVEL_SVS },
	.clks = cam_cc_canoe_clocks,
	.nclks = ARRAY_SIZE(cam_cc_canoe_clocks),
	.votes = cam_votes,
	.nvotes = ARRAY_SIZE(cam_votes),
};

/* The process calibration L value can request more voltage than the output rate. */
static int cam_pll_prepare(struct clk_hw *hw)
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
	if (pll == &cam_cc_pll0)
		ret = clk_alpha_pll_reset_lucid_evo_ops.enable(hw);
	else
		ret = clk_alpha_pll_reset_lucid_evo_ops.prepare(hw);
	/* A failed downvote retains the higher calibration corner. */
	if (canoe_set_vote(vote, saved))
		pr_warn_ratelimited("camcc: retained calibration voltage for %s\n",
				    clk_hw_get_name(hw));
	return ret;
}

struct cam_crm_clock {
	struct clk_rcg2 *rcg;
	u8 vcd;
	unsigned long rate;
};

static struct cam_crm_clock cam_crm_clocks[] = {
	{ &cam_cc_camnoc_rt_axi_clk_src, 8 },
	{ &cam_cc_cphy_rx_clk_src, 7 },
	{ &cam_cc_csid_clk_src, 6 },
	{ &cam_cc_tfe_0_clk_src, 0 },
	{ &cam_cc_tfe_1_clk_src, 1 },
	{ &cam_cc_tfe_2_clk_src, 2 },
};

static struct regmap *cam_crmc;

static unsigned long cam_pll_ro_recalc(struct clk_hw *hw, unsigned long parent)
{
	return clk_alpha_pll_taycan_eko_t_ops.recalc_rate(hw, parent);
}

static unsigned long cam_postdiv_ro_recalc(struct clk_hw *hw, unsigned long parent)
{
	return clk_alpha_pll_postdiv_taycan_eko_t_ops.recalc_rate(hw, parent);
}

static const struct clk_ops cam_pll_ro_ops = { .recalc_rate = cam_pll_ro_recalc };
static const struct clk_ops cam_postdiv_ro_ops = { .recalc_rate = cam_postdiv_ro_recalc };

static struct cam_crm_clock *cam_crm_clock(struct clk_hw *hw)
{
	while (hw) {
		for (size_t i = 0; i < ARRAY_SIZE(cam_crm_clocks); i++)
			if (&cam_crm_clocks[i].rcg->clkr.hw == hw)
				return &cam_crm_clocks[i];
		hw = clk_hw_get_parent(hw);
	}
	return NULL;
}

/* L and alpha describe the PLL before the fixed output divider. */
static unsigned long cam_lut_parent(struct clk_hw *parent, u32 pll)
{
	static struct clk_alpha_pll_postdiv * const divs[] = {
		&cam_cc_pll0_out_even, &cam_cc_pll0_out_odd, &cam_cc_pll1_out_even,
		&cam_cc_pll2_out_even, &cam_cc_pll3_out_even, &cam_cc_pll4_out_even,
		&cam_cc_pll5_out_even, &cam_cc_pll6_out_even, &cam_cc_pll6_out_odd,
		&cam_cc_pll7_out_even,
	};
	struct clk_hw *vco = parent;
	unsigned long xo, rate;

	if (!(pll & 0xff))
		return clk_hw_get_rate(parent);
	for (size_t i = 0; i < ARRAY_SIZE(divs); i++)
		if (parent == &divs[i]->clkr.hw) {
			vco = clk_hw_get_parent(parent);
			break;
		}
	if (!vco || !clk_hw_get_parent(vco))
		return 0;
	xo = clk_hw_get_rate(clk_hw_get_parent(vco));
	rate = xo * (pll & 0xff) + ((xo * (pll >> 16)) >> 16);
	return vco == parent ? rate : cam_postdiv_ro_recalc(parent, rate);
}

/* Level zero parks the RCG. The first repeated/decreasing entry ends the LUT. */
static int cam_crm_level(struct cam_crm_clock *clock, unsigned long request,
			 unsigned long *rounded, struct clk_rate_request *req)
{
	struct clk_rcg2 *rcg = clock->rcg;
	struct clk_hw *hw = &rcg->clkr.hw;
	struct device *dev = clk_hw_get_dev(hw);
	unsigned long prev = 0, parent_rate = 0;
	struct clk_hw *parent = NULL;
	int last_level = 0;
	int ret, level;

	*rounded = 0;
	if (!request)
		return 0;
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;
	for (level = 1; level < 8; level++) {
		unsigned int index, base = clock->vcd * 0x210 + level * 0x18;
		unsigned long rate, prate;
		struct clk_hw *p;
		u32 cfg, pll;

		ret = regmap_read(cam_crmc, base + 0x150, &cfg);
		if (ret)
			break;
		ret = regmap_read(cam_crmc, base + 0x154, &pll);
		if (ret)
			break;
		for (index = 0; index < clk_hw_get_num_parents(hw); index++)
			if (rcg->parent_map[index].cfg == FIELD_GET(GENMASK(10, 8), cfg))
				break;
		if (index == clk_hw_get_num_parents(hw)) {
			ret = -EINVAL;
			break;
		}
		p = clk_hw_get_parent_by_index(hw, index);
		if (!p) {
			ret = -EPROBE_DEFER;
			break;
		}
		prate = cam_lut_parent(p, pll);
		if (!prate) {
			ret = -EINVAL;
			break;
		}
		rate = DIV_ROUND_UP(prate * 2, ((cfg & 31) ?: 1) + 1);
		if (rate <= prev)
			break;
		prev = rate;
		parent = p;
		parent_rate = prate;
		last_level = level;
		if (rate >= request) {
			*rounded = rate;
			ret = level;
			break;
		}
	}
	if (ret < 0)
		goto out;
	if (!last_level) {
		ret = -ERANGE;
		goto out;
	}
	/* clk_round_rate(ULONG_MAX) queries the highest usable MMRM corner. */
	if (!*rounded)
		*rounded = prev;
	if (req) {
		struct clk_rate_request parent_req;

		/* clk_hw_round_rate() hides provider errors by returning zero. */
		clk_hw_init_rate_request(parent, &parent_req, parent_rate);
		ret = __clk_determine_rate(parent, &parent_req);
		if (ret)
			goto out;
		if (!parent_req.rate) {
			ret = -ERANGE;
			goto out;
		}
		/* CRM selects the hardware mux, but CCF must track its LUT parent
		 * to prepare the PLL before cam_prepare() submits the active vote.
		 * Keeping the boot XO parent can leave CAMNOC waiting for a stopped
		 * PLL, especially at LOW_SVS_D1 where AHB clocks use PLL6.
		 */
		req->best_parent_hw = parent;
		req->best_parent_rate = parent_req.rate;
	}
	ret = last_level;
out:
	pm_runtime_put(dev);
	return ret;
}

static int cam_vote_bw(enum crm_drv_type type, u32 client, u32 node, u32 state,
		       unsigned long ab, unsigned long ib)
{
	const struct device *crm = crm_get_device("cam_crm");
	struct crm_cmd cmd = {
		.resource_idx = node, .pwr_state.hw = state, .wait = true,
	};

	if (IS_ERR_OR_NULL(crm))
		return -EPROBE_DEFER;
	if (node >= 2 || ab / HZ_PER_MHZ > BCM_TCS_CMD_VOTE_MASK ||
	    ib / HZ_PER_MHZ > BCM_TCS_CMD_VOTE_MASK)
		return -ERANGE;
	cmd.data = BCM_TCS_CMD(1, 1, ab / HZ_PER_MHZ, ib / HZ_PER_MHZ);
	return crm_write_bw_vote(crm, type, client, &cmd);
}

int qcom_camcc_set_bw(struct clk *clk, enum crm_drv_type type, u32 client,
		      u32 node, u32 state, unsigned long ab, unsigned long ib)
{
	struct cam_crm_clock *clock;

	if (IS_ERR_OR_NULL(clk))
		return -EINVAL;
	clock = cam_crm_clock(__clk_get_hw(clk));
	if (!clock || clock->vcd != 8)
		return -EINVAL;
	return cam_vote_bw(type, client, node, state, ab, ib);
}
EXPORT_SYMBOL_GPL(qcom_camcc_set_bw);

static int cam_vote(struct cam_crm_clock *clock, enum crm_drv_type type,
		    u32 client, u32 state, unsigned long rate)
{
	const struct device *crm;
	struct crm_cmd cmd = {
		.resource_idx = clock->vcd, .pwr_state.hw = state, .wait = true,
	};
	unsigned long rounded;
	int level;

	if (clock->vcd == 8)
		return cam_vote_bw(type, client, 0, state, 0, rate);
	crm = crm_get_device("cam_crm");
	if (IS_ERR_OR_NULL(crm))
		return -EPROBE_DEFER;
	level = cam_crm_level(clock, rate, &rounded, NULL);
	if (level < 0)
		return level;
	cmd.data = level;
	return crm_write_perf_ol(crm, type, client, &cmd);
}

int qcom_clk_crm_set_rate(struct clk *clk, enum crm_drv_type type, u32 client,
			  u32 state, unsigned long rate)
{
	struct cam_crm_clock *clock;

	if (IS_ERR_OR_NULL(clk))
		return -EINVAL;
	clock = cam_crm_clock(__clk_get_hw(clk));
	if (!clock)
		return -EOPNOTSUPP;
	/* The explicit CRM API expresses average bandwidth; CCF votes peak bandwidth. */
	if (clock->vcd == 8)
		return cam_vote_bw(type, client, 0, state, rate, 0);
	return cam_vote(clock, type, client, state, rate);
}
EXPORT_SYMBOL_GPL(qcom_clk_crm_set_rate);

int qcom_clk_get_voltage(struct clk *clk, unsigned long rate)
{
	struct clk_hw *hw;

	if (IS_ERR_OR_NULL(clk))
		return -EINVAL;
	for (hw = __clk_get_hw(clk); hw; hw = clk_hw_get_parent(hw)) {
		struct canoe_vdd_clock *vote = canoe_clock_vote(hw);
		int level;

		if (vote)
			return canoe_rate_level(vote, rate);

		/* CVP uses the same MMRM API but its clocks belong to EVACC. */
		level = qcom_canoe_eva_clk_get_voltage(hw, rate);
		if (level != -EOPNOTSUPP)
			return level;
#if IS_REACHABLE(CONFIG_SM_VIDEOCC_CANOE)
		level = qcom_canoe_video_clk_get_voltage(hw, rate);
		if (level != -EOPNOTSUPP)
			return level;
#endif
	}
	return -EOPNOTSUPP;
}
EXPORT_SYMBOL_GPL(qcom_clk_get_voltage);

static int cam_sw_vote(struct cam_crm_clock *clock, unsigned long rate,
		       unsigned long previous)
{
	int state, ret;

	for (state = CRM_ACTIVE_STATE; state <= CRM_WAKE_STATE; state++) {
		ret = cam_vote(clock, CRM_SW_DRV, 0, state, rate);
		if (ret) {
			while (state-- > CRM_ACTIVE_STATE)
				if (cam_vote(clock, CRM_SW_DRV, 0, state, previous))
					pr_err_ratelimited("camcc: cannot restore VCD %u state %d\n",
							   clock->vcd, state);
			return ret;
		}
	}
	return 0;
}

static int cam_prepare(struct clk_hw *hw)
{
	struct cam_crm_clock *clock = cam_crm_clock(hw);
	unsigned long rate = clock->rate;
	int ret;

	if (!rate && clock->vcd != 8)
		rate = 19200000;
	ret = cam_sw_vote(clock, rate, 0);

	if (!ret)
		clock->rate = rate;
	return ret;
}

static void cam_unprepare(struct clk_hw *hw)
{
	struct cam_crm_clock *clock = cam_crm_clock(hw);

	if (cam_sw_vote(clock, 0, clock->rate))
		pr_err_ratelimited("camcc: cannot release VCD %u\n", clock->vcd);
}

static int cam_set(struct clk_hw *hw, unsigned long rate, unsigned long parent)
{
	struct cam_crm_clock *clock = cam_crm_clock(hw);
	int ret = 0;

	if (clk_hw_is_prepared(hw))
		ret = cam_sw_vote(clock, rate, clock->rate);
	if (!ret)
		clock->rate = rate;
	return ret;
}

static int cam_determine(struct clk_hw *hw, struct clk_rate_request *req)
{
	unsigned long rate;
	int ret = cam_crm_level(cam_crm_clock(hw), req->rate, &rate, req);

	if (ret < 0)
		return ret;
	if (rate < req->min_rate || rate > req->max_rate)
		return -ERANGE;
	req->rate = rate;
	return 0;
}

static u8 cam_parent(struct clk_hw *hw)
{
	return clk_rcg2_ops.get_parent(hw);
}

static unsigned long cam_recalc(struct clk_hw *hw, unsigned long parent)
{
	return cam_crm_clock(hw)->rate;
}

static const struct clk_ops cam_crm_ops = {
	.prepare = cam_prepare,
	.unprepare = cam_unprepare,
	.set_rate = cam_set,
	.determine_rate = cam_determine,
	.get_parent = cam_parent,
	.recalc_rate = cam_recalc,
};

static struct qcom_cc_desc cam_cc_canoe_desc = {
	.config = &cam_cc_canoe_regmap_config,
	.clks = cam_cc_canoe_clocks,
	.num_clks = ARRAY_SIZE(cam_cc_canoe_clocks),
	.resets = cam_cc_canoe_resets,
	.num_resets = ARRAY_SIZE(cam_cc_canoe_resets),
	.driver_data = &(struct qcom_cc_driver_data) {
		.register_clk_notifiers = canoe_register_clk_notifiers,
	},
	.gdscs = cam_cc_canoe_gdscs,
	.num_gdscs = ARRAY_SIZE(cam_cc_canoe_gdscs),
};

static const struct of_device_id cam_cc_canoe_match_table[] = {
	{ .compatible = "qcom,canoe-camcc" },
	{ }
};
MODULE_DEVICE_TABLE(of, cam_cc_canoe_match_table);

struct cam_cc_runtime {
	struct clk *iface;
	struct icc_path *path;
	bool iface_enabled;
};

static int cam_cc_runtime_resume(struct device *dev)
{
	struct cam_cc_runtime *access = dev_get_drvdata(dev);
	int ret;

	ret = canoe_set_access_level(RPMH_REGULATOR_LEVEL_RETENTION);
	if (ret)
		return ret;
	ret = icc_set_bw(access->path, 0, 1);
	if (ret)
		goto drop_voltage;
	ret = clk_prepare_enable(access->iface);
	if (!ret) {
		access->iface_enabled = true;
		return 0;
	}
	if (icc_set_bw(access->path, 0, 0))
		dev_err(dev, "failed to unwind access bandwidth\n");
drop_voltage:
	if (canoe_set_access_level(0))
		dev_err(dev, "failed to unwind access voltage\n");
	return ret;
}

static int cam_cc_runtime_suspend(struct device *dev)
{
	struct cam_cc_runtime *access = dev_get_drvdata(dev);
	int ret;

	clk_disable_unprepare(access->iface);
	access->iface_enabled = false;
	ret = icc_set_bw(access->path, 0, 0);
	if (ret)
		goto restore_clock;
	ret = canoe_set_access_level(0);
	if (!ret)
		return 0;
	if (icc_set_bw(access->path, 0, 1))
		dev_err(dev, "failed to restore access bandwidth\n");
restore_clock:
	if (clk_prepare_enable(access->iface))
		dev_err(dev, "failed to restore interface clock\n");
	else
		access->iface_enabled = true;
	return ret;
}

static void cam_cc_runtime_cleanup(void *data)
{
	struct device *dev = data;
	struct cam_cc_runtime *access = dev_get_drvdata(dev);

	pm_runtime_disable(dev);
	if (access->iface_enabled) {
		clk_disable_unprepare(access->iface);
		access->iface_enabled = false;
	}
	if (icc_set_bw(access->path, 0, 0))
		dev_err(dev, "failed to release access bandwidth\n");
	if (canoe_set_access_level(0))
		dev_err(dev, "failed to release access voltage\n");
}

/*
 * CESTA owns the TFE clocks. The CRM PLLs have no software enable op to
 * turn on their outputs after probe. Match the Canoe handoff for these
 * three Taycan PLLs only: keep a live or preloaded PLL intact, including
 * its reset state. Supply both calibration fields on a cold start.
 */
static int cam_crm_pll_configure(struct regmap *map, const struct clk_alpha_pll *pll,
				 const struct alpha_pll_config *cfg)
{
	const u32 outputs = GENMASK(2, 0);
	const u32 base = pll->offset;
	const u8 *regs = pll->regs;
	const struct reg_sequence init[] = {
		{ base + regs[PLL_OFF_L_VAL], cfg->l | ((cfg->cal_l ?: 0x44U) << 16) |
					      (0x44U << 24) },
		{ base + regs[PLL_OFF_ALPHA_VAL], cfg->alpha },
		{ base + regs[PLL_OFF_CONFIG_CTL], cfg->config_ctl_val },
		{ base + regs[PLL_OFF_CONFIG_CTL_U], cfg->config_ctl_hi_val },
		{ base + regs[PLL_OFF_CONFIG_CTL_U1], cfg->config_ctl_hi1_val },
		{ base + regs[PLL_OFF_USER_CTL], cfg->user_ctl_val | outputs },
		{ base + regs[PLL_OFF_USER_CTL_U], cfg->user_ctl_hi_val },
	};
	u32 l, mode, op;
	int ret;

	ret = regmap_update_bits(map, base + regs[PLL_OFF_USER_CTL], outputs, outputs);
	if (ret)
		return ret;
	ret = regmap_read(map, base + regs[PLL_OFF_L_VAL], &l);
	if (ret || (l & GENMASK(15, 0)))
		return ret;
	ret = regmap_read(map, base, &mode);
	if (ret)
		return ret;
	ret = regmap_read(map, base + regs[PLL_OFF_OPMODE], &op);
	if (ret || (op & mode & BIT(0)))
		return ret;

	ret = regmap_multi_reg_write(map, init, ARRAY_SIZE(init));
	if (ret)
		return ret;
	/* Leave OPMODE and RESET_N to the hardware sequencer. */
	return regmap_update_bits(map, base, BIT(0), 0);
}

static int cam_cc_canoe_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct cam_cc_runtime *access;
	struct regmap *regmap;
	int ret;

	regmap = qcom_cc_map(pdev, &cam_cc_canoe_desc);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);

	cam_crmc = syscon_regmap_lookup_by_phandle(dev->of_node, "qcom,cam_crm-crmc");
	if (IS_ERR(cam_crmc))
		return dev_err_probe(dev, PTR_ERR(cam_crmc), "CRM clock table\n");
	access = devm_kzalloc(dev, sizeof(*access), GFP_KERNEL);
	if (!access)
		return -ENOMEM;
	access->path = devm_of_icc_get(dev, "cam-to-ddr");
	if (IS_ERR(access->path))
		return dev_err_probe(dev, PTR_ERR(access->path), "CAMCC access interconnect\n");
	access->iface = devm_clk_get(dev, "iface");
	if (IS_ERR(access->iface))
		return dev_err_probe(dev, PTR_ERR(access->iface), "interface clock\n");
	dev_set_drvdata(dev, access);
	cam_reset_pll_ops = clk_alpha_pll_reset_lucid_evo_ops;
	cam_reset_pll_ops.prepare = cam_pll_prepare;
	/* PLL0 must keep running from prepare until unprepare. */
	cam_pll0_ops = cam_reset_pll_ops;
	cam_pll0_ops.unprepare = cam_reset_pll_ops.disable;
	cam_pll0_ops.enable = NULL;
	cam_pll0_ops.disable = NULL;

	ret = canoe_init_voltage(dev, regmap);
	if (ret)
		return ret;
	pm_runtime_enable(dev);
	ret = devm_add_action_or_reset(dev, cam_cc_runtime_cleanup, dev);
	if (ret)
		return ret;
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;

	for (size_t i = 0; i < ARRAY_SIZE(cam_crm_clocks); i++)
		cam_crm_clocks[i].rate = 0;

	clk_taycan_eko_t_pll_configure(&cam_cc_pll0, regmap, &cam_cc_pll0_config);
	clk_taycan_eko_t_pll_configure(&cam_cc_pll1, regmap, &cam_cc_pll1_config);
	clk_taycan_eko_t_pll_configure(&cam_cc_pll2, regmap, &cam_cc_pll2_config);
	ret = cam_crm_pll_configure(regmap, &cam_cc_pll3, &cam_cc_pll3_config);
	if (ret)
		goto err;
	ret = cam_crm_pll_configure(regmap, &cam_cc_pll4, &cam_cc_pll4_config);
	if (ret)
		goto err;
	ret = cam_crm_pll_configure(regmap, &cam_cc_pll5, &cam_cc_pll5_config);
	if (ret)
		goto err;
	clk_taycan_eko_t_pll_configure(&cam_cc_pll6, regmap, &cam_cc_pll6_config);
	clk_taycan_eko_t_pll_configure(&cam_cc_pll7, regmap, &cam_cc_pll7_config);

	/*
	 * Keep clocks always enabled:
	 *	cam_cc_camnoc_dcd_xo_clk
	 *	cam_cc_drv_ahb_clk
	 *	cam_cc_drv_xo_clk
	 *	cam_cc_gdsc_clk
	 *	cam_cc_sleep_clk
	 */
	static const u32 always_on[] = { 0x21308, 0x21398, 0x21390, 0x21364, 0x21368 };

	for (size_t i = 0; i < ARRAY_SIZE(always_on); i++) {
		ret = regmap_update_bits(regmap, always_on[i], BIT(0), BIT(0));
		if (ret)
			goto err;
	}
	ret = regmap_write(regmap, 0x212f4, 0xc1);
	if (ret)
		goto err;

	ret = qcom_cc_really_probe(&pdev->dev, &cam_cc_canoe_desc, regmap);
	if (ret) {
		dev_err_probe(&pdev->dev, ret, "Failed to register CAM CC clocks\n");
		goto err;
	}

	dev_info(&pdev->dev, "Registered CAM CC clocks\n");

err:
	pm_runtime_put_sync(&pdev->dev);

	return ret;
}

static const struct dev_pm_ops cam_cc_canoe_pm_ops = {
	SET_RUNTIME_PM_OPS(cam_cc_runtime_suspend, cam_cc_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend,
				pm_runtime_force_resume)
};

static struct platform_driver cam_cc_canoe_driver = {
	.probe = cam_cc_canoe_probe,
	.driver = {
		.name = "camcc-canoe",
		.of_match_table = cam_cc_canoe_match_table,
		.sync_state = canoe_release_handoff,
		.pm = &cam_cc_canoe_pm_ops,
	},
};

module_platform_driver(cam_cc_canoe_driver);

MODULE_DESCRIPTION("QTI CAMCC CANOE Driver");
MODULE_LICENSE("GPL");
