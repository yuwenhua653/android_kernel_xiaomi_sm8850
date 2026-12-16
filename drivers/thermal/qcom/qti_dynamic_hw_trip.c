// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#define pr_fmt(fmt) "qti_dyntj_trip: " fmt

#include <linux/ipc_logging.h>
#include <linux/kernel.h>
#include <linux/limits.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/qcom_scmi_vendor.h>
#include <linux/sched/clock.h>
#include <linux/scmi_protocol.h>
#include <linux/thermal.h>
#include <linux/workqueue.h>

#define DYN_TJ_SCMI_ALGO_STR "dyntj"
#define OL_TJ_THRESHOLD 0x1
#define IPC_LOGPAGES 2
#define QDHTT_DBG_DATA(dyn_th, msg, args...) do {		\
		dev_dbg(dyn_th->dev, "%s:" msg, __func__, args);\
		if ((dyn_th) && (dyn_th)->ipc_log) {		\
			ipc_log_string((dyn_th)->ipc_log,	\
			"[%s] "msg"\n",				\
			 current->comm, args);			\
		}						\
	} while (0)

struct dyn_hw_trip {
	char name[THERMAL_NAME_LENGTH];
	struct scmi_device *sdev;
	struct device *dev;
	const struct qcom_scmi_vendor_ops *ops;
	struct scmi_protocol_handle *ph;
	struct thermal_zone_device *tz;
	u32 cluster_id;
	void *ipc_log;
	int last_thresh_req;
	u64 last_req_ts;
	struct delayed_work recheck;
	int readonly_target;
	unsigned int checks;
	bool stopping;
};

struct dyn_hw_set_param_payload {
	u32 cluster_id;
	int32_t trip_temp;
} __packed;

struct dyn_hw_get_param_payload {
	int32_t data;
} __packed;

static int qcom_scmi_vp_set_trip_temp(struct dyn_hw_trip *dyn_th, int trip_temp)
{
	int ret = 0;
	u64 algo_str = 0;
	struct dyn_hw_set_param_payload trip_payload;

	if (!dyn_th->ops)
		return -EPERM;

	strscpy((char *)&algo_str, DYN_TJ_SCMI_ALGO_STR, sizeof(algo_str));

	trip_payload.cluster_id = dyn_th->cluster_id;
	trip_payload.trip_temp = trip_temp;

	ret = dyn_th->ops->set_param(dyn_th->ph, &trip_payload, algo_str,
			OL_TJ_THRESHOLD, sizeof(trip_payload));
	if (ret < 0)
		dev_err(dyn_th->dev,
			"Error to set dyntj for trip:%d for %s ret=%d\n",
			trip_temp, dyn_th->name, ret);
	return ret;
}

static int qcom_scmi_vp_get_trip_temp(struct dyn_hw_trip *dyn_th, int *trip_temp)
{
	u64 algo_str = 0;
	int ret = 0;
	struct dyn_hw_get_param_payload trip_payload = {0};

	if (!dyn_th->ops)
		return -EPERM;

	strscpy((char *)&algo_str, DYN_TJ_SCMI_ALGO_STR, sizeof(algo_str));

	trip_payload.data = dyn_th->cluster_id;

	ret = dyn_th->ops->get_param(dyn_th->ph, &trip_payload, algo_str,
			OL_TJ_THRESHOLD, sizeof(trip_payload),
			sizeof(trip_payload));
	if (ret < 0)
		dev_err(dyn_th->dev,
			"Error to get dyntj trip for %s ret=%d\n",
			dyn_th->name, ret);
	else
		*trip_temp = trip_payload.data;

	return ret;
}

static int qcom_dynamic_hw_get_cur_trip(struct thermal_zone_device *tzd, int *temp)
{
	struct dyn_hw_trip *dyn_th = thermal_zone_device_priv(tzd);

	return qcom_scmi_vp_get_trip_temp(dyn_th, temp);
}

static int qcom_dynamic_hw_set_trip_temp(struct thermal_zone_device *tzd,
			     const struct thermal_trip *trip, int temp)
{
	int ret = 0;
	struct dyn_hw_trip *dyn_th = thermal_zone_device_priv(tzd);

	ret = qcom_scmi_vp_set_trip_temp(dyn_th, temp);
	if (ret < 0)
		return ret;

	QDHTT_DBG_DATA(dyn_th, "Dynamic threshold request for %s: %d",
			dyn_th->name, temp);
	dyn_th->last_thresh_req = temp;
	dyn_th->last_req_ts = sched_clock();

	return 0;
}

static const struct thermal_zone_device_ops tzone_ops = {
	.get_temp = qcom_dynamic_hw_get_cur_trip,
	.set_trip_temp	= qcom_dynamic_hw_set_trip_temp,
};

static struct thermal_zone_params tzone_params = {
	.governor_name = "user_space",
	.no_hwmon = true,
};

/* Keep a firmware-owned trip read-only even for internal callers. */
static const struct thermal_zone_device_ops dyntj_readonly_ops = {
	.get_temp = qcom_dynamic_hw_get_cur_trip,
};

