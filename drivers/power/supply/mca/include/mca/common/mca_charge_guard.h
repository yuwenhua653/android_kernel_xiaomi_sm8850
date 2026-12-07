/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MCA_MYRON_CHARGE_GUARD_H
#define _MCA_MYRON_CHARGE_GUARD_H
#include <linux/errno.h>
#include <linux/iio/adc/myron-adc5.h>

int connector_antiburn_check_sample(const struct myron_charge_temps *sample);

static inline int mca_charge_require_thermal(void)
{
	struct myron_charge_temps sample;

	return myron_adc5_get_protection_temps(&sample);
}

/* Fail closed before an enable. Existing OEM policy still sets all limits.
 * Stop/disable paths must never be gated by a failed sensor. */
static inline int mca_charge_allow_enable(void)
{
	struct myron_charge_temps sample;
	int ret = myron_adc5_get_protection_temps(&sample);

	if (ret)
		return ret;
	return connector_antiburn_check_sample(&sample);
}
#endif
