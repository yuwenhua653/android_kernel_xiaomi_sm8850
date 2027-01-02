/* SPDX-License-Identifier: GPL-2.0-only */
/* Each Canoe clock controller owns its regulator votes and Fmax tables. */
#ifndef _CLK_CANOE_VDD_H
#define _CLK_CANOE_VDD_H

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/pm_domain.h>
#include <linux/regulator/consumer.h>
#include <linux/units.h>
#include <dt-bindings/regulator/qcom,rpmh-regulator-levels.h>

#if IS_REACHABLE(CONFIG_SM_EVACC_CANOE)
int qcom_canoe_eva_clk_get_voltage(struct clk_hw *hw, unsigned long rate);
#else
static inline int qcom_canoe_eva_clk_get_voltage(struct clk_hw *hw, unsigned long rate)
{
	return -EOPNOTSUPP;
}
#endif

#if IS_REACHABLE(CONFIG_SM_VIDEOCC_CANOE)
int qcom_canoe_video_clk_get_voltage(struct clk_hw *hw, unsigned long rate);
#endif

enum canoe_rail_id {
	CANOE_CX,
	CANOE_MX,
	CANOE_MXC,
	CANOE_NUM_RAILS,
};

struct canoe_rate_limit {
	unsigned long rate;
	unsigned int level;
};

struct canoe_vdd_clock {
	struct clk_hw *hw;
	unsigned int rails;
	const struct canoe_rate_limit *limits;
	size_t count;
	const struct clk_ops *original_ops;
	struct clk_ops ops;
	struct clk_init_data init;
	struct notifier_block nb;
	unsigned int level;
	unsigned int before_change;
	bool prepared;
	bool pending;
};

#define CANOE_VOTE(_clk, _rails, _limits) \
	{ .hw = &_clk.clkr.hw, .rails = _rails, .limits = _limits, .count = ARRAY_SIZE(_limits) }

struct canoe_supplies {
	bool sync_gdscs;
	const char *names[CANOE_NUM_RAILS];
	unsigned int handoff_level;
	unsigned int handoff_rail[CANOE_NUM_RAILS];
	struct clk_regmap **clks;
	size_t nclks;
	struct canoe_vdd_clock *votes;
	size_t nvotes;
	const struct clk_rcg_dfs_data *dfs;
	size_t ndfs;
};

static const struct canoe_supplies canoe_supplies;

static struct {
	struct regulator *reg;
	unsigned int level;
	bool enabled;
} canoe_rails[CANOE_NUM_RAILS];

static DEFINE_MUTEX(canoe_vdd_lock);
static bool canoe_handoff;
static unsigned int canoe_access_level;

static int canoe_rate_level(const struct canoe_vdd_clock *vote, unsigned long rate)
{
	size_t i;

	/*
	 * Use the downstream Fmax comparison in rounded kHz. A fractional
	 * GPLL can put the readback a few Hz above the nominal OPP. Form
	 * the upper bound from the table so even ULONG_MAX is rejected.
	 */
	for (i = 0; i < vote->count; i++) {
		unsigned long khz = DIV_ROUND_CLOSEST(vote->limits[i].rate, HZ_PER_KHZ);

		if (rate < khz * HZ_PER_KHZ + HZ_PER_KHZ / 2)
			return vote->limits[i].level;
	}

	pr_err_ratelimited("canoe-cc: clock=%s op=fmax hz=%lu rc=%d\n",
			   clk_hw_get_name(vote->hw), rate, -ERANGE);
	return -ERANGE;
}

static struct canoe_vdd_clock *canoe_clock_vote(struct clk_hw *hw)
{
	size_t i;

	for (i = 0; i < canoe_supplies.nvotes; i++)
		if (canoe_supplies.votes[i].hw == hw)
			return &canoe_supplies.votes[i];
	return NULL;
}

static int canoe_set_rail(unsigned int id, unsigned int level)
{
	struct regulator *reg = canoe_rails[id].reg;
	int ret;

	if (level == canoe_rails[id].level && !!level == canoe_rails[id].enabled)
		return 0;
	if (!level && canoe_rails[id].enabled) {
		ret = regulator_disable(reg);
		if (ret)
			return ret;
		canoe_rails[id].enabled = false;
	}
	ret = regulator_set_voltage(reg, level, INT_MAX);
	if (ret)
		return ret;
	canoe_rails[id].level = level;
	if (level && !canoe_rails[id].enabled) {
		ret = regulator_enable(reg);
		if (ret)
			return ret;
		canoe_rails[id].enabled = true;
	}
	return 0;
}

