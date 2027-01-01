// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/clk.h>
#include <linux/regmap.h>

#include <dt-bindings/clock/qcom,evacc-canoe.h>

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
	P_EVA_CC_PLL0_OUT_MAIN,
};

static const struct pll_vco taycan_eko_t_vco[] = {
	{ 249600000, 2500000000, 0 },
};

/* 1050.0 MHz Configuration */
static struct alpha_pll_config eva_cc_pll0_config = {
	.l = 0x36,
	.alpha = 0xb000,
	.config_ctl_val = 0x25c400e7,
	.config_ctl_hi_val = 0x0a8062e0,
	.config_ctl_hi1_val = 0xf51dea20,
	.user_ctl_val = 0x00000008,
	.user_ctl_hi_val = 0x00000002,
};

static struct clk_alpha_pll eva_cc_pll0 = {
	.offset = 0x0,
	.vco_table = taycan_eko_t_vco,
	.num_vco = ARRAY_SIZE(taycan_eko_t_vco),
	.regs = clk_alpha_pll_regs[CLK_ALPHA_PLL_TYPE_TAYCAN_EKO_T],
	.clkr = {
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_pll0",
			.parent_data = &(const struct clk_parent_data) {
				.fw_name = "bi_tcxo",
			},
			.num_parents = 1,
			.ops = &clk_alpha_pll_reset_lucid_evo_ops,
		},
	},
};

static const struct parent_map eva_cc_parent_map_0[] = {
	{ P_BI_TCXO, 0 },
};

static const struct clk_parent_data eva_cc_parent_data_0_ao[] = {
	{ .fw_name = "bi_tcxo_ao" },
};

static const struct parent_map eva_cc_parent_map_1[] = {
	{ P_BI_TCXO, 0 },
	{ P_EVA_CC_PLL0_OUT_MAIN, 1 },
};

static const struct clk_parent_data eva_cc_parent_data_1[] = {
	{ .fw_name = "bi_tcxo" },
	{ .hw = &eva_cc_pll0.clkr.hw },
};

static const struct freq_tbl ftbl_eva_cc_ahb_clk_src[] = {
	F(19200000, P_BI_TCXO, 1, 0, 0),
	{ }
};

static struct clk_rcg2 eva_cc_ahb_clk_src = {
	.cmd_rcgr = 0x8018,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = eva_cc_parent_map_0,
	.freq_tbl = ftbl_eva_cc_ahb_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "eva_cc_ahb_clk_src",
		.parent_data = eva_cc_parent_data_0_ao,
		.num_parents = ARRAY_SIZE(eva_cc_parent_data_0_ao),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static const struct freq_tbl ftbl_eva_cc_mvs0_clk_src[] = {
	F(1050000000, P_EVA_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1200000000, P_EVA_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1350000000, P_EVA_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1500000000, P_EVA_CC_PLL0_OUT_MAIN, 1, 0, 0),
	F(1650000000, P_EVA_CC_PLL0_OUT_MAIN, 1, 0, 0),
	{ }
};

static struct clk_rcg2 eva_cc_mvs0_clk_src = {
	.cmd_rcgr = 0x8000,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = eva_cc_parent_map_1,
	.freq_tbl = ftbl_eva_cc_mvs0_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "eva_cc_mvs0_clk_src",
		.parent_data = eva_cc_parent_data_1,
		.num_parents = ARRAY_SIZE(eva_cc_parent_data_1),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},

};

static struct clk_rcg2 eva_cc_xo_clk_src = {
	.cmd_rcgr = 0x80bc,
	.mnd_width = 0,
	.hid_width = 5,
	.parent_map = eva_cc_parent_map_0,
	.freq_tbl = ftbl_eva_cc_ahb_clk_src,
	.hw_clk_ctrl = true,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "eva_cc_xo_clk_src",
		.parent_data = eva_cc_parent_data_0_ao,
		.num_parents = ARRAY_SIZE(eva_cc_parent_data_0_ao),
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_rcg2_shared_ops,
	},
};

