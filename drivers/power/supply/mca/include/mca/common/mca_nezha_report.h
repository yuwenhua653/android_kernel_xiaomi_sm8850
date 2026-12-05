/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MCA_NEZHA_REPORT_H
#define MCA_NEZHA_REPORT_H

#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>

/*
 * The board ABI separates the pack and external sources from the chips
 * measuring them. When MCA policy is disabled, keep these read-only groups
 * at the board level. Do not bind the policy OF node or claim its resources.
 * An enabled or absent board node leaves the normal provider path alone.
 */
static inline struct platform_device *
nezha_report_group(struct device *provider, bool pack)
{
	const char *group = pack ? "mca_business_battery" : "mca_business_charger";
	const char *compat = pack ? "mca,business_battery" : "mca,business_charger";
	struct device *parent;
	struct device_node *node;
	bool report;

	for (parent = provider->parent; parent; parent = parent->parent) {
		if (parent->of_node && of_node_name_eq(parent->of_node, "soc"))
			break;
	}
	if (!parent)
		return NULL;

	node = of_get_child_by_name(parent->of_node, group);
	report = node && of_device_is_compatible(node, compat) &&
		!of_device_is_available(node);
	of_node_put(node);
	if (!report)
		return NULL;

	return platform_device_register_data(parent,
		pack ? "soc:mca_business_battery" : "soc:mca_business_charger",
		PLATFORM_DEVID_NONE, NULL, 0);
}

static inline void nezha_report_remove(void *supply)
{
	power_supply_unregister(supply);
}

/* Bind lifetime to the measuring device, not the shared group. */
static inline struct power_supply *
devm_nezha_report(struct device *provider, struct platform_device *group,
		  const struct power_supply_desc *desc,
		  const struct power_supply_config *cfg)
{
	struct power_supply *psy;
	int ret;

	psy = power_supply_register(&group->dev, desc, cfg);
	if (IS_ERR(psy))
		return psy;
	ret = devm_add_action_or_reset(provider, nezha_report_remove, psy);
	if (ret)
		return ERR_PTR(ret);
	dev_info(provider, "Nezha %s telemetry on %s\n",
		 desc->name, dev_name(&group->dev));
	return psy;
}

#if IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA)
struct power_supply *
devm_nezha_register_source(struct device *provider, const struct power_supply_desc *desc,
			   const struct power_supply_config *cfg);
#else
#define devm_nezha_register_source devm_power_supply_register
#endif

#endif /* MCA_NEZHA_REPORT_H */