static int dyntj_register_zone(struct dyn_hw_trip *dyn_th,
			       const struct thermal_trip *trip)
{
	const struct thermal_zone_device_ops *ops;
	struct thermal_zone_device *tz;

	ops = (trip->flags & THERMAL_TRIP_FLAG_RW_TEMP) ?
		&tzone_ops : &dyntj_readonly_ops;
	tz = thermal_zone_device_register_with_trips(dyn_th->name, trip, 1,
						dyn_th, ops, &tzone_params, 0, 0);
	if (IS_ERR(tz))
		return PTR_ERR(tz);
	dyn_th->tz = tz;
	return 0;
}

/*
 * Myron cluster 1 sometimes refuses its 95 C boot request at probe.
 * Reissue it at most once, only if the first delayed GET still reports
 * 105 C. All later checks are read-only. Even a successful retry needs
 * an independent exact readback before publishing a read-only zone.
 */
static void dyntj_recheck(struct work_struct *work)
{
	struct dyn_hw_trip *dyn_th = container_of(to_delayed_work(work),
						struct dyn_hw_trip, recheck);
	struct thermal_trip trip = {
		.type = THERMAL_TRIP_PASSIVE,
		.temperature = dyn_th->readonly_target,
	};
	int ret, observed;

	if (READ_ONCE(dyn_th->stopping))
		return;

	dyn_th->checks++;
	ret = qcom_scmi_vp_get_trip_temp(dyn_th, &observed);
	if (READ_ONCE(dyn_th->stopping))
		return;

	if (!ret && dyn_th->checks == 1 && observed == 105000 &&
	    IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON) &&
	    dyn_th->cluster_id == 1 && trip.temperature == 95000) {
		ret = qcom_scmi_vp_set_trip_temp(dyn_th, trip.temperature);
		dev_info(dyn_th->dev, "dyntj %s check=%u firmware=%d retry_set=%d rc=%d\n",
			 dyn_th->name, dyn_th->checks, observed, trip.temperature, ret);
		if (READ_ONCE(dyn_th->stopping))
			return;

		ret = qcom_scmi_vp_get_trip_temp(dyn_th, &observed);
		if (READ_ONCE(dyn_th->stopping))
			return;
	}

	if (ret) {
		dev_warn(dyn_th->dev, "dyntj %s check=%u GET failed %d, observing only, no zone\n",
			 dyn_th->name, dyn_th->checks, ret);
	} else if (observed == trip.temperature) {
		ret = dyntj_register_zone(dyn_th, &trip);
		if (!ret) {
			dev_info(dyn_th->dev, "dyntj %s check=%u verified read-only trip=%d\n",
				 dyn_th->name, dyn_th->checks, observed);
			return;
		}
		dev_err(dyn_th->dev, "dyntj %s read-only registration failed %d\n",
			dyn_th->name, ret);
	} else {
		dev_warn(dyn_th->dev,
			 "dyntj %s check=%u firmware=%d requested=%d, no zone\n",
			 dyn_th->name, dyn_th->checks, observed, trip.temperature);
	}

	if (dyn_th->checks < 3 && !READ_ONCE(dyn_th->stopping))
		schedule_delayed_work(&dyn_th->recheck,
				      msecs_to_jiffies(dyn_th->checks == 1 ? 25000 : 90000));
}

static int qcom_dynamic_hw_init_trip(struct dyn_hw_trip *dyn_th,
				     struct thermal_trip *trip)
{
	struct device_node *np = dyn_th->dev->of_node;
	u32 temperature;
	int ret;

	/* Canoe supplies the initial threshold in DT, including on firmware
	 * which does not implement the threshold read command. Do not publish
	 * a writable zone until the firmware has accepted that threshold.
	 */
	if (!of_find_property(np, "qcom,trip-temperature", NULL))
		return qcom_scmi_vp_get_trip_temp(dyn_th, &trip->temperature);

	ret = of_property_read_u32(np, "qcom,trip-temperature", &temperature);
	if (ret)
		return ret;
	if (temperature > INT_MAX)
		return -EINVAL;

	ret = qcom_scmi_vp_set_trip_temp(dyn_th, temperature);
	if (ret == -EACCES) {
		int current_trip;

		/* CPUCP may own the trip and deny writes.  Register a
		 * read-only zone only if a separate GET confirms exactly
		 * the board threshold.  Never claim a successful SET.
		 */
		if (qcom_scmi_vp_get_trip_temp(dyn_th, &current_trip))
			return ret;
		if (current_trip != (int)temperature) {
			if (IS_ENABLED(CONFIG_TARGET_PRODUCT_MYRON) &&
			    dyn_th->cluster_id == 1 && temperature == 95000 &&
			    current_trip == 105000)
				dyn_th->readonly_target = temperature;
			dev_err(dyn_th->dev,
				"Firmware trip %d differs from requested %u\n",
				current_trip, temperature);
			return ret;
		}

		trip->temperature = current_trip;
		trip->flags &= ~THERMAL_TRIP_FLAG_RW_TEMP;
		dev_info(dyn_th->dev, "Verified read-only firmware trip %d\n",
			 current_trip);
		return 0;
	}
	if (ret)
		return ret;