static struct clk_regmap_div eva_cc_mvs0_div_clk_src = {
	.reg = 0x809c,
	.shift = 0,
	.width = 4,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "eva_cc_mvs0_div_clk_src",
		.parent_hws = (const struct clk_hw*[]) {
			&eva_cc_mvs0_clk_src.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_regmap_div_ro_ops,
	},
};

static struct clk_regmap_div eva_cc_mvs0c_div2_div_clk_src = {
	.reg = 0x8060,
	.shift = 0,
	.width = 4,
	.clkr.hw.init = &(const struct clk_init_data) {
		.name = "eva_cc_mvs0c_div2_div_clk_src",
		.parent_hws = (const struct clk_hw*[]) {
			&eva_cc_mvs0_clk_src.clkr.hw,
		},
		.num_parents = 1,
		.flags = CLK_SET_RATE_PARENT,
		.ops = &clk_regmap_div_ro_ops,
	},
};

static struct clk_branch eva_cc_mvs0_clk = {
	.halt_reg = 0x807c,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x807c,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x807c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&eva_cc_mvs0_div_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

/* Canoe: bit 3 is active-low memory enable; bits 11:10 are acknowledgments. */
static int eva_cc_mem_set(struct clk_hw *hw, bool on)
{
	struct clk_regmap *clkr = to_clk_regmap(hw);
	u32 val, wanted = on ? GENMASK(11, 10) : 0;
	int ret;

	ret = regmap_update_bits(clkr->regmap, 0x8090, BIT(3), on ? 0 : BIT(3));
	if (ret)
		return ret;
	return regmap_read_poll_timeout_atomic(clkr->regmap, 0x8090, val,
			(val & GENMASK(11, 10)) == wanted, 0, 200);
}

static int eva_cc_mem_enable(struct clk_hw *hw)
{
	int ret = eva_cc_mem_set(hw, true);

	if (!ret)
		ret = clk_branch2_ops.enable(hw);
	if (ret && eva_cc_mem_set(hw, false))
		pr_err_ratelimited("evacc: memory-enable unwind failed\n");
	return ret;
}

static void eva_cc_mem_disable(struct clk_hw *hw)
{
	if (eva_cc_mem_set(hw, false)) {
		pr_err_ratelimited("evacc: memory-disable acknowledgment failed\n");
		return;
	}
	clk_branch2_ops.disable(hw);
}

static const struct clk_ops eva_cc_mem_ops = {
	.enable = eva_cc_mem_enable,
	.disable = eva_cc_mem_disable,
	.is_enabled = clk_is_enabled_regmap,
};

static struct clk_branch eva_cc_mvs0_freerun_clk = {
	.halt_reg = 0x808c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x808c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0_freerun_clk",
			.parent_hws = (const struct clk_hw *[]) {
				&eva_cc_mvs0_div_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &eva_cc_mem_ops,
		},
	},
};

