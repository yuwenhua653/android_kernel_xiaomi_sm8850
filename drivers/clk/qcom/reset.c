// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2013, The Linux Foundation. All rights reserved.
 */

#include <linux/bitops.h>
#include <linux/export.h>
#include <linux/regmap.h>
#include <linux/reset-controller.h>
#include <linux/delay.h>
#include <linux/pm_runtime.h>

#include "reset.h"

static int qcom_reset(struct reset_controller_dev *rcdev, unsigned long id)
{
	struct qcom_reset_controller *rst = to_qcom_reset_controller(rcdev);

	rcdev->ops->assert(rcdev, id);
	fsleep(rst->reset_map[id].udelay ?: 1); /* use 1 us as default */

	rcdev->ops->deassert(rcdev, id);
	return 0;
}

static int qcom_reset_set_assert(struct reset_controller_dev *rcdev,
				 unsigned long id, bool assert)
{
	struct qcom_reset_controller *rst;
	const struct qcom_reset_map *map;
	u32 mask;

	rst = to_qcom_reset_controller(rcdev);
	map = &rst->reset_map[id];
	mask = map->bitmask ? map->bitmask : BIT(map->bit);

	regmap_update_bits(rst->regmap, map->reg, mask, assert ? mask : 0);

	/* Read back the register to ensure write completion, ignore the value */
	regmap_read(rst->regmap, map->reg, &mask);

	return 0;
}

static int qcom_reset_assert(struct reset_controller_dev *rcdev, unsigned long id)
{
	return qcom_reset_set_assert(rcdev, id, true);
}

static int qcom_reset_deassert(struct reset_controller_dev *rcdev, unsigned long id)
{
	return qcom_reset_set_assert(rcdev, id, false);
}

const struct reset_control_ops qcom_reset_ops = {
	.reset = qcom_reset,
	.assert = qcom_reset_assert,
	.deassert = qcom_reset_deassert,
};
EXPORT_SYMBOL_GPL(qcom_reset_ops);

/*
 * Controllers with a gated register interface opt in through qcom_cc_desc.
 * Hold one runtime reference across the entire reset pulse, including both
 * propagation delays. Other controllers retain qcom_reset_ops unchanged.
 */
static int qcom_reset_runtime_update(struct qcom_reset_controller *rst,
				     unsigned long id, bool assert)
{
	const struct qcom_reset_map *map = &rst->reset_map[id];
	u32 mask = map->bitmask ?: BIT(map->bit);
	u32 val;
	int ret;

	ret = regmap_update_bits(rst->regmap, map->reg, mask, assert ? mask : 0);
	if (ret)
		return ret;
	ret = regmap_read(rst->regmap, map->reg, &val);
	if (ret)
		return ret;
	/* Default downstream reset demet propagation: four XO/4 cycles. */
	fsleep(map->udelay ?: 4);
	return 0;
}

static int qcom_reset_runtime_apply(struct reset_controller_dev *rcdev,
				    unsigned long id, bool assert, bool pulse)
{
	struct qcom_reset_controller *rst = to_qcom_reset_controller(rcdev);
	int ret;

	ret = pm_runtime_resume_and_get(rcdev->dev);
	if (ret < 0)
		return ret;

	ret = qcom_reset_runtime_update(rst, id, assert);
	if (!ret && pulse)
		ret = qcom_reset_runtime_update(rst, id, false);

	pm_runtime_put(rcdev->dev);
	return ret;
}

static int qcom_reset_runtime_assert(struct reset_controller_dev *rcdev,
				     unsigned long id)
{
	return qcom_reset_runtime_apply(rcdev, id, true, false);
}

static int qcom_reset_runtime_deassert(struct reset_controller_dev *rcdev,
				       unsigned long id)
{
	return qcom_reset_runtime_apply(rcdev, id, false, false);
}

static int qcom_reset_runtime_pulse(struct reset_controller_dev *rcdev,
				    unsigned long id)
{
	return qcom_reset_runtime_apply(rcdev, id, true, true);
}

const struct reset_control_ops qcom_reset_runtime_ops = {
	.reset = qcom_reset_runtime_pulse,
	.assert = qcom_reset_runtime_assert,
	.deassert = qcom_reset_runtime_deassert,
};
EXPORT_SYMBOL_GPL(qcom_reset_runtime_ops);
