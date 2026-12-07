/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MYRON_ADC5_H
#define _MYRON_ADC5_H
/* Real millidegrees Celsius. No result is written upon an error. */
struct myron_charge_temps {
	int battery;
	int connector;
	int connector2;
	int charger;
};
int myron_adc5_get_protection_temps(struct myron_charge_temps *out);
#endif