/* Re-evaluate all users so lowering one clock cannot lower a live sibling. */
static int canoe_apply_votes(void)
{
	unsigned int wanted[CANOE_NUM_RAILS] = {};
	unsigned int id;
	size_t i;
	int ret;

	for (id = 0; id < ARRAY_SIZE(wanted); id++) {
		if (!canoe_supplies.names[id])
			continue;
		if (canoe_handoff)
			wanted[id] = canoe_supplies.handoff_rail[id] ?: canoe_supplies.handoff_level;
		wanted[id] = max(wanted[id], canoe_access_level);
		for (i = 0; i < canoe_supplies.nvotes; i++)
			if (canoe_supplies.votes[i].rails & BIT(id))
				wanted[id] = max(wanted[id], canoe_supplies.votes[i].level);
		ret = canoe_set_rail(id, wanted[id]);
		if (ret)
			return ret;
	}
	return 0;
}

/* Register access needs a floor independent of prepared functional clocks. */
static int __maybe_unused canoe_set_access_level(unsigned int level)
{
	unsigned int previous;
	int ret;

	mutex_lock(&canoe_vdd_lock);
	previous = canoe_access_level;
	canoe_access_level = level;
	ret = canoe_apply_votes();
	if (ret) {
		canoe_access_level = previous;
		if (canoe_apply_votes())
			pr_err_ratelimited("canoe-cc: failed to restore access voltage\n");
	}
	mutex_unlock(&canoe_vdd_lock);
	return ret;
}

static int canoe_set_vote(struct canoe_vdd_clock *vote, unsigned int level)
{
	unsigned int previous;
	int ret;

	mutex_lock(&canoe_vdd_lock);
	previous = vote->level;
	vote->level = level;
	ret = canoe_apply_votes();
	if (ret) {
		pr_err_ratelimited("canoe-cc: clock=%s op=rail level=%u rc=%d\n",
				   clk_hw_get_name(vote->hw), level, ret);
		vote->level = previous;
		if (canoe_apply_votes())
			pr_err_ratelimited("canoe-cc: failed to restore rail votes\n");
	}
	mutex_unlock(&canoe_vdd_lock);
	return ret;
}

static int canoe_clk_prepare(struct clk_hw *hw)
{
	struct canoe_vdd_clock *vote = canoe_clock_vote(hw);
	int ret, level;

	if (WARN_ON_ONCE(!vote))
		return -EINVAL;
	level = canoe_rate_level(vote, clk_hw_get_rate(hw));
	if (level < 0)
		return level;
	ret = canoe_set_vote(vote, level);
	if (ret)
		return ret;
	if (vote->original_ops->prepare) {
		ret = vote->original_ops->prepare(hw);
		if (ret) {
			canoe_set_vote(vote, 0);
			return ret;
		}
	}
	vote->prepared = true;
	return 0;
}

static void canoe_clk_unprepare(struct clk_hw *hw)
{
	struct canoe_vdd_clock *vote = canoe_clock_vote(hw);

	if (WARN_ON_ONCE(!vote))
		return;
	if (vote->original_ops->unprepare)
		vote->original_ops->unprepare(hw);
	vote->prepared = false;
	if (canoe_set_vote(vote, 0))
		pr_err_ratelimited("canoe-cc: could not release %s rail vote\n", clk_hw_get_name(hw));
}

static int canoe_clk_rate_change(struct notifier_block *nb, unsigned long event, void *data)
{
	struct canoe_vdd_clock *vote = container_of(nb, struct canoe_vdd_clock, nb);
	struct clk_notifier_data *change = data;
	int level, ret = 0;

	if (!vote->prepared)
		return NOTIFY_DONE;
	switch (event) {
	case PRE_RATE_CHANGE:
		level = canoe_rate_level(vote, change->new_rate);
		if (level < 0)
			return notifier_from_errno(level);
		vote->before_change = vote->level;
		vote->pending = true;
		if (level > vote->level)
			ret = canoe_set_vote(vote, level);
		break;
	case POST_RATE_CHANGE:
		level = canoe_rate_level(vote, change->new_rate);
		if (level >= 0 && level != vote->level)
			ret = canoe_set_vote(vote, level);
		vote->pending = false;
		break;
	case ABORT_RATE_CHANGE:
		if (vote->pending)
			ret = canoe_set_vote(vote, vote->before_change);
		vote->pending = false;
		break;
	}
	return notifier_from_errno(ret);
}