	trip->temperature = temperature;
	dyn_th->last_thresh_req = temperature;
	dyn_th->last_req_ts = sched_clock();
	return 0;
}

static int qcom_dynamic_hw_thermal_trip_probe(struct platform_device *pdev)
{
	int ret;
	u32 cpu_cluster_id = 0;
	struct dyn_hw_trip *dyn_th = NULL;
	struct thermal_trip dyn_vendor_trip = {
		.type = THERMAL_TRIP_PASSIVE,
		.flags = THERMAL_TRIP_FLAG_RW_TEMP,
	};

	ret = of_property_read_u32(pdev->dev.of_node, "qcom,cpu-cluster-type", &cpu_cluster_id);
	if (ret < 0)
		return -ENODEV;

	dyn_th = devm_kzalloc(&pdev->dev, sizeof(*dyn_th), GFP_KERNEL);
	if (!dyn_th)
		return -ENOMEM;

	dyn_th->dev = &pdev->dev;
	dyn_th->sdev = platform_get_qcom_scmi_device(QCOM_PLAT_CPUCP);
	if (IS_ERR(dyn_th->sdev)) {
		ret = PTR_ERR(dyn_th->sdev);
		if (ret != -EPROBE_DEFER)
			dev_err(&pdev->dev, "Error getting scmi_dev for cpu_cluster_%d ret=%d\n",
					cpu_cluster_id, ret);
		return ret;
	}
	dyn_th->ops = dyn_th->sdev->handle->devm_protocol_get(dyn_th->sdev,
			QCOM_SCMI_VENDOR_PROTOCOL, &dyn_th->ph);
	if (IS_ERR(dyn_th->ops)) {
		ret = PTR_ERR(dyn_th->ops);
		dyn_th->ops = NULL;
		dev_err(&pdev->dev, "Error getting vendor protocol ops: %d\n", ret);
		return ret;
	}

	snprintf(dyn_th->name, THERMAL_NAME_LENGTH, "cpu-hw-trip-%d", cpu_cluster_id);

	dyn_th->cluster_id = cpu_cluster_id;

	dyn_th->ipc_log = ipc_log_context_create(IPC_LOGPAGES, dyn_th->name, 0);
	if (!dyn_th->ipc_log)
		dev_err(dyn_th->dev, "%s: unable to create IPC Logging for %s\n",
					__func__, dyn_th->name);

	INIT_DEFERRABLE_WORK(&dyn_th->recheck, dyntj_recheck);
	ret = qcom_dynamic_hw_init_trip(dyn_th, &dyn_vendor_trip);
	if (ret == -EACCES && dyn_th->readonly_target) {
		platform_set_drvdata(pdev, dyn_th);
		dev_warn(dyn_th->dev,
			 "dyntj %s firmware mismatch, guarded retry pending, no zone\n",
			 dyn_th->name);
		schedule_delayed_work(&dyn_th->recheck, msecs_to_jiffies(5000));
		return 0;
	}
	if (ret < 0)
		goto destroy_log;
	ret = dyntj_register_zone(dyn_th, &dyn_vendor_trip);
	if (ret)
		goto destroy_log;
	platform_set_drvdata(pdev, dyn_th);

	return 0;

destroy_log:
	if (dyn_th->ipc_log)
		ipc_log_context_destroy(dyn_th->ipc_log);
	return ret;
}

static void qcom_dynamic_hw_thermal_trip_remove(struct platform_device *pdev)
{
	struct dyn_hw_trip *dyn_th = platform_get_drvdata(pdev);

	WRITE_ONCE(dyn_th->stopping, true);
	cancel_delayed_work_sync(&dyn_th->recheck);
	if (dyn_th->tz)
		thermal_zone_device_unregister(dyn_th->tz);
	if (dyn_th->ipc_log)
		ipc_log_context_destroy(dyn_th->ipc_log);
}

static const struct of_device_id qcom_dynamic_hw_thermal_trip_table[] = {
	{ .compatible = "qcom,thermal-hw-trip" },
	{}
};
MODULE_DEVICE_TABLE(of, qcom_dynamic_hw_thermal_trip_table);

static struct platform_driver qcom_dynamic_hw_thermal_trip_driver = {
	.driver = {
		.name = "qcom,thermal-hw-trip",
		.of_match_table = qcom_dynamic_hw_thermal_trip_table,
		.suppress_bind_attrs = true,
	},
	.probe = qcom_dynamic_hw_thermal_trip_probe,
	.remove = qcom_dynamic_hw_thermal_trip_remove,
};

module_platform_driver(qcom_dynamic_hw_thermal_trip_driver);

MODULE_SOFTDEP("pre: qcom_scmi_client");
MODULE_DESCRIPTION("QCOM Dynamic Hardware Thermal Trip Setting Driver");
MODULE_LICENSE("GPL");
