/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_SOC_QCOM_LEDS_QCOM_FLASH_H
#define _LINUX_SOC_QCOM_LEDS_QCOM_FLASH_H

struct led_classdev;

int qcom_flash_led_get_max_avail_current(struct led_classdev *cdev, int *max_ma);

#endif