static void canoe_release_handoff(struct device *dev)
{
	int ret;

	/* CCF owns a separate reference for clocks left enabled by firmware.
	 * Drop it while the voltage handoff floor still protects register access.
	 * Do not hold canoe_vdd_lock: unprepare can update a clock's rail vote.
	 */
	clk_sync_state(dev);
	/*
	 * Our own sync_state replaces the default genpd callback. Release
	 * only this provider's boot holds before lowering the rail floor.
	 * The core still checks consumers and child domains. Only GCC and
	 * DISPCC opt in here, without resuming a runtime-gated controller.
	 */
	if (canoe_supplies.sync_gdscs) {
		of_genpd_sync_state(dev->of_node);
		dev_info(dev, "MYRON64 GDSC handoff complete\n");
	}
	mutex_lock(&canoe_vdd_lock);
	canoe_handoff = false;
	ret = canoe_apply_votes();
	mutex_unlock(&canoe_vdd_lock);
	if (ret)
		dev_err(dev, "failed to release clock handoff vote: %d\n", ret);
}

struct canoe_saved_clocks {
	struct device *dev;
	const struct clk_init_data *init[];
};

/* clk_register consumes hw->init. Restore the board data after a failed probe. */
static void canoe_restore_clocks(void *data)
{
	struct canoe_saved_clocks *saved = data;
	size_t i;

	for (i = 0; i < canoe_supplies.nclks; i++)
		if (canoe_supplies.clks[i])
			canoe_supplies.clks[i]->hw.init = saved->init[i];
	mutex_lock(&canoe_vdd_lock);
	for (i = 0; i < canoe_supplies.nvotes; i++) {
		canoe_supplies.votes[i].level = 0;
		canoe_supplies.votes[i].hw->init = saved->init[canoe_supplies.nclks + i];
		canoe_supplies.votes[i].prepared = false;
		canoe_supplies.votes[i].pending = false;
	}
	canoe_handoff = false;
	canoe_access_level = 0;
	if (canoe_apply_votes())
		dev_err(saved->dev, "failed to drop rail votes on detach\n");
	mutex_unlock(&canoe_vdd_lock);
}

static int canoe_init_voltage(struct device *dev, struct regmap *regmap)
{
	const char * const *names = canoe_supplies.names;
	struct canoe_saved_clocks *saved;
	size_t i;
	int ret;

	saved = devm_kzalloc(dev, struct_size(saved, init,
			   canoe_supplies.nclks + canoe_supplies.nvotes), GFP_KERNEL);
	if (!saved)
		return -ENOMEM;
	saved->dev = dev;
	for (i = 0; i < CANOE_NUM_RAILS; i++) {
		struct regulator *reg;

		if (!names[i])
			continue;
		reg = devm_regulator_get_optional(dev, names[i]);
		if (IS_ERR(reg))
			return PTR_ERR(reg);
		canoe_rails[i].reg = reg;
		canoe_rails[i].level = 0;
		canoe_rails[i].enabled = false;
	}
	for (i = 0; i < canoe_supplies.nclks; i++)
		if (canoe_supplies.clks[i])
			saved->init[i] = canoe_supplies.clks[i]->hw.init;
	/* A voltage vote can wrap an MX child absent from the parent array. */
	for (i = 0; i < canoe_supplies.nvotes; i++)
		saved->init[canoe_supplies.nclks + i] = canoe_supplies.votes[i].hw->init;
	ret = devm_add_action_or_reset(dev, canoe_restore_clocks, saved);
	if (ret)
		return ret;

	mutex_lock(&canoe_vdd_lock);
	canoe_handoff = true;
	ret = canoe_apply_votes();
	mutex_unlock(&canoe_vdd_lock);
	if (ret)
		return ret;

	ret = qcom_cc_register_rcg_dfs(regmap, canoe_supplies.dfs, canoe_supplies.ndfs);
	if (ret)
		return ret;

	for (i = 0; i < canoe_supplies.nvotes; i++) {
		struct canoe_vdd_clock *vote = &canoe_supplies.votes[i];

		vote->init = *vote->hw->init;
		vote->original_ops = vote->init.ops;
		vote->ops = *vote->original_ops;
		vote->ops.prepare = canoe_clk_prepare;
		vote->ops.unprepare = canoe_clk_unprepare;
		vote->init.ops = &vote->ops;
		vote->hw->init = &vote->init;
	}
	return 0;
}

static int canoe_register_clk_notifiers(struct device *dev)
{
	size_t i;
	int ret;

	for (i = 0; i < canoe_supplies.nvotes; i++) {
		struct canoe_vdd_clock *vote = &canoe_supplies.votes[i];
		struct clk *clk;

		if (!vote->hw->core || clk_hw_get_dev(vote->hw) != dev)
			continue;
		clk = devm_clk_hw_get_clk(dev, vote->hw, NULL);
		if (IS_ERR(clk))
			return PTR_ERR(clk);
		vote->nb.notifier_call = canoe_clk_rate_change;
		ret = devm_clk_notifier_register(dev, clk, &vote->nb);
		if (ret)
			return ret;
	}
	return 0;
}

#endif