static struct clk_branch eva_cc_mvs0_shift_clk = {
	.halt_reg = 0x80dc,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x80dc,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x80dc,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0_shift_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&eva_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch eva_cc_mvs0c_clk = {
	.halt_reg = 0x804c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x804c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0c_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&eva_cc_mvs0c_div2_div_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch eva_cc_mvs0c_freerun_clk = {
	.halt_reg = 0x805c,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x805c,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0c_freerun_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&eva_cc_mvs0c_div2_div_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct clk_branch eva_cc_mvs0c_shift_clk = {
	.halt_reg = 0x80e0,
	.halt_check = BRANCH_HALT_VOTED,
	.hwcg_reg = 0x80e0,
	.hwcg_bit = 1,
	.clkr = {
		.enable_reg = 0x80e0,
		.enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_mvs0c_shift_clk",
			.parent_hws = (const struct clk_hw*[]) {
				&eva_cc_xo_clk_src.clkr.hw,
			},
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_ops,
		},
	},
};

static struct gdsc eva_cc_mvs0c_gdsc = {
	.gdscr = 0x8034,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0x6,
	.pd = {
		.name = "eva_cc_mvs0c_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE,
	.supply = "vdd_mm_mxc_voter",
};

static struct gdsc eva_cc_mvs0_gdsc = {
	.gdscr = 0x8068,
	.en_rest_wait_val = 0x2,
	.en_few_wait_val = 0x2,
	.clk_dis_wait_val = 0x6,
	.pd = {
		.name = "eva_cc_mvs0_gdsc",
	},
	.pwrsts = PWRSTS_OFF_ON,
	.flags = POLL_CFG_GDSCR | RETAIN_FF_ENABLE | HW_CTRL_TRIGGER,
	.parent = &eva_cc_mvs0c_gdsc.pd,
	.supply = "vdd_mm_mxc_voter",
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch eva_cc_ahb_clk = {
	.halt_reg = 0x80a4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80a4, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_ahb_clk",
			.parent_hws = (const struct clk_hw *[]) { &eva_cc_ahb_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch eva_cc_sleep_clk = {
	.halt_reg = 0x80e4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80e4, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_sleep_clk",
			.parent_data = &(const struct clk_parent_data) { .fw_name = "sleep_clk" },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch eva_cc_ts_xo_clk = {
	.halt_reg = 0x80d8,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80d8, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_ts_xo_clk",
			.parent_hws = (const struct clk_hw *[]) { &eva_cc_xo_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

/* Retain the downstream always-on policy for the controller's support clock. */
static struct clk_branch eva_cc_xo_clk = {
	.halt_reg = 0x80d4,
	.halt_check = BRANCH_HALT,
	.clkr = {
		.enable_reg = 0x80d4, .enable_mask = BIT(0),
		.hw.init = &(const struct clk_init_data) {
			.name = "eva_cc_xo_clk",
			.parent_hws = (const struct clk_hw *[]) { &eva_cc_xo_clk_src.clkr.hw },
			.num_parents = 1,
			.flags = CLK_SET_RATE_PARENT,
			.ops = &clk_branch2_aon_ops,
		},
	},
};

static struct clk_regmap *eva_cc_canoe_clocks[] = {
	[EVA_CC_AHB_CLK] = &eva_cc_ahb_clk.clkr,
	[EVA_CC_SLEEP_CLK] = &eva_cc_sleep_clk.clkr,
	[EVA_CC_TS_XO_CLK] = &eva_cc_ts_xo_clk.clkr,
	[EVA_CC_XO_CLK] = &eva_cc_xo_clk.clkr,

	[EVA_CC_AHB_CLK_SRC] = &eva_cc_ahb_clk_src.clkr,
	[EVA_CC_MVS0_CLK] = &eva_cc_mvs0_clk.clkr,
	[EVA_CC_MVS0_CLK_SRC] = &eva_cc_mvs0_clk_src.clkr,
	[EVA_CC_MVS0_DIV_CLK_SRC] = &eva_cc_mvs0_div_clk_src.clkr,
	[EVA_CC_MVS0_FREERUN_CLK] = &eva_cc_mvs0_freerun_clk.clkr,
	[EVA_CC_MVS0_SHIFT_CLK] = &eva_cc_mvs0_shift_clk.clkr,
	[EVA_CC_MVS0C_CLK] = &eva_cc_mvs0c_clk.clkr,
	[EVA_CC_MVS0C_DIV2_DIV_CLK_SRC] = &eva_cc_mvs0c_div2_div_clk_src.clkr,
	[EVA_CC_MVS0C_FREERUN_CLK] = &eva_cc_mvs0c_freerun_clk.clkr,
	[EVA_CC_MVS0C_SHIFT_CLK] = &eva_cc_mvs0c_shift_clk.clkr,
	[EVA_CC_PLL0] = &eva_cc_pll0.clkr,
	[EVA_CC_XO_CLK_SRC] = &eva_cc_xo_clk_src.clkr,
};

static struct gdsc *eva_cc_canoe_gdscs[] = {
	[EVA_CC_MVS0_GDSC] = &eva_cc_mvs0_gdsc,
	[EVA_CC_MVS0C_GDSC] = &eva_cc_mvs0c_gdsc,
};

static const struct qcom_reset_map eva_cc_canoe_resets[] = {
	[EVA_CC_INTERFACE_BCR] = { 0x80a0 },
	[EVA_CC_MVS0_BCR] = { 0x8064 },
	[EVA_CC_MVS0C_CLK_ARES] = { 0x804c, 2 },
	[EVA_CC_MVS0C_BCR] = { 0x8030 },
};

static const struct regmap_config eva_cc_canoe_regmap_config = {
	.reg_bits = 32,
	.reg_stride = 4,
	.val_bits = 32,
	.max_register = 0xa004,
	.fast_io = true,
};

static const struct canoe_rate_limit eva_pll_limits[] = {
	{ 621000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D2 },
	{ 1600000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 2000000000, RPMH_REGULATOR_LEVEL_NOM },
	{ 2500000000, RPMH_REGULATOR_LEVEL_TURBO },
};

static const struct canoe_rate_limit eva_core_limits[] = {
	{ 1050000000, RPMH_REGULATOR_LEVEL_LOW_SVS_D1 },
	{ 1200000000, RPMH_REGULATOR_LEVEL_LOW_SVS },
	{ 1350000000, RPMH_REGULATOR_LEVEL_SVS },
	{ 1500000000, RPMH_REGULATOR_LEVEL_SVS_L1 },
	{ 1650000000, RPMH_REGULATOR_LEVEL_NOM },
};

static struct canoe_vdd_clock eva_votes[] = {
	CANOE_VOTE(eva_cc_pll0, BIT(CANOE_MXC), eva_pll_limits),
	CANOE_VOTE(eva_cc_mvs0_clk_src, BIT(CANOE_CX) | BIT(CANOE_MXC), eva_core_limits),
};

static const struct canoe_supplies canoe_supplies = {
	.names = { [CANOE_CX] = "vdd_mm", [CANOE_MXC] = "vdd_mxc" },
	.handoff_level = RPMH_REGULATOR_LEVEL_NOM,
	.clks = eva_cc_canoe_clocks,
	.nclks = ARRAY_SIZE(eva_cc_canoe_clocks),
	.votes = eva_votes,
	.nvotes = ARRAY_SIZE(eva_votes),
};

/* MMRM needs the corner from this controller's own Fmax table. */
int qcom_canoe_eva_clk_get_voltage(struct clk_hw *hw, unsigned long rate)
{
	const struct canoe_vdd_clock *vote = canoe_clock_vote(hw);

	return vote ? canoe_rate_level(vote, rate) : -EOPNOTSUPP;
}
EXPORT_SYMBOL_GPL(qcom_canoe_eva_clk_get_voltage);

static struct qcom_cc_desc eva_cc_canoe_desc = {
	.config = &eva_cc_canoe_regmap_config,
	.clks = eva_cc_canoe_clocks,
	.num_clks = ARRAY_SIZE(eva_cc_canoe_clocks),
	.resets = eva_cc_canoe_resets,
	.reset_ops = &qcom_reset_runtime_ops,
	.num_resets = ARRAY_SIZE(eva_cc_canoe_resets),
	.driver_data = &(struct qcom_cc_driver_data) {
		.register_clk_notifiers = canoe_register_clk_notifiers,
	},
	.gdscs = eva_cc_canoe_gdscs,
	.num_gdscs = ARRAY_SIZE(eva_cc_canoe_gdscs),
};

static const struct of_device_id eva_cc_canoe_match_table[] = {
	{ .compatible = "qcom,canoe-evacc" },
	{ }
};
MODULE_DEVICE_TABLE(of, eva_cc_canoe_match_table);

struct eva_cc_runtime {
	struct clk *iface;
	bool iface_enabled;
};

static int eva_cc_runtime_resume(struct device *dev)
{
	struct eva_cc_runtime *access = dev_get_drvdata(dev);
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

static int eva_cc_runtime_suspend(struct device *dev)
{
	struct eva_cc_runtime *access = dev_get_drvdata(dev);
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

static void eva_cc_runtime_cleanup(void *data)
{
	struct device *dev = data;
	struct eva_cc_runtime *access = dev_get_drvdata(dev);

	pm_runtime_disable(dev);
	if (access->iface_enabled) {
		clk_disable_unprepare(access->iface);
		access->iface_enabled = false;
	}
	if (canoe_set_access_level(0))
		dev_err(dev, "failed to release access voltage\n");
}

static int eva_cc_canoe_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct eva_cc_runtime *access;
	struct regmap *regmap;
	static const u32 support_clocks[] = { 0x80a4, 0x80e4, 0x80d8, 0x80d4 };
	unsigned int i;
	int ret;

	regmap = qcom_cc_map(pdev, &eva_cc_canoe_desc);
	if (IS_ERR(regmap))
		return PTR_ERR(regmap);
	access = devm_kzalloc(dev, sizeof(*access), GFP_KERNEL);
	if (!access)
		return -ENOMEM;
	access->iface = devm_clk_get(dev, "iface");
	if (IS_ERR(access->iface))
		return dev_err_probe(dev, PTR_ERR(access->iface), "interface clock\n");
	dev_set_drvdata(dev, access);
	ret = canoe_init_voltage(dev, regmap);
	if (ret)
		return ret;
	pm_runtime_enable(dev);
	ret = devm_add_action_or_reset(dev, eva_cc_runtime_cleanup, dev);
	if (ret)
		return ret;
	ret = pm_runtime_resume_and_get(dev);
	if (ret < 0)
		return ret;

	clk_taycan_eko_t_pll_configure(&eva_cc_pll0, regmap, &eva_cc_pll0_config);
	ret = regmap_update_bits(regmap, 0x8040, GENMASK(25, 21), GENMASK(25, 21));
	if (ret)
		goto out;
	ret = regmap_update_bits(regmap, 0x8074, GENMASK(25, 21), GENMASK(25, 21));
	if (ret)
		goto out;
	for (i = 0; i < ARRAY_SIZE(support_clocks); i++) {
		ret = regmap_update_bits(regmap, support_clocks[i], BIT(0), BIT(0));
		if (ret)
			goto out;
	}
	ret = qcom_cc_really_probe(dev, &eva_cc_canoe_desc, regmap);
	if (!ret)
		dev_info(dev, "Registered EVA CC clocks and power domains\n");
out:
	pm_runtime_put_sync(dev);
	return ret;
}

static const struct dev_pm_ops eva_cc_canoe_pm_ops = {
	SET_RUNTIME_PM_OPS(eva_cc_runtime_suspend, eva_cc_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(pm_runtime_force_suspend, pm_runtime_force_resume)
};

static struct platform_driver eva_cc_canoe_driver = {
	.probe = eva_cc_canoe_probe,
	.driver = {
		.name = "evacc-canoe",
		.suppress_bind_attrs = true,
		.of_match_table = eva_cc_canoe_match_table,
		.sync_state = canoe_release_handoff,
		.pm = &eva_cc_canoe_pm_ops,
	},
};
module_platform_driver(eva_cc_canoe_driver);

MODULE_DESCRIPTION("Canoe EVA clock, reset and power-domain controller");
MODULE_LICENSE("GPL");
