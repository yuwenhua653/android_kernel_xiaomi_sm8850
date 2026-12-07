/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>

struct myron_charge_temps { int battery, connector, connector2, charger; };
static int adc_status, protection_triggered, protection_checks;
static bool link_up = true, policy_ready = true;
static bool mca_adsp_glink_is_up(void) { return link_up; }
static bool mca_strategy_jeita_ready(void) { return policy_ready; }
static int myron_adc5_get_protection_temps(struct myron_charge_temps *sample)
{
	if (!adc_status)
		*sample = (struct myron_charge_temps){ 25000, 31000, 33000, 32000 };
	return adc_status;
}
static int connector_antiburn_check_sample(const struct myron_charge_temps *sample)
{
	protection_checks++;
	assert(sample->connector == 31000 && sample->connector2 == 33000);
	return protection_triggered ? -EAGAIN : 0;
}
/* DRIVER FUNCTIONS */

int main(void)
{
	assert(!mca_charge_require_thermal());
	policy_ready = false;
	assert(mca_charge_allow_enable() == -EAGAIN);
	policy_ready = true;
	link_up = false;
	assert(mca_charge_allow_enable() == -ENOTCONN);
	link_up = true;
	adc_status = -ETIMEDOUT;
	assert(mca_charge_allow_enable() == -ETIMEDOUT);
	adc_status = -ENODEV;
	assert(mca_charge_allow_enable() == -ENODEV);
	adc_status = -ERANGE;
	assert(mca_charge_allow_enable() == -ERANGE);
	assert(protection_checks == 0);
	adc_status = 0;
	protection_triggered = 1;
	assert(mca_charge_allow_enable() == -EAGAIN);
	protection_triggered = 0;
	assert(!mca_charge_allow_enable());
	assert(protection_checks == 2);
	puts("PASS native charge enable guard: unavailable/invalid sensors, connector protection and healthy state");
	return 0;
}
