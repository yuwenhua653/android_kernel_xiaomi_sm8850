/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2016-2018, The Linux Foundation. All rights reserved.
 */

#ifndef __SOC_QCOM_RPMH_H__
#define __SOC_QCOM_RPMH_H__

#include <soc/qcom/tcs.h>
#include <linux/platform_device.h>


#if IS_ENABLED(CONFIG_QCOM_RPMH)
int rpmh_write(const struct device *dev, enum rpmh_state state,
	       const struct tcs_cmd *cmd, u32 n);

int rpmh_write_async(const struct device *dev, enum rpmh_state state,
		     const struct tcs_cmd *cmd, u32 n);

int rpmh_write_batch(const struct device *dev, enum rpmh_state state,
		     const struct tcs_cmd *cmd, u32 *n);

void rpmh_invalidate(const struct device *dev);

const struct device *rpmh_get_device(const char *name, u32 id);
int rpmh_drv_start(const struct device *dev);
int rpmh_drv_stop(const struct device *dev);
int rpmh_write_sleep_and_wake_no_child(const struct device *dev);
int rpmh_rsc_cache_channel(const struct device *dev, const struct tcs_cmd *wake,
			   const struct tcs_cmd *sleep, size_t count);

#else

static inline int rpmh_write(const struct device *dev, enum rpmh_state state,
			     const struct tcs_cmd *cmd, u32 n)
{ return -ENODEV; }

static inline int rpmh_write_async(const struct device *dev,
				   enum rpmh_state state,
				   const struct tcs_cmd *cmd, u32 n)
{ return -ENODEV; }

static inline int rpmh_write_batch(const struct device *dev,
				   enum rpmh_state state,
				   const struct tcs_cmd *cmd, u32 *n)
{ return -ENODEV; }

static inline void rpmh_invalidate(const struct device *dev)
{
}

static inline const struct device *rpmh_get_device(const char *name, u32 id)
{ return ERR_PTR(-ENODEV); }

static inline int rpmh_drv_start(const struct device *dev)
{ return -ENODEV; }

static inline int rpmh_drv_stop(const struct device *dev)
{ return -ENODEV; }

static inline int rpmh_write_sleep_and_wake_no_child(const struct device *dev)
{ return -ENODEV; }

static inline int rpmh_rsc_cache_channel(const struct device *dev, const struct tcs_cmd *wake,
			   const struct tcs_cmd *sleep, size_t count)
{ return -ENODEV; }

#endif /* CONFIG_QCOM_RPMH */

#endif /* __SOC_QCOM_RPMH_H__ */
