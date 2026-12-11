/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __QCOM_SMCINVOKE_H
#define __QCOM_SMCINVOKE_H

#include <linux/types.h>

void qcom_smcinvoke_report_status(void);

/* 0: ownership service absent, 1: secure, 2: normal. Unchanged on error. */
int qcom_qtee_nfc_get_state(u8 *state);

#endif
