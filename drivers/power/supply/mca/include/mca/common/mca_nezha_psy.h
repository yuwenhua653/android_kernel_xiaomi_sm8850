/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MCA_NEZHA_PSY_H
#define MCA_NEZHA_PSY_H

#include <linux/of.h>

static inline bool nezha_has_supply_owner(const char *compatible)
{
	struct device_node *node;

	for_each_compatible_node(node, NULL, compatible) {
		if (of_device_is_available(node)) {
			of_node_put(node);
			return true;
		}
	}
	return false;
}

/* The battery and charger business drivers have separate build options and
 * own different supply names. Only yield a name to an enabled board device.
 */
static inline bool nezha_has_business_charger(void)
{
	return IS_ENABLED(CONFIG_MYRON_MCA_COMPLETE_SERVICES) &&
		nezha_has_supply_owner("mca,business_charger");
}

static inline bool nezha_business_owns_battery(void)
{
	return IS_ENABLED(CONFIG_MYRON_MCA_SERVICES) &&
		nezha_has_supply_owner("mca,business_battery");
}

#endif
