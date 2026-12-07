// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int64_t s64;
#define min_t(type, a, b) ((type)(a) < (type)(b) ? (type)(a) : (type)(b))
#define div_s64(a, b) ((a) / (b))
#define div64_s64(a, b) ((a) / (b))
#define FLASH_TOTAL_CURRENT_MAX_UA 2000000
#define UA_PER_MA 1000
#define IS_REACHABLE(option) 1
enum { POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW };
union power_supply_propval { int intval; };
struct device { const char *of_node; struct device *parent; };
struct power_supply { struct device dev; };
static struct device parent = { .of_node = "mca,business_battery" };
static struct power_supply supply = { .dev.parent = &parent };
static int refs, mode, voltage_uv = 3300000, current_ua = -4350000;
static struct power_supply *power_supply_get_by_name(const char *name)
{
	assert(!strcmp(name, "battery"));
	if (mode == 1)
		return NULL;
	refs++;
	return &supply;
}
static bool of_device_is_compatible(const char *name, const char *expected)
{
	return !strcmp(name, expected);
}
static int power_supply_get_property(struct power_supply *psy, int prop,
				     union power_supply_propval *data)
{
	assert(psy == &supply && refs == 1);
	if (mode == 2 + prop)
		return -EIO;
	data->intval = prop == POWER_SUPPLY_PROP_VOLTAGE_NOW ? voltage_uv : current_ua;
	return 0;
}
static void power_supply_put(struct power_supply *psy) { assert(psy == &supply && refs-- == 1); }
/* DRIVER FUNCTIONS */
int main(void)
{
	assert(myron_flash_budget_ma(3300000, -4350000) == 98);
	assert(myron_flash_budget_ma(3100000, -2000000) == 328);
	assert(myron_flash_budget_ma(3100000, -2600000) == 0);
	assert(myron_flash_budget_ma(2850000, 1000000) == 0);
	assert(myron_flash_budget_ma(6000000, 30000000) == 2000);
	assert(myron_flash_budget_ma(6000000, INT_MAX) == -ERANGE);
	assert(myron_flash_budget_ma(INT_MIN, INT_MIN) == -ERANGE);
	assert(myron_battery_limit_ma() == 98 && !refs);
	for (mode = 1; mode <= 3; mode++)
		assert(myron_battery_limit_ma() == (mode == 1 ? -ENODEV : -EIO) && !refs);
	mode = 0;
	parent.of_node = "another-supply";
	assert(myron_battery_limit_ma() == -ENODEV && !refs);
	puts("PASS PMH0101 MCA current model, gauge ranges, brownout and supplier failures");
}
