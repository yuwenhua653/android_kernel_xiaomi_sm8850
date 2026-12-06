/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_PINCTRL_QCOM_PINCTRL_H
#define _LINUX_PINCTRL_QCOM_PINCTRL_H

#include <linux/types.h>

struct resource;
struct device_node;

bool msm_gpio_get_pin_address(unsigned int gpio, struct resource *res);

int qcom_tlmm_set_gpio_wakeup(struct device_node *controller, unsigned int offset, bool enable);
int qcom_tlmm_enable_gpio_wakeup(struct device_node *controller, unsigned int offset);

#endif
