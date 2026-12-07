/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _MCA_GPIO_H
#define _MCA_GPIO_H

#include <linux/device.h>
#include <linux/gpio.h>

static inline void mca_release_gpio(void *data)
{
	gpio_free((uintptr_t)data);
}

/* Preserve direction until the caller has installed its rollback action. */
static inline int mca_devm_gpio_request(struct device *dev, unsigned int gpio,
					 const char *label)
{
	int ret = gpio_request(gpio, label);

	if (ret)
		return ret;
	return devm_add_action_or_reset(dev, mca_release_gpio,
					(void *)(uintptr_t)gpio);
}
#endif
