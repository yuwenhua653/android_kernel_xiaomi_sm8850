// SPDX-License-Identifier: GPL-2.0
/*
 *mca_strategy_quickchg.c
 *
 * mca quick charger strategy driver
 *
 * Copyright (c) 2023-2023 Xiaomi Technologies Co., Ltd.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 */
#include <linux/ctype.h>
#include <linux/kernel.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/reboot.h>
#include <linux/ktime.h>
#include <linux/stddef.h>
#include <mca/platform/platform_fg_ic_ops.h>
#include <mca/strategy/strategy_fg_class.h>
#include <mca/protocol/protocol_class.h>
#include <mca/protocol/protocol_pd_class.h>
#include <mca/protocol/protocol_qc_class.h>
#include <mca/platform/platform_cp_class.h>
#include <mca/strategy/strategy_class.h>
#include <mca/strategy/strategy_fg_class.h>
#include <mca/common/mca_parse_dts.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_voter.h>
#include <mca/common/mca_sysfs.h>
#include <mca/common/mca_charge_interface.h>
#include "inc/mca_quick_charger.h"
#include <mca/smartchg/smart_chg_class.h>
#include <mca/common/mca_charge_mievent.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/common/mca_hwid.h>
#include "hwid.h"
#include <mca/shared_memory/charger_partition_class.h>
#include <mca/platform/platform_loadsw_class.h>

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_quick_charge"
#endif

#ifndef BIT
#define BIT(n) (1 << (n))
#endif

#ifndef abs
#define abs(x) ((x) > 0 ? (x) : -(x))
#endif

#define MCA_DTPT_MOLECULE_SCALE 8
#define MCA_DTPT_DENOM_SCALE 10
#define MCA_PPS_MAXFCC_PEAK_TIME_S 120

/* R89: a read-only snapshot exists even when the platform device cannot bind.
 * Only the latest active probe updates it; runtime battery-table updates do not.
 * dependency_errno is the returned dependency status, or a local -ENOENT /
 * -ENOMEM for a missing object. It is distinct from the legacy probe return.
 */
struct mca_quick_charge_probe_diag {
	unsigned int attempt;
	bool active;
	struct task_struct *owner;
	struct mca_quick_charge_info *info;
	const char *stage;
	int probe_errno;
	int dependency_errno;
	bool dependency_recorded;
	int country;
	int global_table;
	int mode;
	char main_cell[32];
	char table[64];
};

static DEFINE_MUTEX(mca_quick_charge_probe_diag_lock);
static struct mca_quick_charge_probe_diag mca_quick_charge_diag = {
	.stage = "not_started",
	.country = -1,
	.global_table = -1,
	.mode = -1,
};

static void mca_quick_charge_diag_begin(void)
{
	unsigned int attempt;

	mutex_lock(&mca_quick_charge_probe_diag_lock);
	attempt = mca_quick_charge_diag.attempt + 1;
	mca_quick_charge_diag = (struct mca_quick_charge_probe_diag) {
		.attempt = attempt, .active = true, .owner = current, .stage = "fg_ready",
		.probe_errno = -EINPROGRESS, .country = -1, .global_table = -1,
		.mode = -1,
	};
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static void mca_quick_charge_diag_attach(struct mca_quick_charge_info *info)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current) {
		mca_quick_charge_diag.info = info;
		mca_quick_charge_diag.stage = "parse_dt";
	}
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static void mca_quick_charge_diag_note(struct mca_quick_charge_info *info,
				     const char *stage, int dependency_errno)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current &&
	    mca_quick_charge_diag.info == info) {
		mca_quick_charge_diag.stage = stage;
		mca_quick_charge_diag.dependency_errno = dependency_errno;
		mca_quick_charge_diag.dependency_recorded = true;
	}
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static void mca_quick_charge_diag_context(struct mca_quick_charge_info *info,
					int country, int global_table, int mode)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current &&
	    mca_quick_charge_diag.info == info) {
		mca_quick_charge_diag.country = country;
		mca_quick_charge_diag.global_table = global_table;
		mca_quick_charge_diag.mode = mode;
	}
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static void mca_quick_charge_diag_cell(struct mca_quick_charge_info *info,
				     const char *name)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current &&
	    mca_quick_charge_diag.info == info)
		strscpy(mca_quick_charge_diag.main_cell, name ?: "<missing>",
			sizeof(mca_quick_charge_diag.main_cell));
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static void mca_quick_charge_diag_table(struct mca_quick_charge_info *info,
				      const char *name)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current &&
	    mca_quick_charge_diag.info == info)
		strscpy(mca_quick_charge_diag.table, name,
			sizeof(mca_quick_charge_diag.table));
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
}

static int mca_quick_charge_diag_finish(const char *stage, int result,
				      int dependency_errno)
{
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	if (mca_quick_charge_diag.active && mca_quick_charge_diag.owner == current) {
		if (stage)
			mca_quick_charge_diag.stage = stage;
		if (stage || !mca_quick_charge_diag.dependency_recorded)
			mca_quick_charge_diag.dependency_errno = dependency_errno;
		mca_quick_charge_diag.probe_errno = result;
		mca_quick_charge_diag.active = false;
		mca_quick_charge_diag.owner = NULL;
		mca_quick_charge_diag.info = NULL;
	}
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
	return result;
}

static int mca_quick_charge_probe_status_get(char *buf,
					   const struct kernel_param *kp)
{
	const struct mca_quick_charge_probe_diag *d = &mca_quick_charge_diag;
	int ret;

	(void)kp;
	mutex_lock(&mca_quick_charge_probe_diag_lock);
	ret = scnprintf(buf, PAGE_SIZE,
		"attempt=%u active=%d stage=%s probe_errno=%d dependency_errno=%d "
		"country=%d global_table=%d mode=%d cell=%s table=%s\n",
		d->attempt, d->active, d->stage, d->probe_errno, d->dependency_errno,
		d->country, d->global_table, d->mode,
		d->main_cell[0] ? d->main_cell : "<unread>",
		d->table[0] ? d->table : "<unselected>");
	mutex_unlock(&mca_quick_charge_probe_diag_lock);
	return ret;
}

static const struct kernel_param_ops mca_quick_charge_probe_status_ops = {
	.get = mca_quick_charge_probe_status_get,
};
module_param_cb(probe_status, &mca_quick_charge_probe_status_ops, NULL, 0444);
MODULE_PARM_DESC(probe_status,
		 "Read-only latest quick-charge probe diagnostic snapshot");

static int strategy_quickchg_map_ibus_to_fsw(struct mca_quick_charge_info *info,
					     int *fsw_target);
static int strategy_quickchg_update_cp_fsw(struct mca_quick_charge_info *info,
					   int fsw_target);
static int
strategy_quickchg_enable_buck_charging(struct mca_quick_charge_info *info,
				       int buck_icl_val, int buck_fcc_val,
				       bool enable);
static int
strategy_quickchg_single_cp_cleanup(struct mca_quick_charge_info *info);
static void update_batt_para(struct mca_quick_charge_info *info);

/* data_lock serializes runtime events, hardware transitions and all workers.
 * Never wait for a worker while holding it; voter callbacks use trylock and
 * report -EAGAIN instead of reversing voter -> data_lock ordering.
 */
static void mca_quick_charge_apply_type(struct mca_quick_charge_info *info);
static int
mca_quick_charge_quiesce_hardware(struct mca_quick_charge_info *info);
static bool mca_quick_charge_blocked(struct mca_quick_charge_info *info)
{
	return READ_ONCE(info->stopping) || READ_ONCE(info->abort_requested) ||
	       !READ_ONCE(info->online) || READ_ONCE(info->force_stop) ||
	       !READ_ONCE(info->sysfs_data.chg_enable);
}

static int mca_quick_charge_msleep(int ms, struct mca_quick_charge_info *info)
{
	int i, count, ret;
	int buck_online = 1;

	count = ms / 10;

	for (i = 0; i < count; i++) {
		ret = mca_strategy_func_get_status(
			STRATEGY_FUNC_TYPE_BUCK_CHARGE,
			STRATEGY_STATUS_TYPE_ONLINE, &buck_online);
		if (ret)
			return ret;
		if (mca_quick_charge_blocked(info) ||
		    info->proc_data.type_chg || !buck_online) {
			mca_log_err(
				"sleep fast return, online: %d, force_stop: %d, type_chg: %d, buck_online: %d\n",
				info->online, READ_ONCE(info->force_stop),
				info->proc_data.type_chg, buck_online);
			return -1;
		}
		usleep_range(9900, 11000);
	}

	return 0;
}

static int mca_quick_charge_update_vbat(struct mca_quick_charge_info *info)
{
	int ret, vbat, parallel[FG_SITE_MAX] = { 0 };

	ret = strategy_class_fg_ops_get_voltage(&vbat);
	if (ret)
		return ret;
	if (vbat <= 0)
		return -ERANGE;
	if (info->batt_type > MCA_BATTERY_TYPE_SINGLE_NUM_MAX) {
		for (int i = FG_IC_MASTER; i <= FG_IC_SLAVE; i++) {
			ret = platform_fg_ops_get_volt(i, &parallel[i]);
			if (ret)
				return ret;
			if (parallel[i] <= 0)
				return -ERANGE;
		}
	}
	info->proc_data.vbat[FG_IC_MASTER] = vbat;
	memcpy(info->proc_data.parall_vbat, parallel, sizeof(parallel));
	return 0;
}

static int mca_quick_charge_update_ibat(struct mca_quick_charge_info *info)
{
	int ret, ibat, parallel[FG_SITE_MAX] = { 0 };

	ret = strategy_class_fg_ops_get_current(&ibat);
	if (ret)
		return ret;
	if (info->batt_type > MCA_BATTERY_TYPE_SINGLE_NUM_MAX) {
		for (int i = FG_IC_MASTER; i <= FG_IC_SLAVE; i++) {
			ret = platform_fg_ops_get_curr(i, &parallel[i]);
			if (ret)
				return ret;
		}
	}
	info->proc_data.ibat[FG_IC_MASTER] = -(ibat / 1000);
	for (int i = FG_IC_MASTER; i <= FG_IC_SLAVE; i++)
		info->proc_data.parall_ibat[i] = -(parallel[i] / 1000);
	info->proc_data.ibat_total = info->proc_data.ibat[FG_IC_MASTER];
	return 0;
}

/* only support 1S battery, 2P battery todo later */
static int
mca_quick_charge_update_system_soc(struct mca_quick_charge_info *info)
{
	int soc = strategy_class_fg_ops_get_soc();

	if (soc < 0)
		return soc;
	if (soc > 100)
		return -ERANGE;
	info->proc_data.soc = soc;
	return 0;
}

static int mca_quick_charge_update_ibus(struct mca_quick_charge_info *info)
{
	int ret, role = info->proc_data.cur_work_cp;
	int ibus_buck = 0, ibus[CP_ROLE_MAX] = { 0 };
	s64 total;

	if (role != MCA_QUICK_CHG_CP_MASTER && role != MCA_QUICK_CHG_CP_SLAVE &&
	    role != MCA_QUICK_CHG_CP_DUAL)
		return -EINVAL;
	for (int i = CP_ROLE_MASTER; i <= CP_ROLE_SLAVE; i++) {
		if (role != MCA_QUICK_CHG_CP_DUAL && role != i)
			continue;
		ret = platform_class_cp_get_bus_current(i, &ibus[i]);
		if (ret) {
			info->proc_data.error_num[i]++;
			return ret;
		}
		if (ibus[i] < 0)
			return -ERANGE;
	}
	total = (s64)ibus[CP_ROLE_MASTER] + ibus[CP_ROLE_SLAVE];
	if (info->en_buck_parallel_chg) {
		ret = platform_class_buckchg_ops_get_bus_curr(MAIN_BUCK_CHARGER, &ibus_buck);
		if (ret)
			return ret;
		if (ibus_buck < 0)
			return -ERANGE;
		total += ibus_buck / 1000;
	}
	if (total > INT_MAX)
		return -ERANGE;
	/* Publish only a complete sample. Failed reads preserve the old sample. */
	info->proc_data.ibus = total;
	return 0;
}

static int mca_qc_quick_charge_update_ibus(struct mca_quick_charge_info *info)
{
	int ret;
	int ibus;

	ret = platform_class_cp_enable_adc(CP_ROLE_MASTER, true);
	if (ret)
		return ret;
	ret = platform_class_cp_get_bus_current(CP_ROLE_MASTER, &ibus);
	if (ret) {
		info->proc_data.error_num[CP_ROLE_MASTER]++;
		return ret;
	}

	info->proc_data.ibus = ibus;

	return 0;
}

static int mca_qc_quick_charge_update_vbus(struct mca_quick_charge_info *info)
{
	int ret;
	int vbus_mv;

	ret = platform_class_cp_get_bus_voltage(CP_ROLE_MASTER, &vbus_mv);
	if (ret) {
		info->proc_data.error_num[CP_ROLE_MASTER]++;
		return -1;
	}

	info->proc_data.vbus = vbus_mv;

	return 0;
}

/* only support 1S battery now, 2P battery to do later */
static bool mca_qc_check_if_goto_taper(struct mca_quick_charge_info *info)
{
	int taper_vol_hys_mv, ibat_now_ma;
	int vbat_th, soc;
	int delta_fv = READ_ONCE(info->smartchg_data.delta_fv);

	taper_vol_hys_mv =
		(info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3P5) ?
			info->qc3p5_taper_vol_hys :
			info->qc3_taper_vol_hys;

	/* now only support single 1S battery, 1S2P battery to do*/
	info->qc_normal_charge_fv_max_mv =
		info->proc_data.temp_max_fv[FG_IC_MASTER];
	vbat_th = info->qc_normal_charge_fv_max_mv - delta_fv -
		  taper_vol_hys_mv - info->quick_chg_fv_hys;
	mca_log_info("qc_normal_charge_fv_max_mv: %d, vbat_th:%d\n",
		     info->qc_normal_charge_fv_max_mv, vbat_th);
	ibat_now_ma = info->proc_data.ibat_total;

	soc = strategy_class_fg_ops_get_soc();
	if (soc < 0 || soc > 100)
		return true;
	if ((info->proc_data.vbat[FG_IC_MASTER] > vbat_th &&
	     ibat_now_ma < info->qc_taper_fcc_ma) ||
	    soc > info->qc_taper_soc_thr) {
		if (info->fc2_taper_timer++ > MCA_TAPER_TIMEOUT) {
			info->taper_done_no_retry = true;
			mca_log_info("qc taper done\n");
			return true;
		}
	} else {
		info->fc2_taper_timer = 0;
	}

	return false;
}

#define PPS_TAPER_TEMP_THR 34
#define PPS_TAPER_TEMP_OFFSET_THR 32

static bool mca_check_if_goto_hw_taper(struct mca_quick_charge_info *info)
{
	int vbat_now_mv, ibat_now_ma;
	int volt_para_size =
		info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para_size;
	int cur_stage = info->proc_data.cur_stage[FG_IC_MASTER];
	int vbat_th = info->proc_data.cur_volt_para[FG_IC_MASTER]
			      ->volt_para[cur_stage / 2]
			      .voltage;
	int ibat_th = info->pps_taper_fcc_ma;
	int delta_fv = READ_ONCE(info->smartchg_data.delta_fv);
	int temp = 0, fastcharge;

	if (!info->hardware_cv)
		return false;

	if (strategy_class_fg_ops_get_temperature(&temp))
		return true;
	if (info->cp_switch_pmic_th) {
		int temp_offset_flag = 0;
		if (strategy_class_fg_get_temp_offset_flag(&temp_offset_flag))
			return true;
		fastcharge = strategy_class_fg_get_fastcharge();
		if (fastcharge < 0)
			return true;
		if ((temp / 10 > PPS_TAPER_TEMP_THR ||
		     (temp / 10 > PPS_TAPER_TEMP_OFFSET_THR &&
		      temp_offset_flag)) &&
		    fastcharge)
			ibat_th = info->pps_high_taper_fcc_ma;
	} else {
		if (temp >= 300 && temp < 400)
			ibat_th = info->pps_middle_taper_fcc_ma;
		else if (temp >= 400)
			ibat_th = info->pps_high_taper_fcc_ma;
	}
	vbat_now_mv = info->proc_data.vbat[FG_IC_MASTER];
	ibat_now_ma = info->proc_data.ibat_total;

	/* last quick charge stage */
	if ((cur_stage / 2) == (volt_para_size - 1)) {
		vbat_th = vbat_th - delta_fv - info->pps_taper_vol_hys -
			  info->quick_chg_fv_hys;
		mca_log_info(
			"check if goto hw taper vbat: %d, vbat_th: %d, ibat: %d, ibat_th: %d, count: %d, quick_chg_fv_hys: %d\n",
			vbat_now_mv, vbat_th, ibat_now_ma, ibat_th,
			info->fc2_taper_timer, info->quick_chg_fv_hys);

		if (vbat_now_mv >= vbat_th && ibat_now_ma < ibat_th) {
			if (info->fc2_taper_timer++ > MCA_TAPER_TIMEOUT) {
				info->taper_done_no_retry = true;
				mca_log_info("pps taper done\n");
				return true;
			}
		} else {
			info->fc2_taper_timer = 0;
		}
	}

	return false;
}

#define PDO_9V_VOLATGE 9000
static bool stategy_quickchg_is_pdo_9v(struct mca_quick_charge_info *info)
{
	struct adapter_power_cap_info cap_info;
	bool is_support_9v = false;
	int ret = 0;

	if (info->proc_data.adp_type != XM_CHARGER_TYPE_PD &&
	    info->proc_data.adp_type != XM_CHARGER_TYPE_PPS &&
	    info->proc_data.adp_type != XM_CHARGER_TYPE_PD_VERIFY)
		return false;

	ret = protocol_class_get_adapter_power_cap(ADAPTER_PROTOCOL_PD,
						   &cap_info);
	if (ret)
		return false;

	if (cap_info.nums <= 0 || cap_info.nums > ARRAY_SIZE(cap_info.cap)) {
		mca_log_info(" pd 2.0 pwr_cap.nums is null\n");
		return false;
	}

	for (int i = 0; i < cap_info.nums; i++) {
		if (cap_info.cap[i].max_voltage ==
			    cap_info.cap[i].min_voltage &&
		    cap_info.cap[i].max_voltage == PDO_9V_VOLATGE) {
			is_support_9v = true;
			mca_log_info("pdo[%d] can support 9v: %d\n", i,
				     is_support_9v);
			break;
		}
	}

	return is_support_9v;
}

static int
mca_quick_charge_req_adp_volt_and_cur(struct mca_quick_charge_info *info)
{
	int pd_request_volt;

	/* Fixed PDO fallback is independent of the old APDO's minimum voltage. */
	if (info->proc_data.adp_type == XM_CHARGER_TYPE_PD ||
	    ((info->proc_data.adp_type == XM_CHARGER_TYPE_PPS ||
	      info->proc_data.adp_type == XM_CHARGER_TYPE_PD_VERIFY) &&
	     info->pd_switch_to_pmic)) {
		pd_request_volt =
			stategy_quickchg_is_pdo_9v(info) &&
					!READ_ONCE(info->trigger_antr_burn) ?
				MCA_QUICK_PD_FIXED_CHG_ADP_DEFAULT_VOLT :
				MCA_QUICK_CHG_ADP_DEFAULT_VOLT;
		return protocol_class_pd_set_fixed_volt(TYPEC_PORT_0,
							pd_request_volt);
	}

	if (info->proc_data.adp_type != XM_CHARGER_TYPE_PPS &&
	    info->proc_data.adp_type != XM_CHARGER_TYPE_PD_VERIFY &&
	    info->proc_data.adp_type != XM_CHARGER_TYPE_HVDCP3_B &&
	    info->proc_data.adp_type != XM_CHARGER_TYPE_HVDCP3P5)
		return -EOPNOTSUPP;
	if (info->proc_data.cur_adp_cur <= 0 ||
	    info->proc_data.max_adp_curr <= 0 ||
	    info->proc_data.cur_adp_volt <= 0 ||
	    info->proc_data.min_adp_volt <= 0 ||
	    info->proc_data.max_adp_volt < info->proc_data.min_adp_volt)
		return -ERANGE;
	info->proc_data.cur_adp_cur =
		min(info->proc_data.cur_adp_cur, info->proc_data.max_adp_curr);
	info->proc_data.cur_adp_volt =
		min(info->proc_data.cur_adp_volt, info->proc_data.max_adp_volt);
	if (info->proc_data.cur_adp_volt < info->proc_data.min_adp_volt)
		return -ERANGE;

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3_B ||
	    info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3P5)
		return protocol_class_qc_set_volt(TYPEC_PORT_0,
						  info->proc_data.cur_adp_volt);
	return protocol_class_set_adapter_volt_and_curr(
		info->proc_data.cur_protocol, info->proc_data.cur_adp_volt,
		info->proc_data.cur_adp_cur);
}

static void
mca_quick_charge_reset_charge_para(struct mca_quick_charge_info *info)
{
	info->online = 0;
	info->is_platform_qc = false;
	info->taper_done_no_retry = false;
	info->pd_switch_to_pmic = false;
	info->fc2_taper_timer = 0;
	info->proc_data.sw_ocp_curr = 0;
	/* Protection votes remain latched until their provider clears them. */
	memset(&info->runtime, 0, sizeof(info->runtime));
	info->runtime.qc_get_vbus_change_trend_ibatt_change = 1;
	info->runtime.qc_get_vbus_change_trend_vbatt_change = 1;
	info->single_cp_buck_disabled = false;
}

static void mca_quick_charge_record_error(int *ret, int error)
{
	if (!*ret && error)
		*ret = error;
}

static int mca_quick_charge_busucp(struct mca_quick_charge_info *info,
				   bool enable)
{
	int ret = 0, role = info->proc_data.cur_work_cp;

	if (role < MCA_QUICK_CHG_CP_MASTER || role > MCA_QUICK_CHG_CP_DUAL ||
	    (role != MCA_QUICK_CHG_CP_MASTER &&
	     info->cp_type != MCA_CP_TYPE_PARALLEL))
		return -EINVAL;
	for (int i = CP_ROLE_MASTER; i <= CP_ROLE_SLAVE; i++) {
		if (enable ? (i == CP_ROLE_SLAVE &&
			      info->cp_type != MCA_CP_TYPE_PARALLEL) :
			     (role != MCA_QUICK_CHG_CP_DUAL && role != i))
			continue;
		mca_quick_charge_record_error(
			&ret, platform_class_cp_enable_busucp(i, enable));
	}
	return ret;
}

static int mca_quick_charge_stop_charging(struct mca_quick_charge_info *info)
{
	int ret = 0, rc;
	int vbus_mv = 0;
	int check_count = 0;

	mca_log_err("stop charge\n");
	info->stop_pending = true;
	info->proc_data.stop_charging = true;
	cancel_delayed_work(&info->vfc_work);
	ret = platform_class_cp_set_charging_enable(CP_ROLE_MASTER, false);
	if (info->cp_type == MCA_CP_TYPE_PARALLEL) {
		rc = platform_class_cp_set_charging_enable(CP_ROLE_SLAVE,
							   false);
		if (!ret)
			ret = rc;
	}
	info->proc_data.cp_iic_ok = !ret;
	mca_quick_charge_record_error(&ret,
				      mca_quick_charge_busucp(info, true));
	if (READ_ONCE(info->stopping))
		mca_quick_charge_record_error(
			&ret, mca_vote(info->input_suspend_voter, "wire_qc",
				       true, 1));
	/* Always attempt the gauge reset, including when a pump failed to stop. */
	rc = strategy_class_fg_set_fastcharge(false);
	if (!ret)
		ret = rc;
	if (ret)
		goto out;
	info->proc_data.ffc_flag = false;
	info->mult_to_single_cnt = 0;
	ret = platform_class_cp_set_default_fsw(CP_ROLE_MASTER);
	if (info->cp_type == MCA_CP_TYPE_PARALLEL) {
		rc = platform_class_cp_set_default_fsw(CP_ROLE_SLAVE);
		if (!ret)
			ret = rc;
	}
	if (ret)
		goto out;

	memset(info->proc_data.ibus_queue.data, 0,
	       sizeof(info->proc_data.ibus_queue.data));
	info->proc_data.ibus_queue.index = 0;
	info->proc_data.ibus_queue.count = 0;
	info->proc_data.ibus_queue.sum = 0;
	info->proc_data.ibus_queue.avg = 0;
	info->check_vbat_ov = false;
	info->proc_data.dual_cp_count = 0;

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3_B ||
	    info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3P5)
		info->proc_data.cur_adp_volt =
			MCA_QUICK_QC_CHG_ADP_DEFAULT_VOLT;
	else
		info->proc_data.cur_adp_volt =
			MCA_QUICK_PD_FIXED_CHG_ADP_DEFAULT_VOLT;
	if (READ_ONCE(info->trigger_antr_burn))
		info->proc_data.cur_adp_volt = MCA_QUICK_CHG_ADP_DEFAULT_VOLT;
	info->proc_data.cur_adp_cur = MCA_QUICK_CHG_ADP_DEFAULT_CURR;
	info->pd_switch_to_pmic = true;
	/* After physical detach no adapter command is required, but the CP and
	 * gauge writes above must still succeed before clearing software state.
	 */
	if (info->online) {
		ret = platform_class_cp_enable_adc(CP_ROLE_MASTER, true);
		if (ret)
			goto out;
		do {
			if ((info->proc_data.adp_type ==
				     XM_CHARGER_TYPE_PD_VERIFY ||
			     info->proc_data.adp_type == XM_CHARGER_TYPE_PPS) &&
			    info->pmic_chg_need_fixed_volt)
				ret = protocol_class_pd_set_fixed_volt(
					TYPEC_PORT_0,
					MCA_QUICK_CHG_ADP_DEFAULT_VOLT);
			else
				ret = mca_quick_charge_req_adp_volt_and_cur(
					info);
			rc = platform_class_cp_get_bus_voltage(CP_ROLE_MASTER,
							       &vbus_mv);
			if (!ret && !rc && vbus_mv > 0 &&
			    vbus_mv < MCA_QUICK_CHG_VBUS_OK_HIGH_TH)
				break;
			ret = ret ? ret : rc ? rc : -ETIMEDOUT;
			if (++check_count == 10)
				goto out;
			msleep(300);
		} while (true);
	}

	if (info->proc_data.cp_iic_ok) {
		mca_quick_charge_record_error(
			&ret, platform_class_cp_set_mode(CP_ROLE_MASTER,
							 CP_MODE_FORWARD_2_1));
		if (info->cp_type == MCA_CP_TYPE_PARALLEL)
			mca_quick_charge_record_error(
				&ret,
				platform_class_cp_set_mode(
					CP_ROLE_SLAVE, CP_MODE_FORWARD_2_1));
	}
	if (ret)
		goto out;
	if (info->en_buck_parallel_chg) {
		ret = strategy_quickchg_enable_buck_charging(info, 0, 0, false);
		if (ret)
			goto out;
	}

	if (info->pmic_single_cp_chg) {
		ret = strategy_quickchg_single_cp_cleanup(info);
		if (ret)
			goto out;
	}

	/* Unbind/shutdown must not resume Buck or release shared policy votes. */
	if (READ_ONCE(info->stopping)) {
		ret = platform_class_cp_enable_adc(CP_ROLE_MASTER, false);
		if (info->cp_type == MCA_CP_TYPE_PARALLEL)
			mca_quick_charge_record_error(
				&ret, platform_class_cp_enable_adc(
					      CP_ROLE_SLAVE, false));
		if (ret)
			goto out;
		goto stopped;
	}
	mca_quick_charge_record_error(&ret, mca_vote(info->input_suspend_voter,
						     "wire_qc", false, 0));
	mca_quick_charge_record_error(&ret,
				      mca_vote(info->buck_charge_curr_voter,
					       "wire_qc", false, 0));
	if (info->proc_data.cp_iic_ok) {
		mca_quick_charge_record_error(
			&ret,
			platform_class_cp_enable_adc(CP_ROLE_MASTER, false));
		if (info->cp_type == MCA_CP_TYPE_PARALLEL)
			mca_quick_charge_record_error(
				&ret, platform_class_cp_enable_adc(
					      CP_ROLE_SLAVE, false));
	}
	memset(info->proc_data.cur_stage, 0, sizeof(info->proc_data.cur_stage));
	memset(&(info->proc_data.secure_info), 0,
	       sizeof(info->proc_data.secure_info));
	if (info->support_base_flip && info->master_batt_close) {
		int term_volt =
			mca_get_client_vote(info->term_volt_voter, "jeita");

		mca_quick_charge_record_error(
			&ret,
			platform_class_buckchg_ops_set_term_volt(
				MAIN_BUCK_CHARGER,
				term_volt +
					MCA_QUICK_CHG_BASE_CLOSE_VTERM_OFFSET));
		mca_quick_charge_record_error(
			&ret, mca_vote(info->flip_charge_curr_voter,
				       "base_close_curr", true,
				       info->base_close_curr));
		if (!ret)
			info->master_batt_close = false;
	}
	if (info->support_base_flip)
		mca_quick_charge_record_error(
			&ret, mca_rerun_election(info->flip_charge_curr_voter));
	if (ret)
		goto out;
stopped:
	info->stop_pending = false;
	info->proc_data.stop_charging = false;
	if (info->proc_data.charge_flag != MCA_QUICK_CHG_STS_CHARGE_DONE)
		info->proc_data.charge_flag = MCA_QUICK_CHG_STS_NO_CHARGING;
	if (info->detach_pending && !info->online) {
		memset(&info->proc_data, 0, sizeof(info->proc_data));
		mca_quick_charge_reset_charge_para(info);
		info->detach_pending = false;
		info->type_update_pending = false;
	} else if (info->type_update_pending && !READ_ONCE(info->stopping)) {
		mca_quick_charge_apply_type(info);
	}
out:
	if (ret) {
		mca_log_err("incomplete stop, keeping retry state: %d\n", ret);
		if (!READ_ONCE(info->stopping))
			schedule_delayed_work(&info->monitor_work,
					      msecs_to_jiffies(1000));
	}
	return ret;
}

static int
mca_quick_charge_adjust_adapter_mode(struct mca_quick_charge_info *info)
{
	int i, ret;
	int mode = 0;
	int ratio = 1;
	int max_volt;
	struct adapter_power_cap_info cap_info;

	ret = protocol_class_get_adapter_power_cap(info->proc_data.cur_protocol,
						   &cap_info);
	if (ret)
		return ret;

	if (cap_info.nums <= 0 || cap_info.nums > ARRAY_SIZE(cap_info.cap) ||
	    cap_info.nums > ARRAY_SIZE(info->proc_data.adp_info))
		return -EINVAL;

	/*
	 * A source may advertise fewer APDOs after a capability change
	 * without a detach. The selector scans until a zero-voltage slot.
	 * Rebuild the per-mode state from this capability list only.
	 */
	memset(info->proc_data.adp_info, 0, sizeof(info->proc_data.adp_info));
	memset(info->proc_data.adp_mode_power, 0,
	       sizeof(info->proc_data.adp_mode_power));
	memset(info->proc_data.adp_info_index, 0,
	       sizeof(info->proc_data.adp_info_index));

	if (info->batt_type == MCA_BATTERY_TYPE_SERIES ||
	    info->batt_type == MCA_BATTERY_TYPE_SINGLE_SERIES)
		ratio = 2;

	for (i = 0; i < cap_info.nums; i++) {
		mca_log_info("volt max %d,volt min %d,cur %d\n",
			     cap_info.cap[i].max_voltage,
			     cap_info.cap[i].min_voltage,
			     cap_info.cap[i].max_current);

		if (cap_info.cap[i].max_voltage == 0)
			break;

		memcpy(&info->proc_data.adp_info[i].cap_info, &cap_info.cap[i],
		       sizeof(struct adapter_power_cap));
		if (cap_info.cap[i].max_voltage >=
			    MCA_QUICK_CHG_DIV4_VOLT_TH_HIGH * ratio &&
		    cap_info.cap[i].min_voltage <=
			    MCA_QUICK_CHG_DIV4_VOLT_TH_LOW * ratio) {
			if (info->proc_data.adp_type == XM_CHARGER_TYPE_PPS ||
			    info->is_eu_model) {
				info->proc_data.adp_info[i].adp_mode |=
					MCA_QUICK_CHG_MODE_DIV_4;
				mode |= MCA_QUICK_CHG_MODE_DIV_4;
				max_volt =
					min(MCA_QUICK_CHG_DIV4_MAX_VOLT * ratio,
					    cap_info.cap[i].max_voltage);
				info->proc_data.adp_mode_power[2] = max(
					info->proc_data.adp_mode_power[2],
					max_volt * cap_info.cap[i].max_current /
						1000);
			}
		}

		if (cap_info.cap[i].max_voltage >=
			    MCA_QUICK_CHG_DIV2_VOLT_TH_HIGH * ratio &&
		    cap_info.cap[i].min_voltage <=
			    MCA_QUICK_CHG_DIV2_VOLT_TH_LOW * ratio) {
			info->proc_data.adp_info[i].adp_mode |=
				MCA_QUICK_CHG_MODE_DIV_2;
			mode |= MCA_QUICK_CHG_MODE_DIV_2;
			max_volt = min(MCA_QUICK_CHG_DIV2_MAX_VOLT * ratio,
				       cap_info.cap[i].max_voltage);
			info->proc_data.adp_mode_power[1] = max(
				info->proc_data.adp_mode_power[1],
				max_volt * cap_info.cap[i].max_current / 1000);
		}

		if (cap_info.cap[i].max_voltage >=
			    MCA_QUICK_CHG_DIV1_VOLT_TH_HIGH * ratio &&
		    cap_info.cap[i].min_voltage <=
			    MCA_QUICK_CHG_DIV1_VOLT_TH_LOW * ratio) {
			info->proc_data.adp_info[i].adp_mode |=
				MCA_QUICK_CHG_MODE_DIV_1;
			mode |= MCA_QUICK_CHG_MODE_DIV_1;
			max_volt = min(MCA_QUICK_CHG_DIV1_MAX_VOLT * ratio,
				       cap_info.cap[i].max_voltage);
			info->proc_data.adp_mode_power[0] = max(
				info->proc_data.adp_mode_power[0],
				max_volt * cap_info.cap[i].max_current / 1000);
		}

		mca_log_info("index %d, max_power %d %d %d, adp_mode %d", i,
			     info->proc_data.adp_mode_power[0],
			     info->proc_data.adp_mode_power[1],
			     info->proc_data.adp_mode_power[2],
			     info->proc_data.adp_info[i].adp_mode);
	}

	if (!mode)
		return -1;

	info->proc_data.adp_mode = mode;

	return 0;
}

static int
mca_select_cp_work_mode_by_current(struct mca_quick_charge_info *info, int cur)
{
	int idx = info->cur_cp_work_mode;
	int lo, hi, i;

	if (idx >= CHG_MODE_MAX) {
		mca_log_err(
			"current work mode abnormal, try to get from proc_data\n");
		switch (info->proc_data.work_mode) {
		case MCA_QUICK_CHG_MODE_DIV_1:
			idx = 0;
			break;
		case MCA_QUICK_CHG_MODE_DIV_2:
			idx = 1;
			break;
		case MCA_QUICK_CHG_MODE_DIV_4:
			idx = 2;
			break;
		default:
			mca_log_err("proc_data work mode abnormal!\n");
			return -1;
		}
		info->cur_cp_work_mode = idx;
	}

	lo = info->cp_mode_switch_threshold[idx][0];
	hi = info->cp_mode_switch_threshold[idx][1];
	if (cur >= lo && cur <= hi)
		return idx;

	if (cur > hi) {
		for (i = idx + 1; i < CHG_MODE_MAX; i++) {
			lo = info->cp_mode_switch_threshold[i][0];
			hi = info->cp_mode_switch_threshold[i][1];
			if (cur >= lo && cur <= hi)
				return i;
		}
	} else {
		for (i = idx - 1; i >= 0; i--) {
			lo = info->cp_mode_switch_threshold[i][0];
			hi = info->cp_mode_switch_threshold[i][1];
			if (cur >= lo && cur <= hi)
				return i;
		}
	}

	return idx;
}

static int
mca_quick_charge_select_cur_work_mode(struct mca_quick_charge_info *info)
{
	int i;
	int ibat_tmp;
	int ibat_max[CHG_MODE_MAX] = { 0 };
	int adp_max_cur[CHG_MODE_MAX] = { 0 };
	int matched[CHG_MODE_MAX] = { 0 };
	int index = 0;
	int adp_index;
	int adp_mode;
	int zimi_cypress_flag = 0;
	struct adapter_power_cap *cap_info;

	for (i = 0; i < ADAPTER_CAP_MAX_NR; i++) {
		if (info->proc_data.adp_info[i].cap_info.max_voltage == 0)
			break;

		cap_info = &info->proc_data.adp_info[i].cap_info;
		adp_mode = info->proc_data.adp_info[i].adp_mode;
		if (info->cur_support_mode & adp_mode &
		    MCA_QUICK_CHG_MODE_DIV_4) {
			ibat_tmp = min(info->div_max_curr[CHG_MODE_DIV4],
				       cap_info->max_current * 4);
			if (ibat_tmp >= ibat_max[CHG_MODE_DIV4] &&
			    cap_info->max_current >=
				    adp_max_cur[CHG_MODE_DIV4]) {
				info->proc_data.adp_info_index[CHG_MODE_DIV4] =
					i;
				ibat_max[CHG_MODE_DIV4] = ibat_tmp;
				adp_max_cur[CHG_MODE_DIV4] =
					cap_info->max_current;
				matched[CHG_MODE_DIV4]++;
			}
		}

		if (info->cur_support_mode & adp_mode &
		    MCA_QUICK_CHG_MODE_DIV_2) {
			ibat_tmp = min(info->div_max_curr[CHG_MODE_DIV2],
				       cap_info->max_current * 2);
			if (ibat_tmp >= ibat_max[CHG_MODE_DIV2] &&
			    cap_info->max_current >=
				    adp_max_cur[CHG_MODE_DIV2]) {
				info->proc_data.adp_info_index[CHG_MODE_DIV2] =
					i;
				ibat_max[CHG_MODE_DIV2] = ibat_tmp;
				adp_max_cur[CHG_MODE_DIV2] =
					cap_info->max_current;
				matched[CHG_MODE_DIV2]++;
			}
		}

		if (info->cur_support_mode & adp_mode &
		    MCA_QUICK_CHG_MODE_DIV_1) {
			ibat_tmp = min(info->div_max_curr[CHG_MODE_DIV1],
				       cap_info->max_current * 1);
			if (ibat_tmp >= ibat_max[CHG_MODE_DIV1] &&
			    cap_info->max_current >=
				    adp_max_cur[CHG_MODE_DIV1]) {
				info->proc_data.adp_info_index[CHG_MODE_DIV1] =
					i;
				ibat_max[CHG_MODE_DIV1] = ibat_tmp;
				adp_max_cur[CHG_MODE_DIV1] =
					cap_info->max_current;
				matched[CHG_MODE_DIV1]++;
			}
		}
	}

	if (!matched[CHG_MODE_DIV1] && !matched[CHG_MODE_DIV2] &&
	    !matched[CHG_MODE_DIV4]) {
		mca_log_err("no cap and cp mode matched!\n");
		return -1;
	}

	for (i = 0; i < CHG_MODE_MAX; i++) {
		mca_log_info("div%lu ibat_max %d index %d matched:%d", BIT(i),
			     ibat_max[i], info->proc_data.adp_info_index[i],
			     matched[i]);
		if (ibat_max[i] > ibat_max[index])
			index = i;
	}

	adp_index = info->proc_data.adp_info_index[index];
	info->proc_data.cur_adp_index = adp_index;
	info->proc_data.max_ibat_final = ibat_max[index];
	mca_log_info("index: %d, adp_index: %d\n", index, adp_index);
	info->proc_data.work_mode = BIT(index);
	info->cur_cp_work_mode = index;
	info->cp_default_work_mode = index;
	info->proc_data.min_adp_volt =
		info->proc_data.adp_info[adp_index].cap_info.min_voltage;
	info->proc_data.max_adp_volt =
		info->proc_data.adp_info[adp_index].cap_info.max_voltage;
	info->proc_data.max_adp_curr =
		info->proc_data.adp_info[adp_index].cap_info.max_current;
	info->proc_data.max_power = (info->proc_data.max_adp_volt *
				     info->proc_data.max_adp_curr) /
				    1000000;

	(void)protocol_class_pd_get_zimi_cypress_flag(TYPEC_PORT_0,
						      &zimi_cypress_flag);
	if (zimi_cypress_flag == 1 &&
	    info->proc_data.min_adp_volt != info->proc_data.max_adp_volt)
		info->proc_data.max_adp_volt -= MCA_ZIMI_CYPRESS_HYS_MV;

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_PD_VERIFY &&
	    !zimi_cypress_flag &&
	    info->proc_data.min_adp_volt != info->proc_data.max_adp_volt &&
	    info->proc_data.max_adp_volt > MCA_PPS_MAX_VOLT)
		info->proc_data.max_adp_volt -= MCA_THIRD_PARTY_PPS_HYS_MV;

	mca_log_info(
		"min_adp_volt: %d, max_adp_volt: %d, max_adp_curr: %d, zimi_cypress_flag: %d\n",
		info->proc_data.min_adp_volt, info->proc_data.max_adp_volt,
		info->proc_data.max_adp_curr, zimi_cypress_flag);

	return 0;
}

static void
mca_quick_charge_update_work_mode_para(struct mca_quick_charge_info *info)
{
	switch (info->proc_data.work_mode) {
	case MCA_QUICK_CHG_MODE_DIV_1:
		info->proc_data.ratio = MCA_QUICK_CHG_MODE_DIV_1;
		info->proc_data.cur_cp_mode = CP_MODE_FORWARD_1_1;
		info->proc_data.delta_volt =
			info->div_delta_volt[CHG_MODE_DIV1];
		info->proc_data.single_curr =
			info->div_single_curr[CHG_MODE_DIV1];
		info->proc_data.max_curr = info->div_max_curr[CHG_MODE_DIV1];
		info->proc_data.delta_ibat =
			info->div_delta_ibat[CHG_MODE_DIV1];
		info->proc_data.multi_ibus_th =
			info->multi_ibus_th[CHG_MODE_DIV1];
		info->proc_data.again_multi_ibus_th =
			info->again_multi_ibus_th[CHG_MODE_DIV1];
		info->proc_data.open_path = info->open_path_th[CHG_MODE_DIV1];
		info->proc_data.ibus_inc =
			info->ibus_inc_hysteresis[CHG_MODE_DIV1];
		info->proc_data.ibus_dec =
			info->ibus_dec_hysteresis[CHG_MODE_DIV1];
		info->proc_data.thermal_cur = info->thermal_cur[CHG_MODE_DIV1];
		info->proc_data.cp_path_enable =
			info->sysfs_data.cp_path_enable[CHG_MODE_DIV1];
		info->proc_data.ibus_compensation =
			info->ibus_compensation[CHG_MODE_DIV1];
		break;
	case MCA_QUICK_CHG_MODE_DIV_2:
		info->proc_data.cur_cp_mode = CP_MODE_FORWARD_2_1;
		info->proc_data.ratio = MCA_QUICK_CHG_MODE_DIV_2;
		info->proc_data.delta_volt =
			info->div_delta_volt[CHG_MODE_DIV2];
		info->proc_data.single_curr =
			info->div_single_curr[CHG_MODE_DIV2];
		info->proc_data.max_curr = info->div_max_curr[CHG_MODE_DIV2];
		info->proc_data.delta_ibat =
			info->div_delta_ibat[CHG_MODE_DIV2];
		info->proc_data.multi_ibus_th =
			info->multi_ibus_th[CHG_MODE_DIV2];
		info->proc_data.again_multi_ibus_th =
			info->again_multi_ibus_th[CHG_MODE_DIV2];
		info->proc_data.open_path = info->open_path_th[CHG_MODE_DIV2];
		info->proc_data.ibus_inc =
			info->ibus_inc_hysteresis[CHG_MODE_DIV2];
		info->proc_data.ibus_dec =
			info->ibus_dec_hysteresis[CHG_MODE_DIV2];
		info->proc_data.thermal_cur = info->thermal_cur[CHG_MODE_DIV2];
		info->proc_data.cp_path_enable =
			info->sysfs_data.cp_path_enable[CHG_MODE_DIV2];
		info->proc_data.ibus_compensation =
			info->ibus_compensation[CHG_MODE_DIV2];
		break;
	case MCA_QUICK_CHG_MODE_DIV_4:
		info->proc_data.cur_cp_mode = CP_MODE_FORWARD_4_1;
		info->proc_data.ratio = MCA_QUICK_CHG_MODE_DIV_4;
		info->proc_data.delta_volt =
			info->div_delta_volt[CHG_MODE_DIV4];
		info->proc_data.single_curr =
			info->div_single_curr[CHG_MODE_DIV4];
		info->proc_data.max_curr = info->div_max_curr[CHG_MODE_DIV4];
		info->proc_data.delta_ibat =
			info->div_delta_ibat[CHG_MODE_DIV4];
		info->proc_data.multi_ibus_th =
			info->multi_ibus_th[CHG_MODE_DIV4];
		info->proc_data.again_multi_ibus_th =
			info->again_multi_ibus_th[CHG_MODE_DIV4];
		info->proc_data.open_path = info->open_path_th[CHG_MODE_DIV4];
		info->proc_data.ibus_inc =
			info->ibus_inc_hysteresis[CHG_MODE_DIV4];
		info->proc_data.ibus_dec =
			info->ibus_dec_hysteresis[CHG_MODE_DIV4];
		info->proc_data.thermal_cur = info->thermal_cur[CHG_MODE_DIV4];
		info->proc_data.cp_path_enable =
			info->sysfs_data.cp_path_enable[CHG_MODE_DIV4];
		info->proc_data.ibus_compensation =
			info->ibus_compensation[CHG_MODE_DIV4];
		break;
	default:
		break;
	}
	mca_log_info(
		"delta_volt: %d, single_curr: %d, max_curr: %d, work_mode: %d\n",
		info->proc_data.delta_volt, info->proc_data.single_curr,
		info->proc_data.max_curr, info->proc_data.work_mode);
}

static int mca_get_cpmode_unrelated_fcc(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	int cur_stage = proc_data->cur_stage[FG_IC_MASTER];
	int cur_max = proc_data->cur_volt_para[FG_IC_MASTER]
			      ->volt_para[cur_stage / 2]
			      .current_max;
	int delta_cur = READ_ONCE(info->smartchg_data.delta_ichg);
	int thermal_cur;
	int fcc;

	mca_log_info("cur_stage %d cur_max %d delta_cur %d cur_work_cp %d\n",
		     cur_stage, cur_max, delta_cur, proc_data->cur_work_cp);
	if (info->dtpt_status)
		cur_max = cur_max * MCA_DTPT_MOLECULE_SCALE /
			  MCA_DTPT_DENOM_SCALE;
	else
		cur_max = cur_max - delta_cur;

	if (proc_data->cur_work_cp != MCA_QUICK_CHG_CP_DUAL)
		thermal_cur = READ_ONCE(
			proc_data->thermal_cur[MCA_QUICK_CHG_CH_SINGLE]);
	else
		thermal_cur = READ_ONCE(
			proc_data->thermal_cur[MCA_QUICK_CHG_CH_MULTI]);
	if (thermal_cur)
		cur_max = min(cur_max, thermal_cur);
	if (proc_data->secure_info.secure_cur)
		cur_max = min(cur_max, proc_data->secure_info.secure_cur);
	fcc = min(cur_max, proc_data->temp_max_cur[FG_IC_MASTER]);
	mca_log_info(
		"cur_max %d secure_cur %d temp_max_cur %d thermal_cur %d\n",
		cur_max, proc_data->secure_info.secure_cur,
		proc_data->temp_max_cur[FG_IC_MASTER], thermal_cur);

	proc_data->cur_max_ibat = fcc;

	return fcc;
}

static void mca_cp_check_initial_mode(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	int cur_stage = proc_data->cur_stage[FG_IC_MASTER];
	int vbat = proc_data->vbat[FG_IC_MASTER];
	int volt_para_size =
		proc_data->cur_volt_para[FG_IC_MASTER]->volt_para_size;
	int adp_min_volt;
	int fcc, select_mode;

	if (!info->support_mode_switch)
		return;

	if ((unsigned int)proc_data->cur_adp_index >= MCA_QUICK_CHG_ADP_CAP_MAX)
		return;
	adp_min_volt = proc_data->adp_info[proc_data->cur_adp_index]
			       .cap_info.min_voltage;

	mca_log_info(
		"volt_para_size: %d, cur_stage: %d, vbat: %d, adp_min_volt: %d\n",
		volt_para_size, cur_stage, vbat, adp_min_volt);

	info->no_div1_flag = (vbat <= adp_min_volt);

	if (info->last_stage_flag) {
		mca_log_info("last charging stage, use default mode\n");
		return;
	}
	if (cur_stage >= 2 * volt_para_size - 2) {
		info->last_stage_flag = true;
		mca_log_info("last charging stage, use default mode\n");
		return;
	}

	fcc = mca_get_cpmode_unrelated_fcc(info);
	select_mode = mca_select_cp_work_mode_by_current(info, fcc);
	mca_log_info(
		"mode_unrelated_fcc: %d, current mode: %d, select mode: %d\n",
		fcc, info->cur_cp_work_mode, select_mode);

	if (select_mode == 0 && info->no_div1_flag) {
		mca_log_info("vbat too low, won't use div1 mode\n");
		return;
	}
	if (select_mode > info->cp_default_work_mode) {
		mca_log_info(
			"selected mode higher than default mode, use default mode\n");
		select_mode = info->cp_default_work_mode;
	}
	if (select_mode < 0 || select_mode >= CHG_MODE_MAX ||
	    !(info->cur_support_mode & BIT(select_mode))) {
		mca_log_err("selected mode abnormal!\n");
		return;
	}
	if (select_mode != info->cur_cp_work_mode) {
		info->cur_cp_work_mode = select_mode;
		info->proc_data.work_mode = BIT(select_mode);
		mca_quick_charge_update_work_mode_para(info);
	}
}

#define OVER_CURRENT_COUNT 3
#define BELOW_CURRENT_COUNT 3
#define BASE_FCC_MA_HYS 100
#define BASE_BELOW_FCC_MA_HYS 500
static int mca_quick_get_parallel_volt_para(struct mca_quick_charge_info *info,
					    int fg_index, bool init)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	struct mca_quick_charge_batt_para_info *base_flip_para =
		&(info->base_flip_para[fg_index]);
	struct mca_quick_charge_temp_para *temp_para;
	int i, old_index;
	int ret = 0, temp = 0;

	ret = platform_fg_ops_get_temp(fg_index, &temp);
	if (ret) {
		mca_log_err("get flip batt temp fail\n");
		return ret;
	}
	temp /= 10;
	mca_log_info("fg[%d]_temp = %d\n", fg_index, temp);

	for (i = 0; i < base_flip_para->temp_para_size; i++) {
		temp_para = &base_flip_para->temp_info[i].temp_para;
		if (temp < temp_para->temp_low || temp >= temp_para->temp_high)
			continue;

		mca_log_info("fg_index %d, temp_para_index new %d, old %d\n",
			     fg_index, i,
			     proc_data->parall_temp_para_index[fg_index]);

		if (!temp_para->max_current) {
			mca_log_info("%d temp is out of range\n", fg_index);
			if (!init) {
				if (proc_data->parall_temp_para_index[fg_index] <
				    i)
					proc_data->parall_temp_hys_en[fg_index] =
						MCA_QUICK_TEMP_HYS_HIGH;
				if (i <
				    proc_data->parall_temp_para_index[fg_index])
					proc_data->parall_temp_hys_en[fg_index] =
						MCA_QUICK_TEMP_HYS_LOW;
			}
			return -1;
		}

		if (!init) {
			if (proc_data->parall_temp_para_index[fg_index] == i)
				return 0;

			old_index = proc_data->temp_para_index[fg_index];
			if (old_index < i) {
				if (temp <=
				    temp_para->temp_low +
					    temp_para->low_temp_hysteresis) {
					mca_log_info(
						"temperature not low enough, zone not change\n");
					return 0;
				}
			} else if (i < old_index &&
				   temp_para->temp_high -
						   temp_para->high_temp_hysteresis <=
					   temp) {
				mca_log_info(
					"temperature not high enough, zone not change\n");
				return 0;
			}
		} else {
			if (proc_data->parall_temp_hys_en[fg_index] ==
			    MCA_QUICK_TEMP_HYS_LOW) {
				if (temp <=
				    temp_para->temp_low +
					    temp_para->low_temp_hysteresis) {
					mca_log_info(
						"hys high not satisfied\n");
					return -1;
				}
			} else if (proc_data->parall_temp_hys_en[fg_index] ==
					   MCA_QUICK_TEMP_HYS_HIGH &&
				   temp_para->temp_high -
						   temp_para->high_temp_hysteresis <=
					   temp) {
				mca_log_info("hys high not satisfied\n");
				return -1;
			}
			proc_data->parall_temp_hys_en[fg_index] =
				MCA_QUICK_TEMP_HYS_DIS;
		}

		proc_data->parall_temp_para_index[fg_index] = i;
		proc_data->parall_zone_changed[fg_index] = 1;

		if (proc_data->adp_type == XM_CHARGER_TYPE_PPS &&
		    base_flip_para->temp_info[i].volt_ffc_info.volt_para_size &&
		    !info->parall_force_normal_volt_para[fg_index]) {
			mca_log_info("select ffc volt para\n");
			proc_data->cur_volt_paraller[fg_index] =
				&base_flip_para->temp_info[i].volt_ffc_info;
			return 0;
		}
		if (base_flip_para->temp_info[i].volt_info.volt_para_size) {
			mca_log_info("select normal volt para\n");
			proc_data->cur_volt_paraller[fg_index] =
				&base_flip_para->temp_info[i].volt_info;
			info->parall_force_normal_volt_para[fg_index] = false;
			return 0;
		}
		mca_log_err("no volt para\n");
		info->parall_force_normal_volt_para[fg_index] = false;
		return -1;
	}

	mca_log_err("%d can not find temp_para\n", fg_index);
	return -1;
}

static int
mca_quick_charge_select_parallel_volt_para(struct mca_quick_charge_info *info)
{
	bool init = info->parall_init_volt_para;
	int flip = mca_quick_get_parallel_volt_para(info, FG_IC_SLAVE, init);
	int base = mca_quick_get_parallel_volt_para(info, FG_IC_MASTER, init);

	if (init && info->proc_data.adp_type == XM_CHARGER_TYPE_PPS) {
		info->parall_init_volt_para = false;
		mca_log_info("PD VERIFY SUCCESS\n");
	}

	return flip | base;
}

static int mca_quick_charge_parallel_judge_temp(struct mca_quick_charge_info *info)
{
	int flip = mca_quick_get_parallel_volt_para(info, FG_IC_SLAVE, true);
	int base = mca_quick_get_parallel_volt_para(info, FG_IC_MASTER, true);

	return flip | base;
}

static int
mca_quick_charger_get_base_limit_cur(struct mca_quick_charge_info *info,
				     int cur_max)
{
	struct mca_quick_charge_process_data *proc_data = &(info->proc_data);
	int cur_stage = proc_data->parall_cur_stage[FG_IC_MASTER];
	int ibat = info->proc_data.parall_ibat[FG_IC_MASTER];
	int vbat = info->proc_data.parall_vbat[FG_IC_MASTER];
	int base_cur_max;
	int final_curr = cur_max;

	if (!proc_data->cur_volt_paraller[FG_IC_MASTER]->volt_para)
		return 0;
	base_cur_max = proc_data->cur_volt_paraller[FG_IC_MASTER]
			       ->volt_para[cur_stage / 2]
			       .current_max;
	if (ibat >= base_cur_max)
		info->runtime.get_base_limit_cur_over_curr_count++;

	if (info->runtime.get_base_limit_cur_over_curr_count >
		    OVER_CURRENT_COUNT &&
	    final_curr) {
		final_curr -= BASE_FCC_MA_HYS;
		info->runtime.get_base_limit_cur_over_curr_count = 0;
		info->runtime.get_base_limit_cur_runSwOcp = true;
	} else if (ibat < base_cur_max - 500 &&
		   info->runtime.get_base_limit_cur_runSwOcp) {
		final_curr = 0;
		info->runtime.get_base_limit_cur_runSwOcp = false;
	}

	mca_log_err(
		"info->runtime.get_base_limit_cur_runSwOcp:%d cur_base_stage:%d base_ibat:%d base_vbat:%d base_cur_max:%d info->runtime.get_base_limit_cur_over_curr_count:%d cur_max:%d final_cur:%d\n",
		info->runtime.get_base_limit_cur_runSwOcp, cur_stage, ibat,
		vbat, base_cur_max,
		info->runtime.get_base_limit_cur_over_curr_count, cur_max,
		final_curr);
	return final_curr;
}

static int mca_quick_charger_set_flip_cur(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &(info->proc_data);
	int cur_stage = proc_data->parall_cur_stage[FG_IC_SLAVE];
	int ibat = info->proc_data.parall_ibat[FG_IC_SLAVE];
	int vbat = info->proc_data.parall_vbat[FG_IC_SLAVE];
	int flip_curr_max = 0, ret;

	if (!proc_data->cur_volt_paraller[FG_IC_SLAVE] ||
	    !proc_data->cur_volt_paraller[FG_IC_SLAVE]->volt_para ||
	    cur_stage < 0 ||
	    cur_stage / 2 >=
		    proc_data->cur_volt_paraller[FG_IC_SLAVE]->volt_para_size)
		return -EINVAL;
	flip_curr_max = proc_data->cur_volt_paraller[FG_IC_SLAVE]
				->volt_para[cur_stage / 2]
				.current_max;
	ret = platform_class_loadsw_set_ibat_limit(LOADSW_ROLE_MASTER,
						   flip_curr_max);
	mca_log_err(
		"flip_curr_max %d, cur_stage %d, ibat_slave %d, vbat_slave %d\n",
		flip_curr_max, cur_stage, ibat, vbat);

	return ret;
}

static int mca_quick_charge_can_tbat_do_charge(
	unsigned int role, struct mca_quick_charge_info *info, bool init)
{
	struct mca_quick_charge_batt_para_info *batt_para =
		&info->batt_para[role];
	struct mca_quick_charge_temp_para *temp_para;
	int temp = 0;
	int ret, i, flag = 0;
	const struct mca_hwid *hwid = mca_get_hwid_info();

	if (init && info->proc_data.adp_type == XM_CHARGER_TYPE_PPS) {
		info->init_volt_para = false;
		mca_log_info("PD VERIFY SUCCESS\n");
	}

	ret = strategy_class_fg_ops_get_temperature(&temp);
	if (ret) {
		mca_log_err("get %d batt temp fail\n", role);
		return ret;
	}
	temp /= 10;
	mca_log_info("temp=%d\n", temp);
	for (i = 0; i < batt_para->temp_para_size; i++) {
		temp_para = &batt_para->temp_info[i].temp_para;
		if (temp >= temp_para->temp_low &&
		    temp < temp_para->temp_high) {
			flag = 1;
			break;
		}
	}

	if (!flag) {
		mca_log_err("%d can not find temp_para\n", role);
		return -1;
	}

	mca_log_info("temp_para_index new %d, old %d\n", i,
		     info->proc_data.temp_para_index[role]);
	if (!temp_para->max_current) {
		mca_log_info("%d temp is out of range\n", temp);
		mca_log_info(
			"max_current is 0, should set fast charge to false\n");
		info->proc_data.ffc_flag = 0;
		ret = strategy_class_fg_set_fastcharge(false);
		if (ret)
			mca_log_err("disable gauge fastcharge failed: %d\n", ret);

		if (init)
			return ret ? ret : -1;

		if (i > info->proc_data.temp_para_index[role])
			info->proc_data.temp_hys_en = MCA_QUICK_TEMP_HYS_HIGH;
		if (i < info->proc_data.temp_para_index[role])
			info->proc_data.temp_hys_en = MCA_QUICK_TEMP_HYS_LOW;

		return ret ? ret : -1;
	}

	if (init) {
		switch (info->proc_data.temp_hys_en) {
		case MCA_QUICK_TEMP_HYS_DIS:
			break;
		case MCA_QUICK_TEMP_HYS_HIGH:
			if (temp > (temp_para->temp_high -
				    temp_para->high_temp_hysteresis)) {
				mca_log_info("hys high not satisfied\n");
				return -1;
			}
			break;
		case MCA_QUICK_TEMP_HYS_LOW:
			if (temp <= (temp_para->temp_low +
				     temp_para->low_temp_hysteresis)) {
				mca_log_info("hys low not satisfied\n");
				return -1;
			}
			break;
		default:
			break;
		}

		info->proc_data.temp_hys_en = MCA_QUICK_TEMP_HYS_DIS;
	} else {
		if (i == info->proc_data.temp_para_index[role] ||
		    info->proc_data.temp_max_cur[role] == 0)
			return 0;

		/* in qc charging, change to high temp need hys */
		if (i > info->proc_data.temp_para_index[role]) {
			if (temp < (temp_para->temp_low +
				    temp_para->low_temp_hysteresis))
				return 0;
		}
	}

	info->proc_data.temp_para_index[role] = i;
	info->proc_data.zone_changed = true;
	info->proc_data.temp_max_cur[role] = temp_para->max_current;
	if ((info->proc_data.adp_type == XM_CHARGER_TYPE_PPS) &&
	    batt_para->temp_info[i].volt_ffc_info.volt_para_size &&
	    !info->force_normal_volt_para) {
		mca_log_info("select ffc volt para\n");
		info->proc_data.ffc_flag = 1;
		info->proc_data.temp_max_fv[role] = temp_para->ffc_max_fv;
		info->proc_data.cur_volt_para[role] =
			&batt_para->temp_info[i].volt_ffc_info;
	} else if (batt_para->temp_info[i].volt_info.volt_para_size) {
		mca_log_info("select normal volt para\n");
		info->proc_data.ffc_flag = 0;
		info->proc_data.temp_max_fv[role] = temp_para->normal_max_fv;
		info->proc_data.cur_volt_para[role] =
			&batt_para->temp_info[i].volt_info;
		info->force_normal_volt_para = false;
	} else {
		mca_log_info("no volt para\n");
		info->proc_data.ffc_flag = 0;
		info->force_normal_volt_para = false;
		return -1;
	}

	if (hwid && ((hwid->product_name &&
		      !strcmp(hwid->product_name, "xuanyuan")) ||
		     hwid->platform_version == 11 ||
		     hwid->country_version == CountryCN)) {
		if (info->support_curr_monitor && info->curr_monitor_time_s &&
		    temp_para->max_current >= MCA_QUICK_CHG_MAX_CURR_MA) {
			info->fastchg_temp_flag = true;
			mca_log_info("enter fast charging temp range\n");
		} else {
			info->fastchg_temp_flag = false;
		}
	} else {
		info->fastchg_temp_flag = false;
	}

	mca_log_info("temp_para_index=%d, max_cur=%d, max_fv = %d\n", i,
		     temp_para->max_current, info->proc_data.temp_max_fv[role]);

	return 0;
}

static int mca_quick_charge_judge_soc(struct mca_quick_charge_info *info)
{
	int system_soc, ret;

	ret = mca_quick_charge_update_system_soc(info);
	if (ret)
		return ret;
	system_soc = info->proc_data.soc;

	if (system_soc <= ALLOW_ENABLE_CP_BATT_SOC_THR) {
		return 0;
	} else {
		return -1;
	}
}

static int mca_quick_charge_judge_temp(struct mca_quick_charge_info *info)
{
	int ret;

	ret = mca_quick_charge_can_tbat_do_charge(FG_IC_MASTER, info, true);
	if (ret)
		return ret;

	return 0;
}

static int mca_quick_charge_judge_vbat(struct mca_quick_charge_info *info)
{
	int vbat, ret;

	ret = strategy_class_fg_ops_get_voltage(&vbat);
	if (ret)
		return ret;

	if (vbat < info->min_vbat || vbat > info->max_vbat) {
		mca_log_info("vbat %d is out of range, try next loop\n", vbat);
		return -1;
	}

	return 0;
}

static int
mca_quick_charge_judge_thermal_vote(struct mca_quick_charge_info *info,
				    bool is_prechk)
{
	int thermal_curr = 0;

	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA)) {
		int ready = 0, vterm = 0;

		if (mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_THERMAL,
				STRATEGY_STATUS_TYPE_ENABLE, &ready) || !ready)
			return -EAGAIN;
		if (mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_JEITA,
				STRATEGY_STATUS_TYPE_JEITA_NORMAL_VTERM, &vterm) || vterm <= 0)
			return -EAGAIN;
	}
	if (info->cp_type <= MCA_BATTERY_TYPE_SINGLE_NUM_MAX)
		thermal_curr =
			info->proc_data.thermal_cur[MCA_QUICK_CHG_CH_SINGLE];

	mca_log_info("thermal_cur: %d %d\n",
		     info->proc_data.thermal_cur[MCA_QUICK_CHG_CH_SINGLE],
		     info->proc_data.thermal_cur[MCA_QUICK_CHG_CH_MULTI]);

	if (thermal_curr < info->cp_switch_pmic_th && thermal_curr > 0) {
		mca_log_info("skip cp for thermal");
		return -1;
	}

	return 0;
}

static int mca_quick_charge_select_cp(struct mca_quick_charge_info *info)
{
	int i;

	if (info->cp_type == MCA_CP_TYPE_SINGLE) {
		info->proc_data.cur_work_cp = MCA_QUICK_CHG_CP_MASTER;
		return 0;
	}

	for (i = 0; i < MCA_QUICK_CHG_CP_DUAL; i++) {
		if (info->proc_data.error_num[i] <
		    MCA_QUICK_CHG_SINGLE_MAX_ERR_COUNT) {
			info->proc_data.cur_work_cp = i;
			return 0;
		}
	}

	return -1;
}

static int mca_quick_charge_tune_vbus(struct mca_quick_charge_info *info,
				      int *data)
{
	int ret = 0;
	int i = 0;
	int stat = 0;
	int vbus = 0;
	int vbus_high = info->proc_data.cur_adp_volt + 200;
	int vbus_low = info->proc_data.cur_adp_volt - 50;
	int vbus_stat = XM_VBUS_TUNE_INIT;

	for (i = 0; i < MCA_QUICK_CHG_TUNE_VBUS_MAX_COUNT; i++) {
		ret = platform_class_cp_get_bus_voltage(
			info->proc_data.cur_work_cp, &vbus);
		if (ret)
			return ret;
		ret = platform_class_cp_get_errorhl_stat(
			info->proc_data.cur_work_cp, &stat);
		if (ret)
			return ret;
		mca_log_info("open path tune vbus: %d, pmid_errorhl_stat: %d\n",
			     vbus, stat);

		if (vbus >= vbus_low && vbus <= vbus_high) {
			mca_log_info("tune vbus OK: %d\n", vbus);
			vbus_stat = XM_VBUS_TUNE_OK;
			break;
		} else if (vbus < vbus_low) {
			if (info->proc_data.adp_type ==
			    XM_CHARGER_TYPE_HVDCP3_B)
				info->proc_data.cur_adp_volt += QC3_STEP_SIZE;
			else
				info->proc_data.cur_adp_volt +=
					MCA_QUICK_CHG_DEFAULT_VSTEP * 2;
			vbus_stat = XM_VBUS_TUNE_READY_UP;
		} else {
			if (info->proc_data.adp_type ==
			    XM_CHARGER_TYPE_HVDCP3_B)
				info->proc_data.cur_adp_volt -= QC3_STEP_SIZE;
			else
				info->proc_data.cur_adp_volt -=
					MCA_QUICK_CHG_DEFAULT_VSTEP * 2;

			vbus_stat = XM_VBUS_TUNE_READY_DOWN;
		}

		ret = mca_quick_charge_req_adp_volt_and_cur(info);
		if (ret)
			return ret;
		if (mca_quick_charge_msleep(MCA_QUICK_CHG_TUNE_VBUS_INTERVAL,
					    info))
			return -1;
	}

	if (vbus_stat != XM_VBUS_TUNE_OK)
		vbus_stat = XM_VBUS_TUNE_FAIL;
	*data = vbus_stat;

	mca_log_info("tune vbus end vbus_stat: %d\n", vbus_stat);
	return ret;
}

static int mca_quick_charge_open_path(struct mca_quick_charge_info *info)
{
	int ret, role = info->proc_data.cur_work_cp;
	int vbat, ibus, vbus, vbus_stat;
	s64 request;
	bool enabled;

	if (role != MCA_QUICK_CHG_CP_MASTER && role != MCA_QUICK_CHG_CP_SLAVE)
		return -EINVAL;
	ret = platform_class_cp_enable_adc(role, true);
	if (ret)
		return ret;
	for (int i = CP_ROLE_MASTER; i <= CP_ROLE_SLAVE; i++) {
		if (i == CP_ROLE_SLAVE && info->cp_type != MCA_CP_TYPE_PARALLEL)
			continue;
		ret = platform_class_cp_set_mode(i,
						 info->proc_data.cur_cp_mode);
		if (ret)
			return ret;
	}
	ret = platform_class_cp_get_battery_voltage(role, &vbat);
	if (ret)
		return ret;
	request =
		(s64)vbat * info->proc_data.ratio + info->proc_data.delta_volt;
	if (vbat <= 0 || info->proc_data.ratio <= 0 || request <= 0 ||
	    request > INT_MAX)
		return -ERANGE;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		return ret;
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", true, 0);
	if (ret)
		return ret;
	info->proc_data.cur_adp_volt = request;
	info->proc_data.cur_adp_cur = MCA_QUICK_CHG_OPEN_PATH_CURR;
	ret = mca_quick_charge_req_adp_volt_and_cur(info);
	if (ret)
		return ret;
	ret = mca_quick_charge_msleep(MCA_QUICK_CHG_TUNE_VBUS_INTERVAL, info);
	if (ret)
		return ret;
	ret = mca_quick_charge_tune_vbus(info, &vbus_stat);
	if (ret)
		return ret;
	if (vbus_stat != XM_VBUS_TUNE_OK)
		return -ETIMEDOUT;
	for (int i = 0; i < MCA_QUICK_CHG_OPEN_PATH_COUNT; i++) {
		if (mca_quick_charge_blocked(info))
			return -ECANCELED;
		ret = platform_class_cp_set_charging_enable(role, true);
		if (ret)
			return ret;
		ret = mca_quick_charge_msleep(300, info);
		if (ret)
			return ret;
		ret = platform_class_cp_get_charging_enabled(role, &enabled);
		if (ret)
			return ret;
		ret = platform_class_cp_get_bus_current(role, &ibus);
		if (ret)
			return ret;
		ret = platform_class_cp_get_battery_voltage(role, &vbat);
		if (ret)
			return ret;
		ret = platform_class_cp_get_bus_voltage(role, &vbus);
		if (ret)
			return ret;
		if (vbat <= 0 || vbus <= 0 || ibus < 0)
			return -ERANGE;
		if (enabled && ibus > info->proc_data.open_path) {
			if (info->fastchg_temp_flag)
				info->time_start = ktime_get_boottime_seconds();
			return 0;
		}
		request = (s64)vbat * info->proc_data.ratio +
			  info->proc_data.delta_volt;
		request = max(request, (s64)info->proc_data.cur_adp_volt) +
			  MCA_QUICK_CHG_DEFAULT_VSTEP * 2;
		if (request > info->proc_data.max_adp_volt || request > INT_MAX)
			return -ERANGE;
		info->proc_data.cur_adp_volt = request;
		ret = mca_quick_charge_req_adp_volt_and_cur(info);
		if (ret)
			return ret;
		ret = mca_quick_charge_msleep(MCA_QUICK_CHG_OPEN_PATH_INTERVAL,
					      info);
		if (ret)
			return ret;
	}
	info->proc_data.error_num[role]++;
	return -ETIMEDOUT;
}

static int mca_get_qc_vbus_tune_status(struct mca_quick_charge_info *info,
				       enum VBUS_TUNE_STAT *stat)
{
	int ret = 0;
	int vbus_cp_mv = 0;
	int cp_vbus_hl = 0;

	*stat = XM_VBUS_TUNE_INIT;
	ret = platform_class_cp_get_bus_voltage(CP_ROLE_MASTER, &vbus_cp_mv);
	if (ret)
		return ret;

	if (vbus_cp_mv ==
		    info->runtime.get_qc_vbus_tune_status_vbus_cp_mv_before &&
	    info->runtime.get_qc_vbus_tune_status_vbus_counts++ < 5) {
		*stat = XM_VBUS_TUNE_WAIT;
		return ret;
	}

	info->runtime.get_qc_vbus_tune_status_vbus_cp_mv_before = vbus_cp_mv;
	info->runtime.get_qc_vbus_tune_status_vbus_counts = 0;

	if (vbus_cp_mv < BUS_VOLTAGE_MIN) {
		*stat = XM_VBUS_TUNE_VBUS_LOW;
		return ret;
	}

	ret = platform_class_cp_get_errorhl_stat(CP_ROLE_MASTER, &cp_vbus_hl);
	if (ret)
		return ret;
	if (cp_vbus_hl == CP_PMID_ERROR_OK &&
	    abs(vbus_cp_mv - info->proc_data.cur_adp_volt) <=
		    MCA_QUICK_CHG_TUNE_VBUS_WINDOW_MV) {
		*stat = XM_VBUS_TUNE_OK;
		return ret;
	} else if (cp_vbus_hl == CP_PMID_ERROR_LOW ||
		   info->proc_data.cur_adp_volt - vbus_cp_mv >=
			   MCA_QUICK_CHG_TUNE_VBUS_WINDOW_MV) {
		*stat = XM_VBUS_TUNE_READY_UP;
		info->tune_vbus_retry++;
	} else if (cp_vbus_hl == CP_PMID_ERROR_HIGH ||
		   vbus_cp_mv - info->proc_data.cur_adp_volt >=
			   MCA_QUICK_CHG_TUNE_VBUS_WINDOW_MV) {
		*stat = XM_VBUS_TUNE_READY_DOWN;
		info->tune_vbus_retry++;
	}

	if (info->tune_vbus_retry >= MCA_QC_QUICK_CHG_OPEN_PATH_COUNT) {
		info->tune_vbus_retry = 0;
		*stat = XM_VBUS_TUNE_FAIL;
		mca_log_err("XM_VBUS_TUNE_FAIL Reset QC 5V\n");
		ret = protocol_class_qc_set_volt_cmd(TYPEC_PORT_0,
						     QC2_FORCE_5V);
		return ret;
	}

	return ret;
}

static int mca_qc_retry_to_enable_cp(struct mca_quick_charge_info *info)
{
	int i = 0;
	int ret;

	if (mca_quick_charge_blocked(info))
		return -ECANCELED;
	ret = platform_class_cp_set_charging_enable(CP_ROLE_MASTER, true);
	if (ret)
		return ret;
	ret = mca_quick_charge_msleep(200, info);
	if (ret)
		return ret;

	ret = mca_qc_quick_charge_update_ibus(info);
	if (ret)
		return ret;
	while (i++ < 5 && info->proc_data.ibus < CP_ENABLE_IBUS_UCP_RISING_MA) {
		if (info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3_B)
			info->proc_data.cur_adp_volt +=
				MCA_QUICK_CHG_QC3B_DEFAULT_VSTEP;
		else
			info->proc_data.cur_adp_volt +=
				MCA_QUICK_CHG_DEFAULT_VSTEP;
		ret = mca_quick_charge_req_adp_volt_and_cur(info);
		if (ret)
			return ret;
		ret = mca_quick_charge_msleep(100, info);
		if (ret)
			return ret;
		ret = mca_qc_quick_charge_update_ibus(info);
		if (ret)
			return ret;
	}
	return info->proc_data.ibus < CP_ENABLE_IBUS_UCP_RISING_MA ?
		       -ETIMEDOUT :
		       0;
}

#define QC_VBUS_TUNE_MS 3000
static int mca_qc_quick_charge_open_path(struct mca_quick_charge_info *info)
{
	int ret, i;
	int vbat = 0;
	s64 request;
	bool chg_enable = false;
	enum VBUS_TUNE_STAT status;

	ret = platform_class_cp_enable_adc(CP_ROLE_MASTER, true);
	if (ret)
		return ret;
	ret = platform_class_cp_set_mode(CP_ROLE_MASTER, CP_MODE_FORWARD_2_1);

	if (ret) {
		mca_log_err("set cp_mode or adc failed\n");
		return ret;
	}

	ret = platform_class_cp_get_battery_voltage(CP_ROLE_MASTER, &vbat);
	if (ret) {
		mca_log_err("open path get vbat fail\n");
		return ret;
	}

	request = (s64)vbat * 2 + info->proc_data.delta_volt;
	if (vbat <= 0 || request <= 0 || request > INT_MAX)
		return -ERANGE;
	info->proc_data.cur_adp_volt = request;
	info->proc_data.cur_adp_cur = MCA_QUICK_CHG_OPEN_PATH_CURR;

	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		return ret;
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", true, 0);
	if (ret)
		return ret;
	mca_log_info("set adp volt %d cur %d\n", info->proc_data.cur_adp_volt,
		     info->proc_data.cur_adp_cur);
	ret = mca_quick_charge_req_adp_volt_and_cur(info);
	if (ret)
		return ret;

	ret = mca_quick_charge_msleep(QC_VBUS_TUNE_MS, info);
	if (ret)
		return ret;

	for (i = 0; i < MCA_QC_QUICK_CHG_OPEN_PATH_COUNT; i++) {
		ret = mca_get_qc_vbus_tune_status(info, &status);
		if (ret)
			return ret;
		mca_log_info("qc vbus tune status[%d]: %d\n", i, status);

		switch (status) {
		case XM_VBUS_TUNE_INIT:
		case XM_VBUS_TUNE_WAIT:
			break;
		case XM_VBUS_TUNE_VBUS_LOW:
		case XM_VBUS_TUNE_FAIL:
			ret = -1;
			break;
		case XM_VBUS_TUNE_READY_UP:
			if (info->proc_data.adp_type ==
			    XM_CHARGER_TYPE_HVDCP3_B)
				info->proc_data.cur_adp_volt +=
					MCA_QUICK_CHG_QC3B_DEFAULT_VSTEP;
			else
				info->proc_data.cur_adp_volt +=
					MCA_QUICK_CHG_DEFAULT_VSTEP;
			ret = mca_quick_charge_req_adp_volt_and_cur(info);
			break;
		case XM_VBUS_TUNE_READY_DOWN:
			if (info->proc_data.adp_type ==
			    XM_CHARGER_TYPE_HVDCP3_B)
				info->proc_data.cur_adp_volt -=
					MCA_QUICK_CHG_QC3B_DEFAULT_VSTEP;
			else
				info->proc_data.cur_adp_volt -=
					MCA_QUICK_CHG_DEFAULT_VSTEP;
			ret = mca_quick_charge_req_adp_volt_and_cur(info);
			break;
		case XM_VBUS_TUNE_OK:
			if (mca_quick_charge_blocked(info))
				return -ECANCELED;
			ret = platform_class_cp_set_charging_enable(
				CP_ROLE_MASTER, true);
			if (ret) {
				mca_log_err(
					"open path enable cp charging fail\n");
				return ret;
			}
			break;
		default:
			break;
		}

		if (status == XM_VBUS_TUNE_OK || ret)
			break;

		ret = mca_quick_charge_msleep(100, info);
		if (ret)
			return ret;
	}

	if (ret)
		return ret;
	if (status != XM_VBUS_TUNE_OK)
		return -ETIMEDOUT;
	if (status == XM_VBUS_TUNE_OK) {
		ret = mca_quick_charge_msleep(300, info);
		if (ret)
			return ret;
		ret = platform_class_cp_get_charging_enabled(CP_ROLE_MASTER,
							     &chg_enable);
		if (ret)
			return ret;
		ret = mca_qc_quick_charge_update_ibus(info);
		if (ret)
			return ret;
		if (!chg_enable ||
		    info->proc_data.ibus < CP_ENABLE_IBUS_UCP_RISING_MA) {
			mca_log_err(
				"open path enable cp charging failed, retry\n");
			info->master_cp_enable_count++;
			ret = mca_qc_retry_to_enable_cp(info);
			if (!ret) {
				ret = platform_class_cp_get_charging_enabled(
					CP_ROLE_MASTER, &chg_enable);
				if (ret)
					return ret;
				if (chg_enable) {
					info->master_cp_enable_count = 0;
					mca_log_info(
						"retry enable cp charging success\n");
					return 0;
				}

				if (info->master_cp_enable_count >= 5)
					info->master_cp_enable_count = 0;
				mca_charge_mievent_report(
					CHARGE_DFX_CP_OPEN_FAILED,
					&info->proc_data.cur_work_cp, 1);
				return -EIO;
			} else {
				return ret;
			}
		} else {
			mca_log_info("open path enable cp charging success\n");
		}
	}

	return ret;
}

static int
mca_quick_charge_jump_stage(int stage,
			    struct mca_quick_charge_volt_para_info *volt_info)
{
	int last;
	if (!volt_info || !volt_info->volt_para ||
	    volt_info->volt_para_size <= 0 ||
	    volt_info->volt_para_size > INT_MAX / 2 || stage < 0)
		return -EINVAL;
	last = volt_info->volt_para_size * 2 - 1;
	stage = min(stage, last);
	while (volt_info->stage_para && stage < last &&
	       volt_info->stage_para[stage])
		stage++;
	return stage;
}

static int mca_quick_charge_select_stage(struct mca_quick_charge_info *info)
{
	int i = 0, ret;
	int j, k;
	int stage = 0;
	struct mca_quick_charge_volt_para *volt_para;
	int ffc_flag;
	int cc_max_volatge;
	int cv_min_current;
	ktime_t time_now;
	bool cp_enabled = false;
	struct mca_quick_charge_batt_para_info *base_flip_para;

	ret = mca_quick_charge_update_vbat(info);
	if (ret)
		return ret;
	ret = mca_quick_charge_update_ibat(info);
	if (ret)
		return ret;
	if (info->proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGING) {
		ret = info->is_platform_qc ?
			      mca_qc_quick_charge_update_ibus(info) :
			      mca_quick_charge_update_ibus(info);
		if (ret)
			return ret;
	}
	if (!info->proc_data.cur_volt_para[FG_IC_MASTER])
		return -EINVAL;

	while ((i < FG_IC_MAX) && info->proc_data.cur_volt_para[i]) {
		if (!info->proc_data.cur_volt_para[i]->volt_para ||
		    info->proc_data.cur_volt_para[i]->volt_para_size <= 0)
			return -EINVAL;
		volt_para = info->proc_data.cur_volt_para[i]->volt_para;
		for (j = info->proc_data.cur_volt_para[i]->volt_para_size - 1;
		     j >= 0; --j) {
			/*solve decrease fv logic for */
			if (j ==
			    info->proc_data.cur_volt_para[i]->volt_para_size -
				    1) {
				cc_max_volatge =
					volt_para[j].voltage -
					READ_ONCE(info->smartchg_data.delta_fv);
				cv_min_current = volt_para[j].current_min;
			} else {
				cc_max_volatge = volt_para[j].voltage;
				cv_min_current = volt_para[j].current_min;
			}

			if (info->proc_data.vbat[i] >= cc_max_volatge &&
			    info->proc_data.ibat[i] <= cv_min_current) {
				stage = 2 * j + 2;
				break;
			} else if (info->proc_data.vbat[i] >= cc_max_volatge) {
				stage = 2 * j + 1;
				break;
			}
			mca_log_info(
				"cc_max_volatge %d cv_min_current %d stage %d",
				cc_max_volatge, cv_min_current, stage);
		}
		if (j < 0)
			stage = 0;

		time_now = ktime_get_boottime_seconds();
		ret = platform_class_cp_get_charging_enabled(CP_ROLE_MASTER,
							     &cp_enabled);
		if (ret)
			return ret;
		if (info->fastchg_temp_flag &&
		    info->proc_data.cur_stage[i] <= 1 && cp_enabled &&
		    info->proc_data.ffc_flag) {
			if (time_now - info->time_start >=
			    info->curr_monitor_time_s) {
				stage = 2;
				mca_log_info(
					"max current duration too long, switch next stage\n");
			}
		}
		mca_log_info(
			"fastchg_temp_flag %d, stage %d, cp_en %d, time_now %lld, time_start %lld, time_diff %lld\n",
			info->fastchg_temp_flag, stage, cp_enabled, time_now,
			info->time_start, time_now - info->time_start);

		stage = mca_quick_charge_jump_stage(
			stage, info->proc_data.cur_volt_para[i]);
		if (stage < 0)
			return stage;
		ffc_flag = strategy_class_fg_get_fastcharge();
		if (ffc_flag < 0)
			return ffc_flag;
		if (stage > info->proc_data.cur_stage[i] ||
		    (ffc_flag != info->proc_data.ffc_flag) ||
		    info->proc_data.zone_changed) {
			info->proc_data.cur_stage[i] = stage;
			info->proc_data.zone_changed = false;
		}
		if (info->proc_data.cur_stage[i] < 0 ||
		    info->proc_data.cur_stage[i] / 2 >=
			    info->proc_data.cur_volt_para[i]->volt_para_size)
			return -EINVAL;
		i++;
	};
	if (info->support_base_flip) {
		mca_log_info("get base and flip stage for ocp");
		for (j = 0; j < FG_SITE_MAX; j++) {
			base_flip_para = &info->base_flip_para[j];
			if (!info->proc_data.cur_volt_paraller[j] ||
			    !info->proc_data.cur_volt_paraller[j]->volt_para ||
			    info->proc_data.cur_volt_paraller[j]
					    ->volt_para_size <= 0)
				return -EINVAL;
			volt_para =
				info->proc_data.cur_volt_paraller[j]->volt_para;
			for (k = info->proc_data.cur_volt_paraller[j]
					 ->volt_para_size -
				 1;
			     k >= 0; --k) {
				/*solve decrease fv logic for */
				if (k == info->proc_data.cur_volt_paraller[j]
							 ->volt_para_size -
						 1) {
					cc_max_volatge =
						volt_para[k].voltage -
						READ_ONCE(info->smartchg_data
								  .delta_fv);
					cv_min_current =
						volt_para[k].current_min;
				} else {
					cc_max_volatge = volt_para[k].voltage;
					cv_min_current =
						volt_para[k].current_min;
				}

				if (info->proc_data.parall_vbat[j] >=
					    cc_max_volatge &&
				    info->proc_data.parall_ibat[j] <=
					    cv_min_current) {
					stage = 2 * k + 2;
					break;
				} else if (info->proc_data.parall_vbat[j] >=
					   cc_max_volatge) {
					stage = 2 * k + 1;
					break;
				}
				mca_log_info(
					"cc_max_volatge %d cv_min_current %d stage %d",
					cc_max_volatge, cv_min_current, stage);
			}
			if (k < 0)
				stage = 0;
			stage = mca_quick_charge_jump_stage(
				stage, info->proc_data.cur_volt_paraller[j]);
			if (stage < 0)
				return stage;
			ffc_flag = strategy_class_fg_get_fastcharge();
			if (ffc_flag < 0)
				return ffc_flag;
			if (stage > info->proc_data.parall_cur_stage[j] ||
			    (ffc_flag != info->proc_data.ffc_flag) ||
			    info->proc_data.parall_zone_changed[j]) {
				info->proc_data.parall_cur_stage[j] = stage;
				info->proc_data.parall_zone_changed[j] = 0;
			}
			mca_log_info("parall_cur_stage[%d] %d", j,
				     info->proc_data.parall_cur_stage[j]);
		}
	}
	return 0;
}

static int mca_quick_charge_open_selected(struct mca_quick_charge_info *info)
{
	int ret, rc;

	if (mca_quick_charge_blocked(info))
		return -ECANCELED;

	if (info->vfc_para.support_cp_vfc) {
		ret = platform_class_cp_set_fsw(CP_ROLE_MASTER,
						MCA_QUICK_CHG_CP_DEFAULT_FSW);
		if (ret)
			return ret;
		if (info->cp_type == MCA_CP_TYPE_PARALLEL) {
			ret = platform_class_cp_set_fsw(
				CP_ROLE_SLAVE, MCA_QUICK_CHG_CP_DEFAULT_FSW);
			if (ret)
				return ret;
		}
	}
	if (mca_quick_charge_blocked(info))
		return -ECANCELED;
	info->pd_switch_to_pmic = false;
	ret = mca_quick_charge_busucp(info, false);
	if (!ret)
		ret = info->is_platform_qc ?
			      mca_qc_quick_charge_open_path(info) :
			      mca_quick_charge_open_path(info);
	/* Restore protection even when preparation/opening failed. */
	rc = mca_quick_charge_busucp(info, true);
	return ret ? ret : rc;
}

static void mca_quick_charge_start_charging(struct mca_quick_charge_info *info)
{
	int ret;

	ret = mca_quick_charge_judge_soc(info);
	if (ret) {
		mca_log_info("soc too high\n");
		return;
	}

	ret = mca_quick_charge_judge_vbat(info);
	if (ret) {
		mca_log_info("vbatt range invalid\n");
		return;
	}

	ret = mca_quick_charge_judge_temp(info);
	if (ret) {
		mca_log_info("temp range invalid\n");
		return;
	}

	ret = mca_quick_charge_select_stage(info);
	if (ret)
		return;

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_PPS &&
	    info->proc_data.max_power >= 65 &&
	    !(info->cur_support_mode & ~info->proc_data.adp_mode))
		mca_cp_check_initial_mode(info);
	ret = mca_quick_charge_judge_thermal_vote(info, true);
	if (ret) {
		mca_log_info("thermal fcc too low\n");
		return;
	}

	ret = mca_quick_charge_select_cp(info);
	if (ret) {
		mca_log_err("select cp mode fail\n");
		return;
	}

	ret = mca_quick_charge_open_selected(info);
err_stop:
	if (ret) {
		info->proc_data.total_err++;
		mca_quick_charge_stop_charging(info);
		mca_log_err("start charging failed: %d\n", ret);
		return;
	}
	info->pd_switch_to_pmic = false;
	info->proc_data.charge_flag = MCA_QUICK_CHG_STS_CHARGING;
	info->boost_done = false;
	ret = strategy_class_fg_set_fastcharge(info->proc_data.ffc_flag);
	if (ret)
		goto err_stop;

	schedule_delayed_work(&info->monitor_work, 0);
	if (info->vfc_para.support_cp_vfc)
		schedule_delayed_work(
			&info->vfc_work,
			msecs_to_jiffies(MCA_QUICK_CHG_VFC_INTERVAL));
	return;
}

static int mca_quick_charge_check_chg_done(struct mca_quick_charge_info *info)
{
	int ret;
	if (info->proc_data.charge_flag != MCA_QUICK_CHG_STS_CHARGE_DONE)
		return false;

	if (info->hardware_cv)
		return false;

	ret = mca_quick_charge_update_vbat(info);
	if (ret)
		return ret;

	if (info->batt_type <= MCA_BATTERY_TYPE_SINGLE_NUM_MAX)
		return (info->proc_data.vbat[FG_IC_MASTER] >=
			info->recharge_vbat);

	return ((info->proc_data.parall_vbat[FG_IC_MASTER] >= info->recharge_vbat) ||
		(info->proc_data.parall_vbat[FG_IC_SLAVE] >= info->recharge_vbat));
}

static void
mca_quick_charge_pre_charge_check(struct mca_quick_charge_info *info)
{
	int ret, online, auth, missing;
	unsigned int adp_type;
	bool cp_present = false;

	if (info->stop_pending) {
		ret = mca_quick_charge_stop_charging(info);
		if (ret)
			return;
	}

	if (info->proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGING)
		return;

	// quick charge driver is slow to load on power up, may miss the first charger plug-in event
	if (!info->online) {
		ret = mca_strategy_func_get_status(
			STRATEGY_FUNC_TYPE_BUCK_CHARGE,
			STRATEGY_STATUS_TYPE_ONLINE, &online);
		if (ret)
			return;
		info->online = !!online;
		mca_log_err("check charger online: %d\n", info->online);
		if (!info->online)
			return;
	}

	/* if fg i2c error, don't do pre charge check */
	if (strategy_class_fg_is_chip_ok() <= 0) {
		mca_log_info("fg i2c error, exit pre charge check\n");
		return;
	}

	ret = platform_class_cp_get_present(CP_ROLE_MASTER, &cp_present);
	if (ret)
		return;
	if (!cp_present) {
		mca_log_info("cp not present, exit pre charge check\n");
		return;
	}

	/* if battery soc is high, do not do pre charge check */
	ret = mca_quick_charge_judge_soc(info);
	if (ret)
		return;

	if (info->proc_data.total_err > MCA_QUICK_CHG_MAX_ERR_COUNT) {
		info->proc_data.charge_flag = MCA_QUICK_CHG_STS_CHARGE_FAILED;
		return;
	}
	ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_FG,
					   STRATEGY_STATUS_TYPE_FG_BATT_MATCH,
					   &auth);
	if (ret)
		return;
	ret = mca_strategy_func_get_status(
		STRATEGY_FUNC_TYPE_BMD, STRATEGY_STATUS_TYPE_BMD_BATT_MISSING,
		&missing);
	if (ret)
		return;
	info->batt_auth = auth;
	info->batt_missing = missing;

	if (READ_ONCE(info->force_stop) || !info->cur_support_mode ||
	    !READ_ONCE(info->sysfs_data.chg_enable) ||
	    info->taper_done_no_retry || !info->batt_auth || info->batt_missing)
		return;

	ret = mca_quick_charge_check_chg_done(info);
	if (ret) {
		mca_log_info("chg done, check next loop\n");
		return;
	}

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_UNKNOW) {
		ret = protocol_class_get_adapter_type(ADAPTER_PROTOCOL_PD,
						      &adp_type);
		if (ret)
			return;
		info->proc_data.adp_type = adp_type;
		mca_log_info("Update adp_type: %d\n", info->proc_data.adp_type);

		if (info->proc_data.adp_type == XM_CHARGER_TYPE_PPS) {
			info->init_volt_para = true;
			info->parall_init_volt_para = true;
		}
		if (info->proc_data.adp_type == XM_CHARGER_TYPE_PPS ||
		    info->proc_data.adp_type == XM_CHARGER_TYPE_PD_VERIFY)
			info->proc_data.cur_protocol = ADAPTER_PROTOCOL_PPS;
	}

	switch (info->proc_data.adp_type) {
	case XM_CHARGER_TYPE_PPS:
	case XM_CHARGER_TYPE_PD_VERIFY:
		ret = mca_quick_charge_adjust_adapter_mode(info);
		if (ret) {
			info->proc_data.total_err++;
			mca_log_err("get adapt mode fail,err=%d\n",
				    info->proc_data.total_err);
			return;
		}
		ret = mca_quick_charge_select_cur_work_mode(info);
		if (ret) {
			mca_log_err(
				"cannot find matched cap for supported work mode!\n");
			return;
		}
		break;
	case XM_CHARGER_TYPE_HVDCP3_B:
	case XM_CHARGER_TYPE_HVDCP3P5:
		info->proc_data.work_mode = MCA_QUICK_CHG_MODE_DIV_2;
		info->proc_data.min_adp_volt = MCA_QUICK_CHG_ADP_DEFAULT_VOLT;
		info->proc_data.max_adp_volt = MCA_QUICK_CHG_ADP_QC_MAX_VOLT;
		info->proc_data.max_adp_curr = MCA_QUICK_CHG_ADP_QC_MAX_CURR;
		break;
	default:
		return;
	}

	mca_quick_charge_update_work_mode_para(info);
	mca_quick_charge_start_charging(info);
}

static int mca_quick_charge_select_volt_para(struct mca_quick_charge_info *info)
{
	int ret;

	ret = mca_quick_charge_can_tbat_do_charge(FG_IC_MASTER, info,
						  info->init_volt_para);
	if (ret)
		return ret;

	if (info->support_base_flip) {
		ret = mca_quick_charge_select_parallel_volt_para(info);
		if (ret) {
			mca_log_err("get_parallel_volt_para fail\n");
			return ret;
		}
	}

	return 0;
}

#ifdef CONFIG_TARGET_PRODUCT_NEZHA
/* The two P1 tables are ordered by priority, not by loop direction. */
static int nezha_get_vstep(struct mca_quick_charge_info *info,
			   s64 gap, int target_mv)
{
	const struct nezha_vstep_profile *p = &info->steps;
	const struct mca_quick_charge_volt_para_info *curve =
		info->proc_data.cur_volt_para[FG_IC_MASTER];
	int stage = info->proc_data.cur_stage[FG_IC_MASTER];
	int vbat = info->proc_data.vbat[FG_IC_MASTER];
	int ratio = info->proc_data.ratio;
	int cycles = -1, i;
	s64 fv;

	/* Decrease rows only compare ratio and absolute current error. */
	if (gap <= 0) {
		for (i = 0; i < p->down_count; i++) {
			const struct nezha_vstep_row *row = &p->down[i];

			if (row->ratio == ratio && gap <= -(s64)row->current_gap)
				return MCA_QUICK_CHG_DEFAULT_VSTEP * row->multiplier;
		}
		return MCA_QUICK_CHG_DEFAULT_VSTEP;
	}

	if (!curve || !curve->volt_para || curve->volt_para_size <= 0 ||
	    stage < 0 || stage >= 2LL * curve->volt_para_size - 1 ||
	    vbat <= 0 || target_mv <= 0 ||
	    strategy_class_fg_ops_get_cyclecount(&cycles) ||
	    cycles < 0 || cycles >= 800)
		return MCA_QUICK_CHG_DEFAULT_VSTEP;

	/*
	 * Reconstruct the reference FV for the 100 mV guard only. Never
	 * change the live charging target or the smart charging vote.
	 */
	fv = curve->volt_para[curve->volt_para_size - 1].voltage;
	if (cycles >= p->drop_cycle)
		fv += p->drop_mv;
	if (vbat >= fv - 100)
		return MCA_QUICK_CHG_DEFAULT_VSTEP;

	for (i = 0; i < p->up_count; i++) {
		const struct nezha_vstep_row *row = &p->up[i];
		int mult;

		if (ratio != row->ratio || cycles > row->cycles ||
		    gap < row->current_gap ||
		    (s64)target_mv - vbat < row->voltage_gap)
			continue;
		/* Intermediate CV stages halve the multiplier before scaling. */
		mult = row->multiplier >> (stage & 1);
		return MCA_QUICK_CHG_DEFAULT_VSTEP * max(mult, 1);
	}
	return MCA_QUICK_CHG_DEFAULT_VSTEP;
}
#endif

#define QUICK_CHARGE_TERMATIN_TIMEOUT 5
#define QUICK_CHARGE_VTERM_HYS 3
static int
mca_quick_charge_check_charge_done(struct mca_quick_charge_info *info)
{
	int last_volt_stage;
	int vbat_th, vterm, iterm, ratio;
	int first_term = 0, ret;

	if (info->hardware_cv)
		return 0;

	last_volt_stage =
		info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para_size - 1;
	vbat_th = info->proc_data.cur_volt_para[FG_IC_MASTER]
			  ->volt_para[last_volt_stage]
			  .voltage;
	vterm = vbat_th - READ_ONCE(info->smartchg_data.delta_fv) -
		info->fv_hys_delta_mv;
	iterm = info->proc_data.cur_volt_para[FG_IC_MASTER]
			->volt_para[last_volt_stage]
			.current_min;
	ratio = info->curr_terminate_ratio;
	if (iterm > 3000)
		ratio -= 10;

	/* A single gauge has no separately terminated parallel pack. */
	if (info->batt_type != MCA_BATTERY_TYPE_SINGLE &&
	    info->batt_type != MCA_BATTERY_TYPE_SINGLE_SERIES) {
		ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_FG,
						   STRATEGY_STATUS_TYPE_FG_FIRST_TERM,
						   &first_term);
		if (ret)
			return ret;
	}

	/* ibat is positive into the pack. Discharge cannot qualify as taper. */
	if (info->proc_data.ibat[FG_IC_MASTER] < 0) {
		info->runtime.check_charge_done_count = 0;
		return 0;
	}

	/* judge chg termination by vbat */
	if (info->proc_data.vbat[FG_IC_MASTER] >= vterm &&
	    info->proc_data.ibat[FG_IC_MASTER] <= (iterm * ratio) / 100) {
		info->runtime.check_charge_done_count++;
	} else if (!first_term || iterm < info->proc_data.ibat[FG_IC_MASTER]) {
		info->runtime.check_charge_done_count = 0;
	} else {
		info->runtime.check_charge_done_count += 2;
		mca_log_err("triggle ibat < iterm after force_full\n");
	}

	mca_log_info("termination iterm: %d, vterm: %d\n", iterm, vterm);

	if (info->runtime.check_charge_done_count >
	    QUICK_CHARGE_TERMATIN_TIMEOUT) {
		if (info->proc_data.ffc_flag) {
			ret = strategy_class_fg_ops_set_charging_done(true);
			if (ret)
				return ret;
		}
		info->proc_data.charge_flag = MCA_QUICK_CHG_STS_CHARGE_DONE;

		mca_log_err("quick charge done exit");
		info->runtime.check_charge_done_count = 0;
	}
	return 0;
}

static int mca_quick_charge_get_vstep(s64 cur_cap,
				      struct mca_quick_charge_info *info,
				      int target_mv)
{
	int i;
	int vstep = 0;
	bool decrease = false;

#ifdef CONFIG_TARGET_PRODUCT_NEZHA
	if (info->steps.up_count)
		return nezha_get_vstep(info, cur_cap, target_mv);
#endif
	if (cur_cap <= 0) {
		cur_cap = -cur_cap;
		decrease = true;
	}

	/* cv can not add step */
	if (info->proc_data.cur_stage[0] % 2 && !decrease)
		return MCA_QUICK_CHG_DEFAULT_VSTEP;

	for (i = 0; i < VSTEP_PARA_MAX_GROUP; i++) {
		if (!info->vstep_para[i].volt_ratio)
			break;

		if (info->vstep_para[i].volt_ratio != info->proc_data.ratio)
			continue;

		if (info->vstep_para[i].cur_gap <= cur_cap) {
			vstep = MCA_QUICK_CHG_DEFAULT_VSTEP *
				info->vstep_para[i].vstep_ratio;
			break;
		}
	}

	if (!vstep)
		vstep = MCA_QUICK_CHG_DEFAULT_VSTEP;

	return vstep;
}

#define OVER_VOLATGE_COUNT 3
#define DEC_FCC_MA_HYS 1000
#define MIN_FLOAT_VOLATGE 4400
static int mca_quick_charger_get_secure_cur(struct mca_quick_charge_info *info)
{
	int vbat = info->proc_data.vbat[FG_IC_MASTER];
	int ibatt = info->proc_data.ibat[FG_IC_MASTER];
	int volt_para_size =
		info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para_size;
	int vbat_th = info->proc_data.temp_max_fv[FG_IC_MASTER];
	int ibatt_min = info->proc_data.cur_volt_para[FG_IC_MASTER]
				->volt_para[volt_para_size - 1]
				.current_min;
	int delta_fv = READ_ONCE(info->smartchg_data.delta_fv);
	int secure_cur = 0;

	info->proc_data.secure_info.max_vbatt =
		(vbat_th - delta_fv) > MIN_FLOAT_VOLATGE ?
			(vbat_th - delta_fv) :
			vbat_th;

	if (vbat >= info->proc_data.secure_info.max_vbatt)
		info->runtime.get_secure_cur_over_volt_count++;
	else
		info->runtime.get_secure_cur_over_volt_count = 0;

	if (info->runtime.get_secure_cur_over_volt_count > OVER_VOLATGE_COUNT &&
	    !info->check_vbat_ov) {
		if (!info->proc_data.secure_info.secure_cur)
			info->proc_data.secure_info.secure_cur = ibatt;
		info->proc_data.secure_info.secure_cur -= DEC_FCC_MA_HYS;
		info->proc_data.secure_info.secure_cur =
			max(info->proc_data.secure_info.secure_cur, ibatt_min);
		info->runtime.get_secure_cur_over_volt_count = 0;
		info->check_vbat_ov = true;
		if (info->proc_data.secure_info.secure_cur <=
		    info->pps_taper_fcc_ma)
			info->proc_data.stop_charging = true;
		mca_log_err(
			"trigger over voltage secure_cur: %d, pps_taper_fcc_ma: %d\n",
			info->proc_data.secure_info.secure_cur,
			info->pps_taper_fcc_ma);
	}

	mca_log_info("max_vbatt:%d delta_fv:%d secure_cur:%d\n",
		     info->proc_data.secure_info.max_vbatt, delta_fv,
		     info->proc_data.secure_info.secure_cur);
	secure_cur = info->proc_data.secure_info.secure_cur;
	return secure_cur;
}

static void
mca_eu_pps_anti_disconnection_strategy(struct mca_quick_charge_info *info)
{
	s64 now;

	if (!info->is_eu_model)
		return;

	if (!info->online) {
		info->runtime.eu_pps_anti_disconnection_strategy_start_flag =
			false;
		info->runtime.eu_pps_anti_disconnection_strategy_trigger =
			false;
		info->runtime.eu_pps_anti_disconnection_strategy_count = 0;
		info->proc_data.max_adap_ibat = 0;
		mca_log_info("reset param\n");
		return;
	}

	if (info->proc_data.adp_type != XM_CHARGER_TYPE_PD_VERIFY)
		return;

	if (info->proc_data.ibus >= info->proc_data.max_adp_curr - 200) {
		info->runtime.eu_pps_anti_disconnection_strategy_count = 0;
		if (info->runtime.eu_pps_anti_disconnection_strategy_trigger) {
			mca_log_info("eu_pps has trigged\n");
			return;
		}
		now = ktime_get_boottime_seconds();
		if (info->runtime.eu_pps_anti_disconnection_strategy_start_flag) {
			if (now - info->runtime
					    .eu_pps_anti_disconnection_strategy_timer_start <
			    120)
				return;
			info->proc_data.max_adap_ibat =
				info->proc_data.max_ibat_final * 2 / 3;
			info->runtime
				.eu_pps_anti_disconnection_strategy_trigger =
				true;
			mca_log_info(
				"info->runtime.eu_pps_anti_disconnection_strategy_trigger:%d max_adap_ibat:[%d] max_ibat_final[%d]\n",
				info->runtime
					.eu_pps_anti_disconnection_strategy_trigger,
				info->proc_data.max_adap_ibat,
				info->proc_data.max_ibat_final);
		} else {
			info->runtime
				.eu_pps_anti_disconnection_strategy_timer_start =
				now;
			mca_log_info(
				"info->runtime.eu_pps_anti_disconnection_strategy_timer_start: %lld\n",
				now);
			info->runtime
				.eu_pps_anti_disconnection_strategy_start_flag =
				true;
		}
		return;
	}

	if (info->runtime.eu_pps_anti_disconnection_strategy_start_flag &&
	    info->runtime.eu_pps_anti_disconnection_strategy_count >= 3) {
		info->runtime.eu_pps_anti_disconnection_strategy_start_flag =
			false;
		info->runtime.eu_pps_anti_disconnection_strategy_count = 0;
		mca_log_info(
			" info->runtime.eu_pps_anti_disconnection_strategy_count %d reset timer for eu_pps max ibus\n",
			info->runtime.eu_pps_anti_disconnection_strategy_count);
		return;
	}
	if (!info->runtime.eu_pps_anti_disconnection_strategy_start_flag)
		return;
	info->runtime.eu_pps_anti_disconnection_strategy_count++;
	mca_log_info(
		" info->runtime.eu_pps_anti_disconnection_strategy_count %d \n",
		info->runtime.eu_pps_anti_disconnection_strategy_count);
}

/* todo:add multi battery process */
static int mca_quick_charge_select_max_ibat(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &(info->proc_data);
	int cur_stage = proc_data->cur_stage[FG_IC_MASTER];
	int cur_max = proc_data->cur_volt_para[FG_IC_MASTER]
			      ->volt_para[cur_stage / 2]
			      .current_max;
	int volt_para_size =
		proc_data->cur_volt_para[FG_IC_MASTER]->volt_para_size;
	int cur_min = proc_data->cur_volt_para[FG_IC_MASTER]
			      ->volt_para[volt_para_size - 1]
			      .current_min;
	int thermal_cur;
	int channel_cur;
	int secure_cur = mca_quick_charger_get_secure_cur(info);
	int delta_cur = READ_ONCE(info->smartchg_data.delta_ichg);
	int base_limit_curr, ret;

	if (READ_ONCE(info->smartchg_data.fcc))
		cur_max = min(cur_max, READ_ONCE(info->smartchg_data.fcc));
	if (info->support_ichg_cutoff_priority)
		cur_max = max(cur_max, cur_min);
	if (READ_ONCE(info->target_thermal_flip))
		cur_max = min(cur_max, READ_ONCE(info->target_thermal_flip));

	mca_log_err("cur_stage %d cur_max %d delta_cur %d cur_work_cp %d\n",
		    cur_stage, cur_max, delta_cur, proc_data->cur_work_cp);
	if (info->dtpt_status)
		cur_max = cur_max * MCA_DTPT_MOLECULE_SCALE /
			  MCA_DTPT_DENOM_SCALE;
	else
		cur_max = cur_max - delta_cur;

	if (proc_data->cur_work_cp != MCA_QUICK_CHG_CP_DUAL) {
		thermal_cur = READ_ONCE(
			proc_data->thermal_cur[MCA_QUICK_CHG_CH_SINGLE]);
		channel_cur = proc_data->single_curr;
	} else {
		thermal_cur = READ_ONCE(
			proc_data->thermal_cur[MCA_QUICK_CHG_CH_MULTI]);
		channel_cur = proc_data->max_curr;
	}
	mca_log_info("cur_max %d secure_cur %d channel_cur %d thermal_cur %d\n",
		     cur_max, secure_cur, channel_cur, thermal_cur);
	if (thermal_cur)
		cur_max = min(cur_max, thermal_cur);

	if (secure_cur)
		cur_max = min(cur_max, secure_cur);

	cur_max = min(cur_max, channel_cur);
	cur_max = min(cur_max, proc_data->temp_max_cur[FG_IC_MASTER]);
	if (proc_data->max_adap_ibat)
		cur_max = min(cur_max, proc_data->max_adap_ibat);
	cur_max = min(cur_max, proc_data->max_adp_curr * proc_data->ratio);
	if (info->support_base_flip && proc_data->sw_ocp_curr)
		cur_max = min(cur_max, proc_data->sw_ocp_curr);
	/* will overcharge when cur_max < cur_in and terminate by cp. */
	if (!info->hardware_cv && cur_max < cur_min)
		return 0;

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_PD_VERIFY &&
	    !info->is_eu_model) {
		cur_max -= 200;
		if (cur_max > MCA_QUICK_CHG_PPS_BOOST_FCC_CURR_TH)
			cur_max = MCA_QUICK_CHG_PPS_BOOST_FCC_CURR_TH;
	}
	mca_log_info("support_base_flip:[]: %d\n", info->support_base_flip);
	if (info->support_base_flip) {
		base_limit_curr =
			mca_quick_charger_get_base_limit_cur(info, cur_max);
		if (base_limit_curr)
			cur_max = min(cur_max, base_limit_curr);
		ret = mca_quick_charger_set_flip_cur(info);
		if (ret)
			return ret;
	}
	return cur_max;
}

/* now only support single 1S battery, 1S2P battery to do */
static int mca_qc_get_vbus_change_trend(struct mca_quick_charge_info *info)
{
	int dir = DIR_HOLD, ibus = 0, vbus = 0, ret = 0;
	int vbat_now_mv = info->proc_data.vbat[FG_IC_MASTER];
	int ibat_now_ma = info->proc_data.ibat_total;
	int target_limit_fcc_ma, target_limit_ibus_ma, ibat_qc_max_ma,
		ibus_qc_max_ma;
	int thermal;
	int delta_fv = READ_ONCE(info->smartchg_data.delta_fv);

	/* now only support single 1S battery, 1S2P battery to do*/
	info->qc_normal_charge_fv_max_mv =
		info->proc_data.temp_max_fv[FG_IC_MASTER];
	ret = mca_qc_quick_charge_update_ibus(info);
	if (ret) {
		mca_log_err("regulation qc get ibus failed\n");
		return ret;
	}

	ibus = info->proc_data.ibus;

	ret = mca_qc_quick_charge_update_vbus(info);
	if (ret) {
		mca_log_err("regulation qc get vbus failed\n");
		return ret;
	}
	vbus = info->proc_data.vbus;

	mca_log_info("ibat: %d, ibus: %d, vbus:%d\n", ibat_now_ma, ibus, vbus);

	if (info->proc_data.adp_type == XM_CHARGER_TYPE_HVDCP3_B) {
		ibat_qc_max_ma = info->qc3_ibat_max_limit_ma;
		ibus_qc_max_ma = info->qc3_max_ibus_limit_ma;
	} else {
		ibat_qc_max_ma = info->qc3p5_max_ibat_limit_ma;
		ibus_qc_max_ma = info->qc3p5_max_ibus_limit_ma;
	}

	thermal = READ_ONCE(
		info->thermal_cur[CHG_MODE_DIV2][MCA_QUICK_CHG_CH_SINGLE]);
	if (thermal > 0 && thermal < 1500)
		return -ERANGE;
	target_limit_fcc_ma = thermal ? min(thermal, ibat_qc_max_ma) :
					ibat_qc_max_ma;
	target_limit_ibus_ma = thermal ?
				       min(thermal / 2 + 100, ibus_qc_max_ma) :
				       ibus_qc_max_ma;

	if (ibat_now_ma ==
		    info->runtime.qc_get_vbus_change_trend_ibat_now_ma_before &&
	    info->runtime.qc_get_vbus_change_trend_ibatt_count < 5) {
		info->runtime.qc_get_vbus_change_trend_ibatt_count++;
		info->runtime.qc_get_vbus_change_trend_ibatt_change = 0;
	} else {
		info->runtime.qc_get_vbus_change_trend_ibatt_change = 1;
		info->runtime.qc_get_vbus_change_trend_ibatt_count = 0;
		info->runtime.qc_get_vbus_change_trend_ibat_now_ma_before =
			ibat_now_ma;
	}

	if (vbat_now_mv ==
		    info->runtime.qc_get_vbus_change_trend_vbat_now_mv_before &&
	    info->runtime.qc_get_vbus_change_trend_vbatt_count < 5) {
		info->runtime.qc_get_vbus_change_trend_vbatt_count++;
		info->runtime.qc_get_vbus_change_trend_vbatt_change = 0;
	} else {
		info->runtime.qc_get_vbus_change_trend_vbatt_change = 1;
		info->runtime.qc_get_vbus_change_trend_vbatt_count = 0;
		info->runtime.qc_get_vbus_change_trend_vbat_now_mv_before =
			vbat_now_mv;
	}

	switch (info->proc_data.adp_type) {
	case XM_CHARGER_TYPE_HVDCP3_B:
		if (vbus <= info->qc3_max_vbus_limit_mv &&
		    ibus < target_limit_ibus_ma - 500 &&
		    (info->runtime.qc_get_vbus_change_trend_vbatt_change &&
		     vbat_now_mv < info->qc_normal_charge_fv_max_mv - 50 -
					   delta_fv) &&
		    (info->runtime.qc_get_vbus_change_trend_ibatt_change &&
		     ibat_now_ma < target_limit_fcc_ma - 700)) {
			dir = DIR_UP;
			mca_log_info("QC3 D plus pluse sent\n");
		}
		if ((info->runtime.qc_get_vbus_change_trend_vbatt_change &&
		     vbat_now_mv > info->qc_normal_charge_fv_max_mv - delta_fv -
					   15) ||
		    (info->runtime.qc_get_vbus_change_trend_ibatt_change &&
		     ibat_now_ma > target_limit_fcc_ma) ||
		    ibus > target_limit_ibus_ma + 300) {
			info->runtime.qc_get_vbus_change_trend_decrement_count++;
			if (info->runtime
				    .qc_get_vbus_change_trend_decrement_count ==
			    2) {
				info->runtime
					.qc_get_vbus_change_trend_decrement_count =
					0;
				dir = DIR_DOWN;
				mca_log_info("QC3 D mius pluse sent\n");
			}
		}
		break;
	case XM_CHARGER_TYPE_HVDCP3P5:
		if (vbus <= info->qc3p5_max_vbus_limit_mv &&
		    ibus < target_limit_ibus_ma - 100 &&
		    (info->runtime.qc_get_vbus_change_trend_vbatt_change &&
		     vbat_now_mv < info->qc_normal_charge_fv_max_mv - 20 -
					   delta_fv) &&
		    (info->runtime.qc_get_vbus_change_trend_ibatt_change &&
		     ibat_now_ma < target_limit_fcc_ma - 50)) {
			dir = DIR_UP;
			mca_log_info("QC3P5 D plus pluse sent\n");
		}
		if ((info->runtime.qc_get_vbus_change_trend_vbatt_change &&
		     vbat_now_mv > info->qc_normal_charge_fv_max_mv - 10 -
					   delta_fv) ||
		    (info->runtime.qc_get_vbus_change_trend_ibatt_change &&
		     ibat_now_ma > target_limit_fcc_ma + 50) ||
		    (ibus > target_limit_ibus_ma + 50)) {
			dir = DIR_DOWN;
			mca_log_info("QC3P5 D mius pluse sent\n");
		}
		break;
	default:
		break;
	}

	return dir;
}

static int mca_qc_quick_charge_regulation(struct mca_quick_charge_info *info)
{
	int qc_pluse_direction = DIR_HOLD, hvdcp_cmd;
	int ret = 0;

	qc_pluse_direction = mca_qc_get_vbus_change_trend(info);
	if (qc_pluse_direction < 0)
		return qc_pluse_direction;

	if (qc_pluse_direction == DIR_UP)
		hvdcp_cmd = QC3_SINGLE_INCREMENT;
	else if (qc_pluse_direction == DIR_DOWN)
		hvdcp_cmd = QC3_SINGLE_DECREMENT;
	else
		return 0;

	mca_log_info("QC3/3+ set hvdcp cmd %d\n", hvdcp_cmd);
	ret = protocol_class_qc_set_volt_cmd(TYPEC_PORT_0, hvdcp_cmd);
	if (ret) {
		mca_log_err("QC3/3+ set pluse hvdcp cmd failed\n");
		return ret;
	}

	return 0;
}

static int
mca_quick_charge_select_min_vbatt_th(struct mca_quick_charge_info *info)
{
	int volt_para_size =
		info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para_size;
	int cur_stage = info->proc_data.cur_stage[FG_IC_MASTER];
	int vbat_th = info->proc_data.cur_volt_para[FG_IC_MASTER]
			      ->volt_para[cur_stage / 2]
			      .voltage;
	int delta_fv = READ_ONCE(info->smartchg_data.delta_fv);

	if ((cur_stage / 2) == (volt_para_size - 1)) {
		mca_log_err("vbatt_th %d delta_fv %d pps_taper_vol_hys:%d\n",
			    vbat_th, delta_fv, info->pps_taper_vol_hys);
		vbat_th -= delta_fv;
		vbat_th -= info->pps_taper_vol_hys;
	}

	return vbat_th;
}

#define SINGLE_CP_VTERM_ADJUST_PERIOD 4
#define SINGLE_CP_VTERM_HEADROOM_LOW 24
#define SINGLE_CP_VTERM_HEADROOM_HIGH 36
#define SINGLE_CP_VTERM_STEP_DOWN 5
#define SINGLE_CP_VTERM_STEP_UP 10

static int strategy_quickchg_adjust_vterm(struct mca_quick_charge_info *info)
{
	int ret, ffc_vterm, pack_vbat, vterm;
	s64 final_vterm, headroom;

	ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_JEITA,
					   STRATEGY_STATUS_TYPE_JEITA_FFC_VTERM,
					   &ffc_vterm);
	if (ret)
		return ret;
	ret = platform_class_buckchg_ops_get_pack_vbat(MAIN_BUCK_CHARGER,
						       &pack_vbat);
	if (ret)
		return ret;
	final_vterm = (s64)ffc_vterm - READ_ONCE(info->smartchg_data.delta_fv);
	if (ffc_vterm <= 0 || pack_vbat <= 0 || final_vterm <= 0 ||
	    final_vterm > INT_MAX)
		return -ERANGE;
	vterm = info->ffc_final_vterm == final_vterm ?
			info->last_override_vterm :
			final_vterm;
	if (++info->vterm_adjust_count > SINGLE_CP_VTERM_ADJUST_PERIOD &&
	    final_vterm < pack_vbat) {
		headroom = (s64)info->pmic_fv_compensation + vterm - pack_vbat;
		if (headroom <= SINGLE_CP_VTERM_HEADROOM_LOW)
			vterm = min_t(s64, final_vterm,
				      (s64)vterm + SINGLE_CP_VTERM_STEP_UP);
		else if (headroom >= SINGLE_CP_VTERM_HEADROOM_HIGH)
			vterm -= SINGLE_CP_VTERM_STEP_DOWN;
	}
	if (vterm <= 0)
		return -ERANGE;
	ret = mca_vote(info->term_volt_voter, "single_cp_pmic", true, vterm);
	if (ret)
		return ret;
	info->ffc_final_vterm = final_vterm;
	info->override_vterm = vterm;
	info->last_override_vterm = vterm;
	if (info->vterm_adjust_count > SINGLE_CP_VTERM_ADJUST_PERIOD)
		info->vterm_adjust_count = 0;
	return 0;
}

#define SINGLE_CP_CUR_MAX_TH 9000
#define SINGLE_CP_ICL_BOOST 500

static int
strategy_quickchg_single_cp_cleanup(struct mca_quick_charge_info *info)
{
	int ret, rc;

	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		return ret;
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", true, 0);
	rc = mca_vote(info->buck_input_voter, "single_cp", false, 0);
	mca_quick_charge_record_error(&ret, rc);
	rc = mca_vote(info->buck_charge_curr_voter, "single_cp", false, 0);
	mca_quick_charge_record_error(&ret, rc);
	rc = mca_vote(info->term_volt_voter, "single_cp_pmic", false, 0);
	mca_quick_charge_record_error(&ret, rc);
	if (!ret) {
		info->last_pmih_fcc = 0;
		info->ffc_final_vterm = 0;
		info->last_override_vterm = 0;
		info->vterm_adjust_count = 0;
	}
	return ret;
}

static int
strategy_quickchg_pmic_single_cp_charging(struct mca_quick_charge_info *info,
					  int cur_max)
{
	int ret, fastcharge, vbat, fcc, icl;

	fastcharge = strategy_class_fg_get_fastcharge();
	if (fastcharge < 0)
		return fastcharge;
	if (!fastcharge &&
	    (cur_max < SINGLE_CP_CUR_MAX_TH ||
	     info->proc_data.adp_type != XM_CHARGER_TYPE_PD_VERIFY))
		return strategy_quickchg_single_cp_cleanup(info);
	ret = strategy_class_fg_ops_get_voltage(&vbat);
	if (ret)
		return ret;
	if (vbat <= 0)
		return -ERANGE;
	if (vbat >= info->vbat_threshold || info->single_cp_buck_disabled) {
		info->single_cp_buck_disabled = true;
		return strategy_quickchg_single_cp_cleanup(info);
	}
	if (fastcharge) {
		ret = strategy_quickchg_adjust_vterm(info);
		if (ret)
			return ret;
	}
	fcc = info->pmih_fcc_value[PMIC_SINGLE_CP_THRESHOLD_NR];
	for (int i = 0; i < PMIC_SINGLE_CP_THRESHOLD_NR; i++) {
		if (info->cur_max_threshold[i] < cur_max &&
		    info->ibus_threshold[i] < info->proc_data.ibus) {
			fcc = info->pmih_fcc_value[i];
			break;
		}
	}
	if (fcc <= 0 || fcc > INT_MAX - SINGLE_CP_ICL_BOOST)
		return -ERANGE;
	icl = fcc / 2;
	if (fcc != info->pmih_fcc_value[PMIC_SINGLE_CP_THRESHOLD_NR])
		icl += SINGLE_CP_ICL_BOOST;
	if (fcc == info->last_pmih_fcc)
		return 0;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		goto rollback;
	ret = mca_vote(info->buck_input_voter, "single_cp", true, icl);
	if (ret)
		goto rollback;
	ret = mca_vote(info->buck_charge_curr_voter, "single_cp", true, fcc);
	if (ret)
		goto rollback;
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", false, 0);
	if (ret)
		goto rollback;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", false, 0);
	if (ret)
		goto rollback;
	ret = platform_class_buckchg_ops_set_restart_aicl(MAIN_BUCK_CHARGER,
							  true);
	if (ret)
		goto rollback;
	info->last_pmih_fcc = fcc;
	return 0;
rollback:
	strategy_quickchg_single_cp_cleanup(info);
	return ret;
}

/* Caller holds buck_parallel_lock. Keep input suspended until all limits and
 * frequency changes are acknowledged. A failed cleanup must be retried.
 */
static int strategy_quickchg_disable_buck_parallel(struct mca_quick_charge_info *info)
{
	int ret, rc;

	info->buck_parallel_dirty = true;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		return ret;
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", true, 0);
	rc = platform_class_buckchg_ops_set_buck_fsw(MAIN_BUCK_CHARGER, 5000);
	mca_quick_charge_record_error(&ret, rc);
	rc = mca_vote(info->buck_input_voter, "parallel_qc", false, 0);
	mca_quick_charge_record_error(&ret, rc);
	rc = mca_vote(info->buck_charge_curr_voter, "parallel_qc", false, 0);
	mca_quick_charge_record_error(&ret, rc);
	if (!ret) {
		info->buck_parallel_active = false;
		info->buck_parallel_dirty = false;
	}
	return ret;
}

static int
strategy_quickchg_enable_buck_charging(struct mca_quick_charge_info *info,
				       int buck_icl_val, int buck_fcc_val,
				       bool enable)
{
	int ret = 0, role;
	bool cp_enabled;

	mutex_lock(&info->buck_parallel_lock);
	if (enable && (READ_ONCE(info->stopping) || info->stop_pending ||
		       info->proc_data.stop_charging)) {
		ret = -ESHUTDOWN;
		goto out;
	}
	if (info->buck_parallel_dirty) {
		ret = strategy_quickchg_disable_buck_parallel(info);
		if (ret)
			goto out;
	}
	if (!enable) {
		if (!info->buck_parallel_active)
			goto out;
		/* Teardown cannot depend on a sensor, or on a CP already disabled. */
		if (!info->stop_pending && !READ_ONCE(info->stopping)) {
			ret = mca_quick_charge_update_ibus(info);
			if (ret)
				goto out;
			if (info->proc_data.ibus <= 0 || info->proc_data.ibus >= 3850)
				goto out;
		}
		ret = strategy_quickchg_disable_buck_parallel(info);
		goto out;
	}
	if (buck_icl_val <= 0 || buck_fcc_val <= 0) {
		ret = -EINVAL;
		goto out;
	}
	role = info->proc_data.cur_work_cp;
	if (role != MCA_QUICK_CHG_CP_MASTER && role != MCA_QUICK_CHG_CP_SLAVE &&
	    role != MCA_QUICK_CHG_CP_DUAL) {
		ret = -EINVAL;
		goto out;
	}
	for (int i = CP_ROLE_MASTER; i <= CP_ROLE_SLAVE; i++) {
		if (role != MCA_QUICK_CHG_CP_DUAL && role != i)
			continue;
		ret = platform_class_cp_get_charging_enabled(i, &cp_enabled);
		if (ret)
			goto out;
		if (!cp_enabled) {
			ret = -EAGAIN;
			goto out;
		}
	}
	ret = mca_quick_charge_update_ibus(info);
	if (ret || info->proc_data.ibus <= 2500)
		goto out;
	if (info->buck_parallel_active && info->buck_parallel_icl == buck_icl_val &&
	    info->buck_parallel_fcc == buck_fcc_val)
		goto out;
	info->buck_parallel_dirty = true;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", true, 1);
	if (ret)
		goto rollback;
	ret = platform_class_buckchg_ops_set_buck_fsw(MAIN_BUCK_CHARGER, 18000);
	if (ret)
		goto rollback;
	/* Ordinary MIN votes preserve thermal/JEITA restrictions. */
	ret = mca_vote(info->buck_input_voter, "parallel_qc", true, buck_icl_val);
	if (ret)
		goto rollback;
	ret = mca_vote(info->buck_charge_curr_voter, "parallel_qc", true, buck_fcc_val);
	if (ret)
		goto rollback;
	/* Replace only our own CP-only zero-current vote; retain all others. */
	ret = mca_vote(info->buck_charge_curr_voter, "wire_qc", false, 0);
	if (ret)
		goto rollback;
	ret = mca_vote(info->input_suspend_voter, "wire_qc", false, 0);
	if (ret)
		goto rollback;
	ret = platform_class_buckchg_ops_set_restart_aicl(MAIN_BUCK_CHARGER, true);
	if (ret)
		goto rollback;
	info->buck_parallel_active = true;
	info->buck_parallel_dirty = false;
	info->buck_parallel_icl = buck_icl_val;
	info->buck_parallel_fcc = buck_fcc_val;
	goto out;
rollback:
	/* Return the first error; dirty state records failed rollback separately. */
	strategy_quickchg_disable_buck_parallel(info);
out:
	mutex_unlock(&info->buck_parallel_lock);
	return ret;
}

#define MCA_QUICK_CHG_O11U_P0GL 0x100000
#define MCA_QUICK_CHG_O11U_P01CN 0x00001
#define MCA_QUICK_CHG_O11U_P01GL 0x100001
#define MCA_QUICK_CHG_O11U_P1CN 0x10000
#define MCA_QUICK_CHG_O11U_P1GL 0x110000
#define MCA_QUICK_CHG_O11U_P1CN2 0x10002
#define MCA_QUICK_CHG_O11U_P1CN3 0x10003

/* todo: add mutil battery process */
static int mca_quick_charge_regulation(struct mca_quick_charge_info *info)
{
	int vbat = info->proc_data.vbat[FG_IC_MASTER];
	int ibat = info->proc_data.ibat_total;
	int cur_stage = info->proc_data.cur_stage[FG_IC_MASTER];
	int cur_min = info->proc_data.cur_volt_para[FG_IC_MASTER]
			      ->volt_para[cur_stage / 2]
			      .current_min;
	int ret, ibus, cur_max, vstep;
	int vbat_th;
	int final_vstep;
	u64 time_now_ms = ktime_get_boottime_ns() / 1000000;
	int vbus_mv;
	int volt_para_size =
		info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para_size;
	u64 boost_time_diff_ms =
		time_now_ms - info->runtime.regulation_last_boost_time_ms;
	u64 buck_time_diff_ms =
		time_now_ms - info->runtime.regulation_last_buck_time_ms;

	ret = mca_quick_charge_update_ibus(info);
	if (ret) {
		mca_log_err("regulation get ibus failed\n");
		return -1;
	}
	ibus = info->proc_data.ibus;

	mca_eu_pps_anti_disconnection_strategy(info);

	cur_max = mca_quick_charge_select_max_ibat(info);
	if (cur_max <= info->cp_switch_pmic_th) {
		mca_log_info("cur_max too low, stop quick charging: %d <= %d\n",
			     cur_max, info->cp_switch_pmic_th);
		info->proc_data.stop_charging = true;
		return -ERANGE;
	}

	vbat_th = mca_quick_charge_select_min_vbatt_th(info);
	vstep = mca_quick_charge_get_vstep((s64)cur_max - ibat, info, vbat_th);

	if (info->proc_data.adp_type != XM_CHARGER_TYPE_PPS) {
		info->proc_data.ibus_compensation = 0;
	} else {
		if (cur_stage == (2 * volt_para_size - 1))
			info->proc_data.ibus_compensation = 0;
		else if (info->support_cancel_compensation &&
			 vbat > info->max_vbat_threshold) {
			info->proc_data.ibus_compensation = 0;
			mca_log_info("max_vbat_threshold %d, vbat %d\n",
				     info->max_vbat_threshold, vbat);
		} else {
			if (!info->proc_data.ibus_compensation) {
				switch (info->proc_data.work_mode) {
				case MCA_QUICK_CHG_MODE_DIV_1:
					info->proc_data.ibus_compensation =
						info->ibus_compensation
							[CHG_MODE_DIV1];
					break;
				case MCA_QUICK_CHG_MODE_DIV_2:
					info->proc_data.ibus_compensation =
						info->ibus_compensation
							[CHG_MODE_DIV2];
					break;
				case MCA_QUICK_CHG_MODE_DIV_4:
					info->proc_data.ibus_compensation =
						info->ibus_compensation
							[CHG_MODE_DIV4];
					break;
				default:
					break;
				}
				mca_log_info("reset ibus_compensation\n");
			}
		}
	}

	/* cv:cur_stage % 2 == 1 */
	if (cur_stage % 2) {
		if (vbat >= vbat_th) {
			if (abs(vbat_th - vbat) * info->proc_data.ratio >=
			    MCA_QUICK_CHG_DEFAULT_VSTEP)
				final_vstep =
					max(info->proc_data.ratio *
						    (vbat_th - vbat),
					    -5 * MCA_QUICK_CHG_DEFAULT_VSTEP);
			else
				final_vstep = -MCA_QUICK_CHG_DEFAULT_VSTEP;
		} else if (ibus - info->proc_data.ibus_compensation >
				   cur_max / info->proc_data.ratio ||
			   ibat > cur_max) {
			final_vstep = -vstep;
		} else if (ibus - info->proc_data.ibus_compensation <
				   (cur_max - info->proc_data.delta_ibat) /
					   info->proc_data.ratio &&
			   ibat < cur_max - info->proc_data.delta_ibat) {
			final_vstep = vstep;
		} else {
			final_vstep = 0;
		}
	} else { // CC
		if (ibus - info->proc_data.ibus_compensation >
			    cur_max / info->proc_data.ratio ||
		    ibat > cur_max) {
			final_vstep = -vstep;
		} else if (ibus - info->proc_data.ibus_compensation <
				   (cur_max - info->proc_data.delta_ibat) /
					   info->proc_data.ratio &&
			   ibat < cur_max - info->proc_data.delta_ibat) {
			final_vstep = vbat < vbat_th - 10 ?
					      vstep :
					      MCA_QUICK_CHG_DEFAULT_VSTEP;
		} else {
			final_vstep = 0;
		}
	}

	if (info->boost_done) {
		if ((final_vstep == MCA_QUICK_CHG_DEFAULT_VSTEP &&
		     boost_time_diff_ms < 2000) ||
		    (final_vstep == MCA_QUICK_CHG_DEFAULT_VSTEP &&
		     buck_time_diff_ms < 1000))
			final_vstep = 0;
		else if (final_vstep == -MCA_QUICK_CHG_DEFAULT_VSTEP &&
			 buck_time_diff_ms < 1000)
			final_vstep = 0;
	}

	if (info->en_buck_parallel_chg && cur_max > 16000) {
		if (0 /*mca_quick_charge_is_en_buck_hwid()*/) {
			ret = strategy_quickchg_enable_buck_charging(
				info, info->buck_icl_fcc_curr[0],
				info->buck_icl_fcc_curr[1], true);
		} else {
			ret = strategy_quickchg_enable_buck_charging(
				info, info->buck_icl_fcc_curr[0] - 500,
				info->buck_icl_fcc_curr[1] - 2000, true);
		}
	} else if (info->en_buck_parallel_chg) {
		ret = strategy_quickchg_enable_buck_charging(info, 0, 0, false);
	}

	if (info->en_buck_parallel_chg && ret)
		return ret;

	if (info->pmic_single_cp_chg) {
		ret = strategy_quickchg_pmic_single_cp_charging(info, cur_max);
		if (ret)
			return ret;
	}

	if (final_vstep > 0) {
		info->runtime.regulation_last_boost_time_ms = time_now_ms;
	} else if (final_vstep < 0) {
		info->boost_done = true;
		info->runtime.regulation_last_buck_time_ms = time_now_ms;
	}

	info->proc_data.cur_adp_volt += final_vstep;
	info->proc_data.cur_adp_cur = info->proc_data.max_adp_curr;
	ret = platform_class_cp_get_bus_voltage(
		info->proc_data.cur_work_cp == MCA_QUICK_CHG_CP_SLAVE ?
			CP_ROLE_SLAVE :
			CP_ROLE_MASTER,
		&vbus_mv);
	if (ret)
		return ret;
	mca_log_err(
		"cur_stage[%d]: adp_volt: %d/%d, ibat: %d/%d/%d/%d, vbat: %d/%d, ibus: %d/%d, time_diff: %llu/%llu, final_vstep: %d\n",
		cur_stage, info->proc_data.cur_adp_volt, vbus_mv, cur_max,
		cur_min, ibat, cur_max - ibat, vbat_th, vbat, ibus,
		info->proc_data.ibus_compensation, boost_time_diff_ms,
		buck_time_diff_ms, final_vstep);
	ret = mca_quick_charge_req_adp_volt_and_cur(info);
	if (ret)
		mca_log_err("regulation req adp volt failed\n");

	return ret;
}

static int
mca_quick_charge_is_charge_abnormal(struct mca_quick_charge_info *info)
{
	bool chg_enable = false, chg_enable_slave = false;
	bool fg_err = false, fg_err_slave = false;
	int ret, rc;

	if (info->proc_data.cur_work_cp != MCA_QUICK_CHG_CP_DUAL &&
	    info->proc_data.cur_work_cp != MCA_QUICK_CHG_CP_MASTER &&
	    info->proc_data.cur_work_cp != MCA_QUICK_CHG_CP_SLAVE)
		return -EINVAL;

	if (info->proc_data.cur_work_cp == MCA_QUICK_CHG_CP_DUAL) {
		ret = platform_class_cp_get_charging_enabled(CP_ROLE_MASTER, &chg_enable);
		rc = platform_class_cp_get_charging_enabled(CP_ROLE_SLAVE, &chg_enable_slave);
		if (ret || rc)
			return ret ? ret : rc;
		if (!chg_enable || !chg_enable_slave) {
			info->proc_data.total_err++;
			info->proc_data.error_num[!chg_enable ?
				MCA_QUICK_CHG_CP_MASTER : MCA_QUICK_CHG_CP_SLAVE]++;
			platform_class_cp_dump_register(CP_ROLE_MASTER);
			platform_class_cp_dump_register(CP_ROLE_SLAVE);
			return -EIO;
		}
	} else {
		ret = platform_class_cp_get_charging_enabled(info->proc_data.cur_work_cp,
			&chg_enable);
		if (ret)
			return ret;
		if (!chg_enable) {
			info->proc_data.total_err++;
			info->proc_data.error_num[info->proc_data.cur_work_cp]++;
			platform_class_cp_dump_register(CP_ROLE_MASTER);
			return -EIO;
		}
	}

	/* Dual-CP operation must check gauge errors too; it is not an early
	 * success path. Unknown I/O status must never become a healthy sample.
	 */
	ret = platform_fg_ops_get_error_state(FG_IC_MASTER, &fg_err);
	if (info->batt_type > MCA_BATTERY_TYPE_SINGLE_NUM_MAX) {
		rc = platform_fg_ops_get_error_state(FG_IC_SLAVE, &fg_err_slave);
		if (!ret)
			ret = rc;
	}
	if (ret)
		return ret;
	return fg_err || fg_err_slave ? -EIO : 0;
}

static int
mca_qc_quick_charge_is_charge_abnormal(struct mca_quick_charge_info *info)
{
	bool chg_enable = false;
	int ret;

	ret = platform_class_cp_get_charging_enabled(CP_ROLE_MASTER, &chg_enable);
	if (ret)
		return ret;
	if (!chg_enable) {
		info->proc_data.total_err++;
		info->proc_data.error_num[MCA_QUICK_CHG_CP_MASTER]++;
		return -EIO;
	}
	return 0;
}

static int mca_quick_charge_try2_single_path(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	int ret, keep, drop;

	ret = mca_quick_charge_update_ibus(info);
	if (ret)
		return ret;
	if (proc_data->ibus > proc_data->multi_ibus_th - proc_data->ibus_dec)
		return 0;
	if (++info->mult_to_single_cnt <= info->mult_to_single_count)
		return 0;
	keep = proc_data->cp_path_enable[CP_ROLE_MASTER] ? CP_ROLE_MASTER : CP_ROLE_SLAVE;
	drop = keep == CP_ROLE_MASTER ? CP_ROLE_SLAVE : CP_ROLE_MASTER;
	ret = platform_class_cp_set_charging_enable(drop, false);
	if (ret)
		return ret;
	ret = platform_class_cp_enable_adc(drop, false);
	if (ret)
		return ret;
	/* Do not publish single mode while the other CP's state is unknown. */
	proc_data->cur_work_cp = keep;
	info->mult_to_single_cnt = 0;
	return 0;
}

static int mca_quick_charge_try2_multi_path(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	int ret, rc, ibus, cp_role, th;

	if (proc_data->cur_work_cp != MCA_QUICK_CHG_CP_MASTER &&
	    proc_data->cur_work_cp != MCA_QUICK_CHG_CP_SLAVE)
		return -EINVAL;
	ret = mca_quick_charge_update_ibus(info);
	if (ret)
		return ret;
	th = proc_data->dual_cp_count ? proc_data->again_multi_ibus_th :
					proc_data->multi_ibus_th;
	if (proc_data->ibus < th + proc_data->ibus_inc)
		return 0;
	cp_role = proc_data->cur_work_cp == MCA_QUICK_CHG_CP_MASTER ?
			  CP_ROLE_SLAVE :
			  CP_ROLE_MASTER;
	if (proc_data->error_num[cp_role] >= MCA_QUICK_CHG_SINGLE_MAX_ERR_COUNT)
		return 0;
	ret = platform_class_cp_enable_adc(cp_role, true);
	if (ret)
		goto rollback;
	ret = platform_class_cp_set_mode(cp_role, proc_data->cur_cp_mode);
	if (ret)
		goto rollback;
	if (mca_quick_charge_blocked(info)) {
		ret = -ECANCELED;
		goto rollback;
	}
	ret = platform_class_cp_set_charging_enable(cp_role, true);
	if (ret)
		goto rollback;
	ret = mca_quick_charge_msleep(500, info);
	if (ret)
		goto rollback;
	ret = platform_class_cp_get_bus_current(cp_role, &ibus);
	if (ret)
		goto rollback;
	if (ibus < MCA_QUICK_CHG_OPEN_PATH_IBUS_TH) {
		ret = -EAGAIN;
		goto rollback;
	}
	proc_data->cur_work_cp = MCA_QUICK_CHG_CP_DUAL;
	proc_data->dual_cp_count++;
	return 0;
rollback:
	proc_data->error_num[cp_role]++;
	rc = platform_class_cp_set_charging_enable(cp_role, false);
	if (!rc)
		rc = platform_class_cp_enable_adc(cp_role, false);
	if (rc) {
		info->stop_pending = true;
		proc_data->stop_charging = true;
		mca_log_err("CP path rollback failed: %d\\n", rc);
	}
	return ret;
}

static int mca_check_cp_work_mode(struct mca_quick_charge_info *info)
{
	struct mca_quick_charge_process_data *proc_data = &info->proc_data;
	int cur_stage = proc_data->cur_stage[FG_IC_MASTER];
	int vbat = proc_data->vbat[FG_IC_MASTER];
	int volt_para_size;
	int adp_min_volt;
	int fcc, select_mode;
	bool ffc_flag = proc_data->ffc_flag;
	int ret;

	if (!info->support_mode_switch)
		return 0;
	if (!proc_data->cur_volt_para[FG_IC_MASTER])
		return -EINVAL;
	volt_para_size = proc_data->cur_volt_para[FG_IC_MASTER]->volt_para_size;

	if ((unsigned int)proc_data->cur_adp_index >= MCA_QUICK_CHG_ADP_CAP_MAX)
		return 0;
	adp_min_volt = proc_data->adp_info[proc_data->cur_adp_index]
			       .cap_info.min_voltage;

	mca_log_info(
		"volt_para_size: %d, cur_stage:%d, vbat: %d, adp_min_volt: %d\n",
		volt_para_size, cur_stage, vbat, adp_min_volt);

	if (info->last_stage_flag || cur_stage >= 2 * volt_para_size - 2) {
		info->last_stage_flag = true;
		select_mode = info->cp_default_work_mode;
		mca_log_info("last charging stage, use default mode: %d\n",
			     select_mode);
	} else {
		fcc = mca_get_cpmode_unrelated_fcc(info);
		select_mode = mca_select_cp_work_mode_by_current(info, fcc);
		if (select_mode > info->cp_default_work_mode) {
			mca_log_info(
				"selected mode higher than default mode, use default mode\n");
			select_mode = info->cp_default_work_mode;
		}
		mca_log_info(
			"mode_unrelated_fcc: %d, current mode: %d, select mode: %d\n",
			fcc, info->cur_cp_work_mode, select_mode);

		if (info->no_div1_flag && vbat > adp_min_volt)
			info->no_div1_flag = false;
		if (select_mode == 0 && info->no_div1_flag) {
			mca_log_info("vbat too low, won't use mode div1\n");
			if (info->cur_cp_work_mode)
				return 0;
			select_mode = info->cp_default_work_mode;
		}
	}

	if (select_mode < 0 || select_mode >= CHG_MODE_MAX ||
	    !(info->cur_support_mode & BIT(select_mode))) {
		mca_log_err("cp mode selected result abnormal!\n");
		return -EINVAL;
	}
	if (select_mode == info->cur_cp_work_mode)
		return 0;

	ret = mca_quick_charge_stop_charging(info);
	if (ret)
		return ret;
	proc_data->work_mode = BIT(select_mode);
	mca_quick_charge_update_work_mode_para(info);
	ret = mca_quick_charge_select_cp(info);
	if (ret)
		return ret;
	proc_data->ffc_flag = ffc_flag;
	info->pd_switch_to_pmic = false;
	ret = mca_quick_charge_open_selected(info);
	if (ret)
		return ret;
	ret = strategy_class_fg_set_fastcharge(ffc_flag);
	if (ret)
		return ret;
	ret = mca_quick_charge_select_volt_para(info);
	if (ret)
		return ret;
	ret = mca_quick_charge_select_stage(info);
	if (ret)
		return ret;
	proc_data->charge_flag = MCA_QUICK_CHG_STS_CHARGING;

	info->pd_switch_to_pmic = false;
	info->boost_done = false;
	if (info->vfc_para.support_cp_vfc)
		schedule_delayed_work(
			&info->vfc_work,
			msecs_to_jiffies(MCA_QUICK_CHG_VFC_INTERVAL));
	info->cur_cp_work_mode = select_mode;
	return 0;
}

static int mca_quick_charge_change_path(struct mca_quick_charge_info *info)
{
	if (info->cp_type != MCA_CP_TYPE_PARALLEL || info->is_platform_qc)
		return 0;
	if (info->proc_data.cur_work_cp == MCA_QUICK_CHG_CP_DUAL)
		return mca_quick_charge_try2_single_path(info);
	return mca_quick_charge_try2_multi_path(info);
}

static void mca_quick_charge_pps_ptf_work_locked(struct work_struct *work)
{
	struct mca_quick_charge_info *info = container_of(
		work, struct mca_quick_charge_info, pps_ptf_work.work);

	int ptf, ret;

	if ((info->proc_data.adp_type == XM_CHARGER_TYPE_PD_VERIFY &&
	     info->is_eu_model) ||
	    info->fake_pps_ptf) {
		ret = protocol_class_get_adapter_pps_ptf(
			info->proc_data.cur_protocol, &ptf);
		if (ret) {
			mca_quick_charge_stop_charging(info);
			return;
		}
		WRITE_ONCE(info->pps_ptf, ptf);
		if (ptf) {
			info->runtime.pps_ptf_work_check_mum = 0;
		} else {
			WRITE_ONCE(info->pps_ptf, info->fake_pps_ptf);
			info->runtime.pps_ptf_work_check_mum++;
			mca_log_info("pps_ptf: %d, check_num: %d\n",
				     READ_ONCE(info->pps_ptf),
				     info->runtime.pps_ptf_work_check_mum);
			if (info->runtime.pps_ptf_work_check_mum >= 5) {
				mca_log_info(
					"this pps charger not support to get ptf, stop get action\n");
				info->runtime.pps_ptf_work_check_mum = 0;
				return;
			}
		}

		schedule_delayed_work(
			&info->pps_ptf_work,
			msecs_to_jiffies(MCA_QUICK_CHG_PPS_PTF_INTERVAL));
	} else {
		info->runtime.pps_ptf_work_check_mum = 0;
	}
}

static void mca_quick_charge_pps_ptf_work(struct work_struct *work)
{
	struct mca_quick_charge_info *info = container_of(
		work, struct mca_quick_charge_info, pps_ptf_work.work);

	mutex_lock(&info->data_lock);
	if (info->ready && !info->stopping)
		mca_quick_charge_pps_ptf_work_locked(work);
	mutex_unlock(&info->data_lock);
}

static void mca_quick_charge_ibus_queue_push(struct mca_quick_charge_info *info,
					     int ibus)
{
	if (!info)
		return;

	info->proc_data.ibus_queue.sum -=
		info->proc_data.ibus_queue
			.data[info->proc_data.ibus_queue.index];
	info->proc_data.ibus_queue.data[info->proc_data.ibus_queue.index] =
		ibus;
	info->proc_data.ibus_queue.sum += ibus;
	info->proc_data.ibus_queue.index =
		(info->proc_data.ibus_queue.index + 1) %
		MCA_QUICK_CHG_IBUS_QUENE_SIZE;
	info->proc_data.ibus_queue.count =
		min(info->proc_data.ibus_queue.count + 1,
		    MCA_QUICK_CHG_IBUS_QUENE_SIZE);

	info->proc_data.ibus_queue.avg = info->proc_data.ibus_queue.sum /
					 info->proc_data.ibus_queue.count;
	mca_log_info("push ibus: %d, index: %d, count: %d, sum: %d, avg: %d",
		     ibus, info->proc_data.ibus_queue.index,
		     info->proc_data.ibus_queue.count,
		     info->proc_data.ibus_queue.sum,
		     info->proc_data.ibus_queue.avg);
}

static void mca_quick_charge_monitor_work_locked(struct work_struct *work)
{
	struct mca_quick_charge_info *info = container_of(
		work, struct mca_quick_charge_info, monitor_work.work);
	int ret;
	bool need_goto_taper = false;

	if (!READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return;
	if (info->stop_pending || mca_quick_charge_blocked(info))
		goto out;
	if (info->proc_data.charge_flag != MCA_QUICK_CHG_STS_CHARGING) {
		mca_quick_charge_pre_charge_check(info);
		return;
	}

	if (strategy_class_fg_is_chip_ok() <= 0) {
		mca_log_info("fg i2c error, exit quick charging\n");
		goto out;
	}

	ret = mca_quick_charge_select_volt_para(info);
	if (ret) {
		mca_log_info("monitor temp out of range\n");
		goto out;
	}

	ret = mca_quick_charge_select_stage(info);
	if (ret)
		goto out;

	if (info->vfc_para.support_cp_vfc)
		mca_quick_charge_ibus_queue_push(info, info->proc_data.ibus);

	ret = mca_quick_charge_judge_thermal_vote(info, false);
	if (ret)
		goto out;

	if (info->is_platform_qc) {
		ret = mca_qc_quick_charge_is_charge_abnormal(info);
		need_goto_taper = mca_qc_check_if_goto_taper(info);
	} else {
		ret = mca_quick_charge_is_charge_abnormal(info);
		need_goto_taper = mca_check_if_goto_hw_taper(info);
	}
	if (ret || need_goto_taper)
		goto out;

	/* The providers own the acknowledged-mode cache. Retry this request on
	 * each normal entry instead of remembering a failed or another instance's
	 * request here; unchanged acknowledged modes do not issue another write.
	 */
	ret = strategy_class_fg_set_fastcharge(info->proc_data.ffc_flag);
	if (ret) {
		info->proc_data.total_err++;
		mca_log_err("set gauge fastcharge failed: %d\n", ret);
		goto out;
	}

	ret = mca_quick_charge_check_charge_done(info);
	if (ret)
		goto out;
	if (info->proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGE_DONE) {
		mca_log_info("monitor qc charge done\n");
		goto out;
	}
	ret = mca_quick_charge_change_path(info);
	if (ret)
		goto out;
	ret = mca_check_cp_work_mode(info);
	if (ret)
		goto out;

	if (info->is_platform_qc)
		ret = mca_qc_quick_charge_regulation(info);
	else
		ret = mca_quick_charge_regulation(info);

	if (ret) {
		info->proc_data.total_err++;
		mca_log_info("regulation total_err: %d, ret: %d\n",
			     info->proc_data.total_err, ret);
		goto out;
	}
	if (info->proc_data.stop_charging) {
		mca_log_info("monitor stop charging\n");
		goto out;
	}

	schedule_delayed_work(&info->monitor_work,
			      msecs_to_jiffies(MCA_QUICK_CHG_FAST_INTERVAL));
	return;
out:
	mca_quick_charge_stop_charging(info);
}

static void mca_quick_charge_monitor_work(struct work_struct *work)
{
	struct mca_quick_charge_info *info = container_of(
		work, struct mca_quick_charge_info, monitor_work.work);

	mutex_lock(&info->data_lock);
	if (info->ready && !info->stopping)
		mca_quick_charge_monitor_work_locked(work);
	mutex_unlock(&info->data_lock);
}

static void mca_quick_charge_vfc_work_locked(struct work_struct *work)
{
	struct mca_quick_charge_info *info =
		container_of(work, struct mca_quick_charge_info, vfc_work.work);
	int fsw_target, ret;

	if (mca_quick_charge_blocked(info) || info->stop_pending ||
	    info->proc_data.charge_flag != MCA_QUICK_CHG_STS_CHARGING ||
	    !info->vfc_para.support_cp_vfc)
		return;

	ret = strategy_quickchg_map_ibus_to_fsw(info, &fsw_target);
	if (!ret)
		ret = strategy_quickchg_update_cp_fsw(info, fsw_target);
	if (ret) {
		mca_quick_charge_stop_charging(info);
		return;
	}

	schedule_delayed_work(&info->vfc_work,
			      msecs_to_jiffies(MCA_QUICK_CHG_VFC_INTERVAL));
}

static void mca_quick_charge_vfc_work(struct work_struct *work)
{
	struct mca_quick_charge_info *info =
		container_of(work, struct mca_quick_charge_info, vfc_work.work);

	mutex_lock(&info->data_lock);
	if (info->ready && !info->stopping)
		mca_quick_charge_vfc_work_locked(work);
	mutex_unlock(&info->data_lock);
}

static int
mca_quick_charge_force_stop_charging(struct mca_quick_charge_info *info)
{
	cancel_delayed_work(&info->monitor_work);
	return mca_quick_charge_stop_charging(info);
}

static int mca_quick_charge_exit_charging(struct mca_quick_charge_info *info)
{
	int ret;

	mca_eu_pps_anti_disconnection_strategy(info);
	mca_log_err("exit quick charge\n");
	ret = mca_quick_charge_force_stop_charging(info);
	if (ret)
		return ret;
	memset(&info->proc_data, 0, sizeof(info->proc_data));
	return 0;
}

static void mca_quick_charge_apply_type(struct mca_quick_charge_info *info)
{
	int type = info->requested_type;

	info->proc_data.adp_type = type;
	info->init_volt_para = true;
	info->parall_init_volt_para = true;
	info->is_platform_qc = type == XM_CHARGER_TYPE_HVDCP3_B ||
			       type == XM_CHARGER_TYPE_HVDCP3P5;
	info->proc_data.cur_protocol = info->is_platform_qc ?
					       ADAPTER_PROTOCOL_QC :
					       ADAPTER_PROTOCOL_PPS;
	info->type_update_pending = false;
	cancel_delayed_work(&info->pps_ptf_work);
	if ((type == XM_CHARGER_TYPE_PPS ||
	     type == XM_CHARGER_TYPE_PD_VERIFY) &&
	    (info->fake_pps_ptf || info->is_eu_model))
		schedule_delayed_work(
			&info->pps_ptf_work,
			msecs_to_jiffies(MCA_QUICK_CHG_PPS_PTF_INTERVAL));
}

static int mca_quick_charge_process_event_locked(int event, int value,
						 void *data)
{
	struct mca_quick_charge_info *info = data;
	int ret = 0;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	mca_log_info("event: %d, value: %d\n", event, value);
	switch (event) {
	case MCA_EVENT_MASTER_BATT_CLOSE:
		mca_log_err("master batt close event %d\n", value);
		info->base_close_curr = value *
					MCA_QUICK_CHG_BASE_CLOSE_CURR_NUM /
					MCA_QUICK_CHG_BASE_CLOSE_CURR_DEN;
		info->master_batt_close = true;
		break;
	case MCA_EVENT_FCC_TOO_LOW: {
		int update_ret;

		mca_log_info("fcc too low event, update normal volt para\n");
		info->force_normal_volt_para = true;
		update_ret = mca_quick_charge_can_tbat_do_charge(FG_IC_MASTER,
								 info, true);
		if (info->support_base_flip) {
			info->parall_force_normal_volt_para[FG_IC_SLAVE] = true;
			info->parall_force_normal_volt_para[FG_IC_MASTER] =
				true;
			update_ret = mca_quick_charge_parallel_judge_temp(info);
		}
		if (update_ret)
			mca_log_info("temp range invalid, update fail!\n");
		break;
	}
	case MCA_EVENT_USB_CONNECT:
		WRITE_ONCE(info->abort_requested, false);
		info->online = 1;
		update_batt_para(info);
		break;
	case MCA_EVENT_USB_DISCONNECT:
		info->online = 0;
		info->detach_pending = true;
		return mca_quick_charge_exit_charging(info);
	case MCA_EVENT_BATT_AUTH_PASS:
		info->batt_auth = 1;
		break;
	case MCA_EVENT_CHARGE_TYPE_CHANGE:
		info->requested_type = value;
		info->type_update_pending = true;
		if (value != info->proc_data.adp_type &&
		    (info->stop_pending ||
		     info->proc_data.charge_flag ==
			     MCA_QUICK_CHG_STS_CHARGING)) {
			ret = mca_quick_charge_force_stop_charging(info);
			if (ret)
				return ret;
		}
		mca_quick_charge_apply_type(info);
		break;
	case MCA_EVENT_CHARGE_CAP_CHANGE:
		info->proc_data.type_chg = 1;
		ret = mca_quick_charge_force_stop_charging(info);
		info->proc_data.type_chg = 0;
		break;
	case MCA_EVENT_BATTERY_DTPT:
		info->dtpt_status = value;
		break;
	case MCA_EVENT_CHARGE_ABNORMAL:
		ret = mca_quick_charge_force_stop_charging(info);
		break;
	case MCA_EVENT_CHARGE_ACTION:
		mca_quick_charge_pre_charge_check(info);
		break;
	case MCA_EVENT_IBAT_OCP_CHANGE:
		if (value == 0x03)
			info->proc_data.sw_ocp_curr =
				min(OCP_THRESHOLD_MAINT, OCP_THRESHOLD_FLIP) /
				1000;
		else if (value == 0x02)
			info->proc_data.sw_ocp_curr =
				OCP_THRESHOLD_MAINT / 1000;
		else if (value == 0x01)
			info->proc_data.sw_ocp_curr = OCP_THRESHOLD_FLIP / 1000;
		else
			info->proc_data.sw_ocp_curr = 0;
		mca_log_info("sw_ocp_curr: %d", info->proc_data.sw_ocp_curr);
		break;
	case MCA_EVENT_IS_EU_MODEL:
		mca_log_err("set is_eu_model %d\n", value);
		info->is_eu_model = value;
		break;
	default:
		break;
	}

	return ret;
}

static int mca_quick_charge_protection_event(struct mca_quick_charge_info *info,
					     int event, int value,
					     bool *handled)
{
	*handled = true;
	switch (event) {
	case MCA_EVENT_CONN_ANTIBURN_CHANGE:
		WRITE_ONCE(info->trigger_antr_burn, value);
		return mca_vote(info->chg_disable_voter, "antiburn", true,
				value);
	case MCA_EVENT_SINK_PWR_SUSPEND_CHANGE:
		return mca_vote(info->chg_disable_voter, "bSinkPowerSuspend",
				true, value);
	case MCA_EVENT_BATT_BTB_CHANGE:
		return mca_vote(info->chg_disable_voter, "batt_miss", true,
				value);
	case MCA_EVENT_WIRELESS_REVCHG:
		return mca_vote(info->chg_disable_voter, "wireless_revchg",
				true, value);
	case MCA_EVENT_CSD_SEND_PULSE:
		return mca_vote(info->chg_disable_voter, "csd_pulse", true,
				value);
	case MCA_EVENT_LPD_STATUS_CHANGE:
		return mca_vote(info->chg_en_voter, "lpd", !!value, 0);
	case MCA_EVENT_CC_SHORT_VBUS:
		return mca_vote(info->chg_en_voter, "cc_short_vbus", !!value,
				0);
	case MCA_EVENT_VBAT_OVP_CHANGE:
		return mca_vote(info->chg_en_voter, "vbat_ovp", !!value, 0);
	case MCA_EVENT_CP_CBOOT_FAIL:
		return mca_vote(info->chg_en_voter, "cp_cboot_short", !!value,
				0);
	case MCA_EVENT_PLATE_SHOCK:
		return mca_vote(info->chg_en_voter, "plate_shock", !!value, 0);
	case MCA_EVENT_PPS_PTF:
		WRITE_ONCE(info->pps_ptf, value);
		return mca_vote(
			info->chg_en_voter, "ptf",
			value == USBPD_QUICK_DPM_PORT_PPS_PTF_NOT_OVERTEMP, 0);
	default:
		*handled = false;
		return 0;
	}
}

static int mca_quick_charge_process_event(int event, int value, void *data)
{
	struct mca_quick_charge_info *info = data;
	int ret;
	bool handled;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -ENODEV;
	/* Abort an in-progress voltage ramp before waiting for the state lock. */
	if (event == MCA_EVENT_USB_DISCONNECT)
		WRITE_ONCE(info->abort_requested, true);
	ret = mca_quick_charge_protection_event(info, event, value, &handled);
	if (handled)
		return ret;
	mutex_lock(&info->data_lock);
	if (!info->ready || info->stopping)
		ret = -ENODEV;
	else
		ret = mca_quick_charge_process_event_locked(event, value, info);
	mutex_unlock(&info->data_lock);
	return ret;
}

static int mca_quick_charge_get_status_locked(int status, void *value,
					      void *data)
{
	struct mca_quick_charge_info *info =
		(struct mca_quick_charge_info *)data;
	int *cur_val = (int *)value;
	int last_volt_stage = -1;

	if (!value || !info || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -1;

	switch (status) {
	case STRATEGY_STATUS_TYPE_QC_CHARGE_STS:
		*cur_val = info->proc_data.charge_flag;
		break;
	case STRATEGY_STATUS_TYPE_QC_TYPE:
		*cur_val = info->proc_data.quick_charge_type;
		break;
	case STRATEGY_STATUS_TYPE_POWER_MAX:
		*cur_val = info->proc_data.ui_power / 1000;
		break;
	case STRATEGY_STATUS_TYPE_ENABLE:
		if (READ_ONCE(info->force_stop))
			*cur_val = 0;
		else
			*cur_val =
				(READ_ONCE(info->sysfs_data.chg_enable) << 9) |
				(info->sysfs_data.mode_enable[0] << 8) |
				(info->sysfs_data.cp_path_enable[0][0] << 7) |
				(info->sysfs_data.cp_path_enable[0][1] << 6) |
				(info->sysfs_data.mode_enable[1] << 5) |
				(info->sysfs_data.cp_path_enable[1][0] << 4) |
				(info->sysfs_data.cp_path_enable[1][1] << 3) |
				(info->sysfs_data.mode_enable[2] << 2) |
				(info->sysfs_data.cp_path_enable[2][0] << 1) |
				(info->sysfs_data.cp_path_enable[2][0] << 0);
		break;
	case STRATEGY_STATUS_TYPE_MODE:
		*cur_val = info->proc_data.cur_cp_mode;
		break;
	case STRATEGY_STATUS_TYPE_VBUS:
		*cur_val = info->proc_data.vbus;
		break;
	case STRATEGY_STATUS_TYPE_IBUS:
		*cur_val = info->proc_data.ibus;
		break;
	case STRATEGY_STATUS_TYPE_JEITA_FFC_ITERM:
		if (!info->proc_data.cur_volt_para[FG_IC_MASTER] ||
		    !info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para)
			return -ENODATA;
		last_volt_stage = info->proc_data.cur_volt_para[FG_IC_MASTER]
					  ->volt_para_size -
				  1;
		if (last_volt_stage == -1) {
			*cur_val = 1000;
			break;
		}
		*cur_val = info->proc_data.cur_volt_para[FG_IC_MASTER]
				   ->volt_para[last_volt_stage]
				   .current_min;
		break;
	case STRATEGY_STATUS_TYPE_QC_IBAT_MAX:
		*cur_val = info->proc_data.cur_max_ibat;
		break;
	case STRATEGY_STATUS_TYPE_QC_TERM_CURR:
		if (!info->proc_data.cur_volt_para[FG_IC_MASTER] ||
		    !info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para)
			return -ENODATA;
		last_volt_stage = info->proc_data.cur_volt_para[FG_IC_MASTER]
					  ->volt_para_size -
				  1;
		if (last_volt_stage == -1) {
			*cur_val = MCA_QUICK_CHG_TERM_CURR_DEFAULT;
			break;
		}
		*cur_val = info->proc_data.cur_volt_para[FG_IC_MASTER]
				   ->volt_para[last_volt_stage]
				   .current_min;
		break;
	case STRATEGY_STATUS_TYPE_QC_TERM_VOLT:
		if (!info->proc_data.cur_volt_para[FG_IC_MASTER] ||
		    !info->proc_data.cur_volt_para[FG_IC_MASTER]->volt_para)
			return -ENODATA;
		last_volt_stage = info->proc_data.cur_volt_para[FG_IC_MASTER]
					  ->volt_para_size -
				  1;
		if (last_volt_stage == -1) {
			*cur_val = MCA_QUICK_CHG_TERM_VOLT_DEFAULT;
			break;
		}
		*cur_val = info->proc_data.cur_volt_para[FG_IC_MASTER]
				   ->volt_para[last_volt_stage]
				   .voltage -
			   READ_ONCE(info->smartchg_data.delta_fv) -
			   info->fv_hys_delta_mv;
		break;
	case STRATEGY_STATUS_TYPE_QC_TAPER_DONE_NO_RETRY:
		*cur_val = info->taper_done_no_retry;
		break;
	case STRATEGY_STATUS_TYPE_QC_MAX_POWER:
		*cur_val = info->max_power;
		break;
	default:
		return -1;
	}

	return 0;
}

static int mca_quick_charge_get_status(int status, void *value, void *data)
{
	struct mca_quick_charge_info *info = data;
	int ret;

	if (!info || !value)
		return -EINVAL;
	if (!mutex_trylock(&info->data_lock))
		return -EAGAIN;
	ret = mca_quick_charge_get_status_locked(status, value, info);
	mutex_unlock(&info->data_lock);
	return ret;
}

static int mca_quick_charge_parse_volt_para(
	struct device_node *node, const char *name,
	struct mca_quick_charge_volt_para_info *volt_info)
{
	struct mca_quick_charge_volt_para *volt_para;
	int array_len, row, col, i, size;
	const char *tmp_string = NULL;

	if (strcmp(name, "null") == 0) {
		mca_log_info("no need parse volt para\n");
		return 0;
	}
	array_len = mca_parse_dts_count_strings(node, name, VOLT_PARA_MAX_GROUP,
						MCA_QUICK_CHG_VOLT_PARA_MAX);
	if (array_len < 0) {
		mca_log_err("parse %s failed\n", name);
		return -1;
	}

	size = array_len / MCA_QUICK_CHG_VOLT_PARA_MAX;
	volt_para = kcalloc(size,
				       sizeof(*volt_para), GFP_KERNEL);
	if (!volt_para) {
		mca_log_err("volt para no mem\n");
		return -ENOMEM;
	}
	for (i = 0; i < array_len; i++) {
		if (mca_parse_dts_string_index(node, name, i, &tmp_string))
			goto error;

		row = i / MCA_QUICK_CHG_VOLT_PARA_MAX;
		col = i % MCA_QUICK_CHG_VOLT_PARA_MAX;

		switch (col) {
		case MCA_QUICK_CHG_VOLTAGE:
			if (kstrtoint(tmp_string, 10, &volt_para[row].voltage))
				goto error;
			break;
		case MCA_QUICK_CHG_CURRENT_MAX:
			if (kstrtoint(tmp_string, 10,
				      &volt_para[row].current_max))
				goto error;
			break;
		case MCA_QUICK_CHG_CURRENT_MIN:
			if (kstrtoint(tmp_string, 10,
				      &volt_para[row].current_min))
				goto error;
			break;
		default:
			break;
		}
	}
	for (i = 0; i < size; i++)
		mca_log_info("volt_para %d %d %d\n", volt_para[i].voltage,
			     volt_para[i].current_max,
			     volt_para[i].current_min);
	volt_info->volt_para_size = size;
	volt_info->volt_para = volt_para;
	return 0;
error:
	kfree(volt_para);
	volt_para = NULL;
	return -1;
}

static int mca_quick_charge_parse_stage_para(
	struct device_node *node, const char *name,
	struct mca_quick_charge_volt_para_info *volt_info)
{
	int *stage_para;
	int ret;

	if (strcmp(name, "null") == 0) {
		mca_log_info("no need parse stage para\n");
		return 0;
	}
	if (!volt_info->volt_para || volt_info->volt_para_size <= 0)
		return -EINVAL;

	stage_para = kcalloc(volt_info->volt_para_size * 2,
			     sizeof(*stage_para), GFP_KERNEL);
	if (!stage_para)
		return -ENOMEM;

	ret = mca_parse_dts_u32_array(node, name, stage_para,
				    volt_info->volt_para_size * 2);
	if (ret) {
		kfree(stage_para);
		return ret;
	}
	volt_info->stage_para = stage_para;
	return 0;
}

#define BATT_PARA_CC_NAME_LEN 50
#define BATT_PARA_CC_TEMP_23 23
#define BATT_PARA_CC_TEMP_30 30
#define BATT_PARA_CC_TEMP_40 40

static int mca_quick_charge_parse_temp_para(struct device_node *node,
					    int batt_role, const char *name,
					    struct mca_quick_charge_info *info,
					    int mode)
{
	struct mca_quick_charge_batt_para_info *batt_para_info =
		&(info->batt_para[batt_role]);
	int array_len, row, col, i, ret, temp_para_size;
	int para_cols = MCA_QUICK_CHG_TEMP_PARA_MAX;
	const char *tmp_string = NULL;
	struct mca_quick_charge_temp_para_info *temp_info = NULL;

	/* Legacy tables omit the normal/FFC FV columns, not the stage names.
	 * Keep the same row limit and parse their voltage and stage tables.
	 */
	array_len = mca_parse_dts_count_strings(node, name, TEMP_PARA_MAX_GROUP,
						para_cols);
	if (array_len == -EINVAL) {
		para_cols = MCA_QUICK_CHG_TEMP_PARA_MAX - 2;
		array_len = mca_parse_dts_count_strings(node, name,
						TEMP_PARA_MAX_GROUP, para_cols);
	}
	if (array_len < 0) {
		mca_quick_charge_diag_note(info, "temp_count", array_len);
		mca_log_err("parse %s failed\n", name);
		return -1;
	}
	if (mode == 0)
		batt_para_info = &(info->batt_para[batt_role]);
	else
		batt_para_info = &(info->base_flip_para[batt_role]);

	temp_para_size = array_len / para_cols;
	temp_info = kcalloc(temp_para_size,
					    sizeof(*temp_info), GFP_KERNEL);
	if (!temp_info) {
		mca_quick_charge_diag_note(info, "temp_allocate", -ENOMEM);
		mca_log_err("temp para no mem\n");
		return -ENOMEM;
	}
	for (i = 0; i < array_len; i++) {
		ret = mca_parse_dts_string_index(node, name, i, &tmp_string);
		if (ret) {
			mca_quick_charge_diag_note(info, "temp_string", ret);
			goto error;
		}

		row = i / para_cols;
		col = i % para_cols;
		if (para_cols != MCA_QUICK_CHG_TEMP_PARA_MAX &&
		    col >= MCA_QUICK_CHG_TEMP_NROMAL_FV)
			col += 2;
		switch (col) {
		case MCA_QUICK_CHG_TEMP_LOW:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row].temp_para.temp_low);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_TEMP_HIGH:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row].temp_para.temp_high);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_LOW_TEMP_HYS:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row]
					       .temp_para.low_temp_hysteresis);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_HIGH_TEMP_HYS:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row]
					       .temp_para.high_temp_hysteresis);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_TEMP_MAX_CURRENT:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row].temp_para.max_current);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_TEMP_NROMAL_FV:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row].temp_para.normal_max_fv);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_TEMP_FFC_FV:
			ret = kstrtoint(tmp_string, 10,
				      &temp_info[row].temp_para.ffc_max_fv);
			if (ret) {
				mca_quick_charge_diag_note(info, "temp_integer", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_VOLT_PARA_NAME:
			ret = mca_quick_charge_parse_volt_para(
				    node, tmp_string,
				    &temp_info[row].volt_info);
			if (ret) {
				mca_quick_charge_diag_note(info, "voltage_table", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_VOLT_FFC_PARA_NAME: {
			const char *ffc_name = tmp_string;
			struct device_node *ffc_node = node;
			struct device_node *cc_node;
			char cc_name[BATT_PARA_CC_NAME_LEN] = { 0 };
			if (info->support_base_flip &&
			    (temp_info[row].temp_para.temp_low ==
				     BATT_PARA_CC_TEMP_23 ||
			     temp_info[row].temp_para.temp_low ==
				     BATT_PARA_CC_TEMP_30 ||
			     temp_info[row].temp_para.temp_low ==
				     BATT_PARA_CC_TEMP_40)) {
				snprintf(cc_name, sizeof(cc_name), "%s_cc%d",
					 batt_role == FG_IC_MASTER ?
						 "base_ffc_volt_para" :
						 "flip_ffc_volt_para",
					 info->batt_para_cc_thr[batt_role]);
				mca_log_err("base/flip FFC cc cv para:%s\n",
					    cc_name);
				cc_node = of_find_node_by_name(
					NULL, "mca_parallel_cyclecount_para");
				if (cc_node) {
					ffc_name = cc_name;
					ffc_node = cc_node;
				}
			}
			ret = mca_quick_charge_parse_volt_para(
				    ffc_node, ffc_name,
				    &temp_info[row].volt_ffc_info);
			if (ret) {
				mca_quick_charge_diag_note(info, "ffc_voltage_table", ret);
				goto error;
			}
			break;
		}
		case MCA_QUICK_CHG_STAGE_PARA_NAME:
			ret = mca_quick_charge_parse_stage_para(
				node, tmp_string, &temp_info[row].volt_info);
			if (ret) {
				mca_quick_charge_diag_note(info, "stage_table", ret);
				goto error;
			}
			break;
		case MCA_QUICK_CHG_FFC_STAGE_PARA_NAME:
			ret = mca_quick_charge_parse_stage_para(
				node, tmp_string,
				&temp_info[row].volt_ffc_info);
			if (ret) {
				mca_quick_charge_diag_note(info, "ffc_stage_table", ret);
				goto error;
			}
			break;
		default:
			break;
		}
	}
	if (para_cols != MCA_QUICK_CHG_TEMP_PARA_MAX) {
		/* The final voltage stage is the legacy table's terminal FV.
		 * A null table keeps FV zero and is never selected by the policy.
		 */
		for (i = 0; i < temp_para_size; i++) {
			struct mca_quick_charge_volt_para_info *normal =
				&temp_info[i].volt_info;
			struct mca_quick_charge_volt_para_info *ffc =
				&temp_info[i].volt_ffc_info;

			if (normal->volt_para_size)
				temp_info[i].temp_para.normal_max_fv =
					normal->volt_para[normal->volt_para_size - 1].voltage;
			if (ffc->volt_para_size)
				temp_info[i].temp_para.ffc_max_fv =
					ffc->volt_para[ffc->volt_para_size - 1].voltage;
		}
	}
	for (i = 0; i < temp_para_size; i++)
		mca_log_info("temp_para %d %d %d %d %d %d %d %d %d\n",
			     temp_info[i].temp_para.temp_low,
			     temp_info[i].temp_para.temp_high,
			     temp_info[i].temp_para.low_temp_hysteresis,
			     temp_info[i].temp_para.high_temp_hysteresis,
			     temp_info[i].temp_para.max_current,
			     temp_info[i].temp_para.normal_max_fv,
			     temp_info[i].temp_para.ffc_max_fv,
			     temp_info[i].volt_info.volt_para_size,
			     temp_info[i].volt_ffc_info.volt_para_size);
	/* Publish only a complete table. A failed update leaves the previous
	 * table untouched; runtime ownership of that table is unchanged.
	 */
	batt_para_info->temp_para_size = temp_para_size;
	batt_para_info->temp_info = temp_info;
	return 0;
error:
	for (i = 0; i < temp_para_size; i++) {
		kfree(temp_info[i].volt_info.stage_para);
		kfree(temp_info[i].volt_info.volt_para);
		kfree(temp_info[i].volt_ffc_info.stage_para);
		kfree(temp_info[i].volt_ffc_info.volt_para);
	}
	kfree(temp_info);
	return -1;
}

static const char *mca_quick_charge_check_model_name(const char *cell_name)
{
	const char *dev_name = NULL;

	(void)platform_fg_ops_get_device_name(FG_IC_MASTER, &dev_name);
	if (!dev_name) {
		mca_log_err("get device name  fail\n");
		return cell_name;
	}
	mca_log_err("device name: %s, name: %s\n", dev_name, cell_name);

	if (!strcmp(cell_name, "atl") &&
	    (!strcmp(dev_name, "3XM31") || !strcmp(dev_name, "2@BP"))) {
		mca_log_info("project O9 matched XM22@BP, adjust cell_name\n");
		cell_name = "atl2";
	}

	return cell_name;
}

static int mca_quick_charge_parse_batt_info(struct mca_quick_charge_info *info,
					    int mode)
{
	struct device_node *node = info->dev->of_node;
	int array_len, col, i, ret;
	struct device_node *global_node = NULL;
	int batt_role = 0;
	const char *tmp_string = NULL;
	const char *main_cell_name = NULL;
	const char *slave_cell_name = NULL;
	const struct mca_hwid *hwid = mca_get_hwid_info();
	const char * const battpara[] = { "batt_para", "base_flip_para" };

	mode = !!mode;

	mca_quick_charge_diag_context(info, hwid ? hwid->country_version : -1,
			hwid && info->has_gbl_batt_para &&
			hwid->country_version != CountryCN, mode);
	if (hwid && info->has_gbl_batt_para &&
	    hwid->country_version != CountryCN) {
		global_node = of_find_node_by_name(NULL,
				"mca_quick_charge_batt_para_gbl");
		node = global_node;
	}

	if (!node) {
		mca_quick_charge_diag_note(info, "battery_node", -ENOENT);
		mca_log_err("node in null\n");
		ret = -ENOENT;
		goto out;
	}

	array_len = mca_parse_dts_count_strings(node, battpara[mode],
						BATT_PARA_MAX_GROUP,
						MCA_QUICK_CHG_BATT_PARA_MAX);
	if (array_len <= 0 || array_len % MCA_QUICK_CHG_BATT_PARA_MAX ||
	    array_len > BATT_PARA_MAX_GROUP * MCA_QUICK_CHG_BATT_PARA_MAX) {
		mca_quick_charge_diag_note(info, "battery_count", array_len);
		mca_log_err("parse batt_para failed\n");
		ret = array_len < 0 ? array_len : -EINVAL;
		goto out;
	}

	ret = platform_fg_ops_get_batt_cell_info(FG_IC_MASTER, &main_cell_name);
	mca_quick_charge_diag_cell(info, main_cell_name);
	if (ret || !main_cell_name) {
		mca_quick_charge_diag_note(info, "main_cell", ret ? ret : -ENOENT);
		mca_log_err("get main cell name fail\n");
		if (!ret || ret == -ENODEV ||
		    (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) &&
		     (ret == -EAGAIN || ret == -ETIMEDOUT)))
			ret = -EPROBE_DEFER;
		goto out;
	}
	main_cell_name = mca_quick_charge_check_model_name(main_cell_name);
	mca_quick_charge_diag_cell(info, main_cell_name);
	if (info->batt_type > MCA_BATTERY_TYPE_SINGLE_NUM_MAX) {
		ret = platform_fg_ops_get_batt_cell_info(FG_IC_SLAVE,
						       &slave_cell_name);
		if (ret || !slave_cell_name) {
			mca_quick_charge_diag_note(info, "slave_cell", ret ? ret : -ENOENT);
			mca_log_err("get slave cell name fail\n");
			ret = !ret || ret == -ENODEV ? -EPROBE_DEFER : ret;
			goto out;
		}
		mca_log_info("slave_cell_name %s\n", slave_cell_name);
	}
	for (i = 0; i < array_len; i++) {
		ret = mca_parse_dts_string_index(node, battpara[mode], i,
					       &tmp_string);
		if (ret) {
			mca_quick_charge_diag_note(info, "battery_string", ret);
			goto out;
		}

		col = i % MCA_QUICK_CHG_BATT_PARA_MAX;
		switch (col) {
		case MCA_QUICK_CHG_BATT_ROLE:
			ret = kstrtoint(tmp_string, 10, &batt_role);
			if (ret || batt_role < FG_IC_MASTER) {
				if (!ret)
					ret = -EINVAL;
				mca_quick_charge_diag_note(info, "battery_role", ret);
				goto out;
			}
			if (batt_role > FG_IC_SLAVE)
				i += 2;
			break;
		case MCA_QUICK_CHG_BATT_ID:
			/* find same batt info */
			if ((batt_role == FG_IC_MASTER && main_cell_name &&
			     strcmp(tmp_string, main_cell_name)) ||
			    (batt_role == FG_IC_SLAVE && slave_cell_name &&
			     strcmp(tmp_string, slave_cell_name))) {
				mca_log_info("can not match cell name\n");
				i++;
			}
			break;
		case MCA_QUICK_CHG_TEMP_PARA_NAME:
			mca_quick_charge_diag_table(info, tmp_string);
			ret = mca_quick_charge_parse_temp_para(
				node, batt_role, tmp_string, info, mode);
			if (ret)
				goto out;
			break;
		default:
			break;
		}
	}

	if (!(mode ? info->base_flip_para[FG_IC_MASTER].temp_info :
		     info->batt_para[FG_IC_MASTER].temp_info)) {
		mca_quick_charge_diag_note(info, "battery_table_match", -ENOENT);
		mca_log_err("parse master batt para failed\n");
		ret = -ENOENT;
		goto out;
	}
	ret = 0;
out:
	of_node_put(global_node);
	return ret;
}

static const int batt_para_cc_thr_list[] = { 0, 50, 100, 150, 300, 800 };

static void update_batt_para(struct mca_quick_charge_info *info)
{
	int cc[FG_SITE_MAX] = { 0 };
	int i, j;

	/* These cycle-specific tables belong to the foldable base/flip path. */
	if (!info->support_base_flip)
		return;

	(void)platform_fg_ops_get_cyclecount(FG_IC_SLAVE, &cc[FG_IC_SLAVE]);
	(void)platform_fg_ops_get_cyclecount(FG_IC_MASTER, &cc[FG_IC_MASTER]);
	mca_log_err("base_flip_cc, update_batt_para, master:%d, slave:%d\n",
		    cc[FG_IC_MASTER], cc[FG_IC_SLAVE]);

	for (i = 0; i < FG_SITE_MAX; i++) {
		for (j = 0; j < ARRAY_SIZE(batt_para_cc_thr_list); j++) {
			if (cc[i] > batt_para_cc_thr_list[j]) {
				info->runtime
					.update_batt_para_curr_batt_index[i] =
					j;
				info->batt_para_cc_thr[i] =
					batt_para_cc_thr_list[j];
			}
		}
	}

	if (info->runtime.update_batt_para_last_batt_index[FG_IC_MASTER] !=
		    info->runtime
			    .update_batt_para_curr_batt_index[FG_IC_MASTER] ||
	    info->runtime.update_batt_para_last_batt_index[FG_IC_SLAVE] !=
		    info->runtime.update_batt_para_curr_batt_index[FG_IC_SLAVE]) {
		(void)mca_quick_charge_parse_batt_info(info, info->batt_type);
		mca_log_err("base_flip_cc, update cc data\n");
		info->runtime.update_batt_para_last_batt_index[FG_IC_MASTER] =
			info->runtime
				.update_batt_para_curr_batt_index[FG_IC_MASTER];
		info->runtime.update_batt_para_last_batt_index[FG_IC_SLAVE] =
			info->runtime
				.update_batt_para_curr_batt_index[FG_IC_SLAVE];
	}
	mca_log_err(
		"base_flip_cc, curr_batt_index_master:%d, curr_batt_index_slave:%d\n",
		info->runtime.update_batt_para_curr_batt_index[FG_IC_MASTER],
		info->runtime.update_batt_para_curr_batt_index[FG_IC_SLAVE]);
}

#ifdef CONFIG_TARGET_PRODUCT_NEZHA
#define NEZHA_VSTEP_COLS 5

static int nezha_parse_steps(struct device_node *node, const char *prop,
			     struct nezha_vstep_row *rows, bool down)
{
	int data[VSTEP_PARA_MAX_GROUP * NEZHA_VSTEP_COLS];
	int len, i;

	len = mca_parse_dts_string_array(node, prop, data, VSTEP_PARA_MAX_GROUP,
					 NEZHA_VSTEP_COLS);
	if (len <= 0 || len > VSTEP_PARA_MAX_GROUP * NEZHA_VSTEP_COLS ||
	    len % NEZHA_VSTEP_COLS)
		return -EINVAL;

	for (i = 0; i < len; i += NEZHA_VSTEP_COLS) {
		struct nezha_vstep_row *row = &rows[i / NEZHA_VSTEP_COLS];
		int limit;

		/* qcom/mca.dtsi, overridden by nezha-charger-common.dtsi. */
		row->ratio = data[i];
		row->cycles = data[i + 1];
		row->current_gap = data[i + 2];
		row->voltage_gap = data[i + 3];
		row->multiplier = data[i + 4];

		/* Do not accept larger per-ratio steps than the P1 tables. */
		switch (row->ratio) {
		case 1:
		case 2:
			limit = 2 * row->ratio;
			break;
		case 4:
			limit = down ? 20 : 30;
			break;
		default:
			return -EINVAL;
		}
		if (row->cycles < 0 || row->cycles > 800 ||
		    row->current_gap < 0 || row->voltage_gap < 0 ||
		    row->multiplier < 1 || row->multiplier > limit ||
		    (!down && (!row->cycles || !row->current_gap)))
			return -EINVAL;
	}
	return len / NEZHA_VSTEP_COLS;
}

static int nezha_parse_vstep_profile(struct mca_quick_charge_info *info)
{
	struct device_node *node = info->dev->of_node;
	struct nezha_vstep_profile *p = &info->steps;
	u32 cycle, mv;
	int up, down;

	/* Publish neither direction until both tables have been checked. */
	p->up_count = 0;
	p->down_count = 0;
	if (of_property_count_u32_elems(node, "drop_fv_cycle") != 1 ||
	    of_property_count_u32_elems(node, "drop_fv_value") != 1 ||
	    of_property_read_u32(node, "drop_fv_cycle", &cycle) ||
	    of_property_read_u32(node, "drop_fv_value", &mv) ||
	    cycle < 300 || cycle > 800 || mv > 20)
		return -EINVAL;
	up = nezha_parse_steps(node, "vstep_para", p->up, false);
	down = nezha_parse_steps(node, "vstep_dec_para", p->down, true);
	if (up < 0 || down < 0)
		return -EINVAL;
	p->drop_cycle = cycle;
	p->drop_mv = mv;
	p->down_count = down;
	p->up_count = up;
	mca_log_info("Nezha wired vstep: %d up, %d down\n", up, down);
	return 0;
}
#endif

static void
mca_quick_charge_parse_vstep_para(struct mca_quick_charge_info *info)
{
	struct device_node *node = info->dev->of_node;
	int row, col, len;
	int data[VSTEP_PARA_MAX_GROUP * MCA_QUICK_CHG_VSTEP_PARA_MAX] = { 0 };

#ifdef CONFIG_TARGET_PRODUCT_NEZHA
	/*
	 * A five-column element count can also be divisible by three. Never
	 * retry an incomplete Nezha pair as a legacy table.
	 */
	if (of_find_property(node, "vstep_dec_para", NULL) ||
	    of_find_property(node, "drop_fv_cycle", NULL) ||
	    of_find_property(node, "drop_fv_value", NULL)) {
		if (nezha_parse_vstep_profile(info))
			mca_log_err("invalid Nezha wired vstep, using default step\n");
		return;
	}
#endif
	len = mca_parse_dts_string_array(node, "vstep_para", data,
					 VSTEP_PARA_MAX_GROUP,
					 MCA_QUICK_CHG_VSTEP_PARA_MAX);
	if (len < 0)
		return;

#ifdef CONFIG_TARGET_PRODUCT_NEZHA
	/* Only accept unambiguous, bounded legacy rows on older DTs. */
	if (!(len % NEZHA_VSTEP_COLS))
		return;
	for (col = 0; col < len; col += MCA_QUICK_CHG_VSTEP_PARA_MAX) {
		int ratio = data[col], mult = data[col + 2];

		if ((ratio != 1 && ratio != 2 && ratio != 4) ||
		    data[col + 1] < 0 || mult <= 0 ||
		    mult > (ratio == 4 ? 30 : 2 * ratio))
			return;
	}
#endif
	for (row = 0; row < len / MCA_QUICK_CHG_VSTEP_PARA_MAX; row++) {
		col = row * MCA_QUICK_CHG_VSTEP_PARA_MAX +
		      MCA_QUICK_CHG_VOLT_RATIO;
		info->vstep_para[row].volt_ratio = data[col];
		col = row * MCA_QUICK_CHG_VSTEP_PARA_MAX +
		      MCA_QUICK_CHG_CURRENT;
		info->vstep_para[row].cur_gap = data[col];
		col = row * MCA_QUICK_CHG_VSTEP_PARA_MAX +
		      MCA_QUICK_CHG_VSTEP_RATIO;
		info->vstep_para[row].vstep_ratio = data[col];
	}
}

static void mca_quick_charge_parse_pmic_single_cp_charging_info(
	struct device_node *node, struct mca_quick_charge_info *info)
{
	if (!info->pmic_single_cp_chg)
		return;

	if (mca_parse_dts_u32_array(node, "cur_max_threshold",
				    info->cur_max_threshold,
				    PMIC_SINGLE_CP_THRESHOLD_NR)) {
		info->cur_max_threshold[0] = 10000;
		info->cur_max_threshold[1] = 8000;
		info->cur_max_threshold[2] = 5000;
	}
	mca_log_info("cur_max_threshold %d %d %d\n", info->cur_max_threshold[0],
		     info->cur_max_threshold[1], info->cur_max_threshold[2]);

	if (mca_parse_dts_u32_array(node, "ibus_threshold",
				    info->ibus_threshold,
				    PMIC_SINGLE_CP_THRESHOLD_NR)) {
		info->ibus_threshold[0] = 5000;
		info->ibus_threshold[1] = 4200;
		info->ibus_threshold[2] = 2700;
	}
	mca_log_info("ibus_threshold %d %d %d\n", info->ibus_threshold[0],
		     info->ibus_threshold[1], info->ibus_threshold[2]);

	if (mca_parse_dts_u32_array(node, "pmih_fcc_value",
				    info->pmih_fcc_value,
				    PMIC_SINGLE_CP_FCC_NR)) {
		info->pmih_fcc_value[0] = 4000;
		info->pmih_fcc_value[1] = 3000;
		info->pmih_fcc_value[2] = 2000;
		info->pmih_fcc_value[3] = 1000;
	}
	mca_log_info("pmih_fcc_value %d %d %d %d\n", info->pmih_fcc_value[0],
		     info->pmih_fcc_value[1], info->pmih_fcc_value[2],
		     info->pmih_fcc_value[3]);

	(void)mca_parse_dts_u32(node, "vbat_threshold", &info->vbat_threshold,
				4480);
	mca_log_info("vbat_threshold :%d\n", info->vbat_threshold);
}

static void
mca_quick_charge_parse_chg_mode_info(struct device_node *node,
				     struct mca_quick_charge_info *info)
{
	u32 idata[CHG_MODE_MAX] = { 0 };
	u32 curr_data[2] = { 0 };
	int ret;

	ret = mca_parse_dts_u32_array(node, "div_delta_volt", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->div_delta_volt[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_DIV1_VOLT_DELTA_DEFAULT;
		info->div_delta_volt[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_DIV2_VOLT_DELTA_DEFAULT;
		info->div_delta_volt[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_DIV4_VOLT_DELTA_DEFAULT;
	} else {
		memcpy(info->div_delta_volt, idata, sizeof(idata));
	}
	mca_log_info("div_delta_volt %d %d %d\n",
		     info->div_delta_volt[CHG_MODE_DIV1],
		     info->div_delta_volt[CHG_MODE_DIV2],
		     info->div_delta_volt[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "div_delta_ibat", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->div_delta_ibat[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_DEFAULT_IBAT_DELTA;
		info->div_delta_ibat[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_DEFAULT_IBAT_DELTA;
		info->div_delta_ibat[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_DEFAULT_IBAT_DELTA;
	} else {
		memcpy(info->div_delta_ibat, idata, sizeof(idata));
	}
	mca_log_info("div_delta_ibat %d %d %d\n",
		     info->div_delta_ibat[CHG_MODE_DIV1],
		     info->div_delta_ibat[CHG_MODE_DIV2],
		     info->div_delta_ibat[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "div_single_curr", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->div_single_curr[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_SINGLE_DIV1_CURR_TH;
		info->div_single_curr[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_SINGLE_DIV2_CURR_TH;
		info->div_single_curr[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_SINGLE_DIV4_CURR_TH;
	} else {
		memcpy(info->div_single_curr, idata, sizeof(idata));
		if (info->en_buck_parallel_chg) {
			/*
			* TODO: Implement buck parallel charging logic
			*/
			if (0 /*!mca_quick_charge_is_en_buck_hwid()*/) {
				info->div_single_curr[CHG_MODE_DIV4] = 19000;
			}
		}
	}
	mca_log_info("div_single_curr %d %d %d\n",
		     info->div_single_curr[CHG_MODE_DIV1],
		     info->div_single_curr[CHG_MODE_DIV2],
		     info->div_single_curr[CHG_MODE_DIV4]);
	ret = mca_parse_dts_u32_array(node, "buck_icl_fcc_curr", curr_data, 2);
	if (ret) {
		info->buck_icl_fcc_curr[0] = MCA_QUICK_CHG_BUCK_ICL_CURR_TH;
		info->buck_icl_fcc_curr[1] = MCA_QUICK_CHG_BUCK_FCC_CURR_TH;
	} else {
		memcpy(info->buck_icl_fcc_curr, curr_data, sizeof(curr_data));
	}
	mca_log_info("buck_icl_fcc_curr %d %d\n", info->buck_icl_fcc_curr[0],
		     info->buck_icl_fcc_curr[1]);
	ret = mca_parse_dts_u32_array(node, "div_max_curr", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->div_max_curr[CHG_MODE_DIV1] =
			info->div_single_curr[CHG_MODE_DIV1];
		info->div_max_curr[CHG_MODE_DIV2] =
			info->div_single_curr[CHG_MODE_DIV2];
		info->div_max_curr[CHG_MODE_DIV4] =
			info->div_single_curr[CHG_MODE_DIV4];
	} else {
		memcpy(info->div_max_curr, idata, sizeof(idata));
	}
	mca_log_info("div_delta_volt %d %d %d\n",
		     info->div_max_curr[CHG_MODE_DIV1],
		     info->div_max_curr[CHG_MODE_DIV2],
		     info->div_max_curr[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "multi_ibus_th", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->multi_ibus_th[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_IBUS_TH_DEFAULT;
		info->multi_ibus_th[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_IBUS_TH_DEFAULT;
		info->multi_ibus_th[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_IBUS_TH_DEFAULT;
	} else {
		memcpy(info->multi_ibus_th, idata, sizeof(idata));
	}
	mca_log_info("multi_ibus_th %d %d %d\n",
		     info->multi_ibus_th[CHG_MODE_DIV1],
		     info->multi_ibus_th[CHG_MODE_DIV2],
		     info->multi_ibus_th[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "again_multi_ibus_th", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->again_multi_ibus_th[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_AGAIN_IBUS_TH_DEFAULT;
		info->again_multi_ibus_th[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_AGAIN_IBUS_TH_DEFAULT;
		info->again_multi_ibus_th[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_AGAIN_IBUS_TH_DEFAULT;
	} else {
		memcpy(info->again_multi_ibus_th, idata, sizeof(idata));
	}
	mca_log_info("again_multi_ibus_th %d %d %d\n",
		     info->again_multi_ibus_th[CHG_MODE_DIV1],
		     info->again_multi_ibus_th[CHG_MODE_DIV2],
		     info->again_multi_ibus_th[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "ibus_inc_hysteresis", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->ibus_inc_hysteresis[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_IBUS_INC_HYS_DEFAULT;
		info->ibus_inc_hysteresis[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_IBUS_INC_HYS_DEFAULT;
		info->ibus_inc_hysteresis[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_IBUS_INC_HYS_DEFAULT;
	} else {
		memcpy(info->ibus_inc_hysteresis, idata, sizeof(idata));
	}
	mca_log_info("ibus_inc_hysteresis %d %d %d\n",
		     info->ibus_inc_hysteresis[CHG_MODE_DIV1],
		     info->ibus_inc_hysteresis[CHG_MODE_DIV2],
		     info->ibus_inc_hysteresis[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "ibus_dec_hysteresis", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->ibus_dec_hysteresis[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_IBUS_DEC_HYS_DEFAULT;
		info->ibus_dec_hysteresis[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_IBUS_INC_HYS_DEFAULT;
		info->ibus_dec_hysteresis[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_IBUS_INC_HYS_DEFAULT;
	} else {
		memcpy(info->ibus_dec_hysteresis, idata, sizeof(idata));
	}
	mca_log_info("ibus_dec_hysteresis %d %d %d\n",
		     info->ibus_dec_hysteresis[CHG_MODE_DIV1],
		     info->ibus_dec_hysteresis[CHG_MODE_DIV2],
		     info->ibus_dec_hysteresis[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "open_path_th", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->open_path_th[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_OPEN_PATH_IBUS_TH;
		info->open_path_th[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_OPEN_PATH_IBUS_TH;
		info->open_path_th[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_OPEN_PATH_IBUS_TH;
	} else {
		memcpy(info->open_path_th, idata, sizeof(idata));
	}
	mca_log_info("open_path_th %d %d %d\n",
		     info->open_path_th[CHG_MODE_DIV1],
		     info->open_path_th[CHG_MODE_DIV2],
		     info->open_path_th[CHG_MODE_DIV4]);

	ret = mca_parse_dts_u32_array(node, "ibus_compensation", idata,
				      CHG_MODE_MAX);
	if (ret) {
		info->ibus_compensation[CHG_MODE_DIV1] =
			MCA_QUICK_CHG_DEFAULT_IBUS_COMPENSATION;
		info->ibus_compensation[CHG_MODE_DIV2] =
			MCA_QUICK_CHG_DEFAULT_IBUS_COMPENSATION;
		info->ibus_compensation[CHG_MODE_DIV4] =
			MCA_QUICK_CHG_DEFAULT_IBUS_COMPENSATION;
	} else {
		memcpy(info->ibus_compensation, idata, sizeof(idata));
	}
	mca_log_info("ibus_compensation: %d %d %d\n",
		     info->ibus_compensation[CHG_MODE_DIV1],
		     info->ibus_compensation[CHG_MODE_DIV2],
		     info->ibus_compensation[CHG_MODE_DIV4]);

	info->support_mode_switch =
		(of_find_property(node, "support-cp-mode-switch", NULL) != NULL);
	if (info->support_mode_switch) {
		ret = mca_parse_dts_u32_array(
			node, "cp-mode-switch-threshold",
			(u32 *)info->cp_mode_switch_threshold, CHG_MODE_MAX * 2);
		if (ret)
			info->support_mode_switch = false;
	}
	mca_log_info(
		"support_mode_switch: %d, threshold: [%d %d] [%d %d] [%d %d]\n",
		info->support_mode_switch,
		info->cp_mode_switch_threshold[CHG_MODE_DIV1][0],
		info->cp_mode_switch_threshold[CHG_MODE_DIV1][1],
		info->cp_mode_switch_threshold[CHG_MODE_DIV2][0],
		info->cp_mode_switch_threshold[CHG_MODE_DIV2][1],
		info->cp_mode_switch_threshold[CHG_MODE_DIV4][0],
		info->cp_mode_switch_threshold[CHG_MODE_DIV4][1]);
}

static void mca_quick_charge_parse_vfc_info(struct mca_quick_charge_info *info)
{
	struct device_node *node = info->dev->of_node;
	int row, col, len;
	int data[MCA_VFC_PARA_MAX_GROUP * MCA_QUICK_CHG_VFC_PARA_SIZE] = { 0 };

	mca_parse_dts_u32(node, "support_cp_vfc",
			  &info->vfc_para.support_cp_vfc, 0);
	if (!info->vfc_para.support_cp_vfc) {
		mca_log_err("not support cp vfc\n");
		return;
	}

	len = mca_parse_dts_string_array(node, "vfc_iout_fsw_map", data,
					 MCA_VFC_PARA_MAX_GROUP,
					 MCA_QUICK_CHG_VFC_PARA_SIZE);
	if (len < 0) {
		mca_log_err("parse vfc_iout_fsw_map failed\n");
		return;
	}

	info->vfc_para.vfc_para_size = len / MCA_QUICK_CHG_VFC_PARA_SIZE;
	for (row = 0; row < info->vfc_para.vfc_para_size; row++) {
		col = row * MCA_QUICK_CHG_VFC_PARA_SIZE +
		      MCA_QUICK_CHG_VFC_PARA_IOUT;
		info->vfc_para.iout_fsw_map[row].iout = data[col];
		col = row * MCA_QUICK_CHG_VFC_PARA_SIZE +
		      MCA_QUICK_CHG_VFC_PARA_FSW;
		info->vfc_para.iout_fsw_map[row].fsw = data[col];
	}
}

static int mca_quick_charge_parse_dt(struct mca_quick_charge_info *info)
{
	struct device_node *node = info->dev->of_node;
	int ret;

	if (!node) {
		pr_err("device tree node missing\n");
		return -EINVAL;
	}

	/* basic quick charge para */
	(void)mca_parse_dts_u32(node, "support_ichg_cutoff_priority",
				&info->support_ichg_cutoff_priority, 1);
	(void)mca_parse_dts_u32(node, "mult_to_single_count",
				&info->mult_to_single_count, 2);
	(void)mca_parse_dts_u32(node, "batt_type", &info->batt_type, 0);
	(void)mca_parse_dts_u32(node, "cp_type", &info->cp_type, 0);
	(void)mca_parse_dts_u32(node, "en_buck_parallel_chg",
				&info->en_buck_parallel_chg, 0);
	(void)mca_parse_dts_u32(node, "fv_hys_delta_mv", &info->fv_hys_delta_mv,
				0);
	(void)mca_parse_dts_u32(node, "curr_terminate_ratio",
				&info->curr_terminate_ratio, 110);
	(void)mca_parse_dts_u32(node, "min_vbat", &info->min_vbat,
				MCA_QUICK_CHG_MIN_VBAT_DEFAULT);
	(void)mca_parse_dts_u32(node, "max_vbat", &info->max_vbat,
				MCA_QUICK_CHG_MAX_VBAT_DEFAULT);
	(void)mca_parse_dts_u32(node, "recharge_vbat", &info->recharge_vbat,
				MCA_QUICK_CHG_RECHARGE_VBAT_DEFAULT);
	(void)mca_parse_dts_u32(node, "die_temp_max", &info->die_temp_max,
				MCA_QUICK_CHG_MAX_TDIE_DEFAULT);
	(void)mca_parse_dts_u32(node, "adp_temp_max", &info->adp_temp_max,
				MCA_QUICK_CHG_MAX_TADP_DEFAULT);
	(void)mca_parse_dts_u32(node, "support_mode", &info->support_mode, 0);
	(void)mca_parse_dts_u32(node, "max_power", &info->max_power, 0);
	(void)mca_parse_dts_u32(node, "ui_max_power_limit",
				&info->ui_max_power_limit, info->max_power);
	(void)mca_parse_dts_u32(node, "qc3_max_vbus_limit",
				&info->qc3_max_vbus_limit_mv,
				MCA_QUICK_CHG_QC3B_VBUS_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc3_max_ibus_limit",
				&info->qc3_max_ibus_limit_ma,
				MCA_QUICK_CHG_QC3B_IBUS_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc3p5_max_vbus_limit",
				&info->qc3p5_max_vbus_limit_mv,
				MCA_QUICK_CHG_QC3P5_VBUS_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc3p5_max_ibus_limit",
				&info->qc3p5_max_ibus_limit_ma,
				MCA_QUICK_CHG_QC3P5_IBUS_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc3_ibat_max_limit",
				&info->qc3_ibat_max_limit_ma,
				MCA_QUICK_CHG_QC3_IBAT_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc3p5_ibat_max_limit",
				&info->qc3p5_max_ibat_limit_ma,
				MCA_QUICK_CHG_QC3_IBAT_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc_normal_charge_fv",
				&info->qc_normal_charge_fv_max_mv,
				MCA_QUICK_CHG_QC_FV_LIMIT_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc_taper_fcc_thr",
				&info->qc_taper_fcc_ma,
				MCA_QUICK_CHG_QC_TAPER_FCC_THR_DEFAULT);
	(void)mca_parse_dts_u32(node, "pps_taper_fcc_thr",
				&info->pps_taper_fcc_ma,
				MCA_QUICK_CHG_QC_TAPER_FCC_THR_DEFAULT);
	(void)mca_parse_dts_u32(node, "pps_middle_taper_fcc_thr",
				&info->pps_middle_taper_fcc_ma,
				MCA_QUICK_CHG_QC_TAPER_FCC_THR_DEFAULT);
	(void)mca_parse_dts_u32(node, "pps_high_taper_fcc_thr",
				&info->pps_high_taper_fcc_ma,
				MCA_QUICK_CHG_QC_TAPER_FCC_THR_DEFAULT);
	(void)mca_parse_dts_u32(node, "qc_taper_soc_thr",
				&info->qc_taper_soc_thr, 100);
	(void)mca_parse_dts_u32(node, "quick_chg_fv_hys",
				&info->quick_chg_fv_hys, 1);
	(void)mca_parse_dts_u32(node, "qc3_taper_vol_hys",
				&info->qc3_taper_vol_hys,
				MCA_QUICK_CHG_QC_TAPER_HYS_QC3B);
	(void)mca_parse_dts_u32(node, "qc3p5_taper_vol_hys",
				&info->qc3p5_taper_vol_hys,
				MCA_QUICK_CHG_QC_TAPER_HYS_QC3P5);
	(void)mca_parse_dts_u32(node, "pps_taper_vol_hys",
				&info->pps_taper_vol_hys,
				MCA_QUICK_CHG_PPS_TAPER_HYS);
	(void)mca_parse_dts_u32(node, "hardware_cv", &info->hardware_cv, 0);
	info->support_cancel_compensation =
		of_property_read_bool(node, "support_cancel_compensation");
	info->pmic_chg_need_fixed_volt =
		of_property_read_bool(node, "pmic-chg-need-fixed-volt");
	(void)mca_parse_dts_u32(node, "max_vbat_threshold",
				&info->max_vbat_threshold, 5000);
	(void)mca_parse_dts_u32(node, "support_curr_monitor",
				&info->support_curr_monitor, 0);
	(void)mca_parse_dts_u32(node, "curr_monitor_time_s",
				&info->curr_monitor_time_s, 0);
	(void)mca_parse_dts_u32(node, "cp_switch_pmic_th",
				&info->cp_switch_pmic_th,
				MCA_QUICK_CHG_SWITCH_PMIC_TH);
	info->has_gbl_batt_para =
		of_property_read_bool(node, "has-global-batt-para");
	info->support_base_flip =
		of_property_read_bool(node, "support-base-flip");
	info->pmic_single_cp_chg =
		of_property_read_bool(node, "pmic_single_cp_chg");
	(void)mca_parse_dts_u32(node, "pmic_fv_compensation",
				&info->pmic_fv_compensation, 0);
	if (info->pmic_single_cp_chg && info->en_buck_parallel_chg)
		return -EINVAL;
	mca_quick_charge_parse_pmic_single_cp_charging_info(node, info);
	mca_quick_charge_parse_chg_mode_info(node, info);
	/* charge para */
	mca_quick_charge_parse_vstep_para(info);
	ret = mca_quick_charge_parse_batt_info(info, 0);
	if (ret)
		return ret;
	if (info->support_base_flip) {
		mca_log_err("parse mode for paraller batt\n");
		ret = mca_quick_charge_parse_batt_info(info, info->batt_type);
	}
	mca_quick_charge_parse_vfc_info(info);

	return ret;
}

#ifdef CONFIG_SYSFS
static ssize_t mca_quick_charge_sysfs_show(struct device *dev,
					   struct device_attribute *attr,
					   char *buf);
static ssize_t mca_quick_charge_sysfs_store(struct device *dev,
					    struct device_attribute *attr,
					    const char *buf, size_t count);

static struct mca_sysfs_attr_info mca_quick_charge_sysfs_field_tbl[] = {
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664,
			  MCA_QUICK_CHG_MODE_ENABLE, mode_enable),
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664,
			  MCA_QUICK_CHG_CP_PATH_ENABLE, cp_path_enable),
	mca_sysfs_attr_ro(mca_quick_charge_sysfs, 0440, MCA_QUICK_CHG_POWER_MAX,
			  power_max),
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664,
			  MCA_QUICK_CHG_FAKE_PPS_PTF, fake_pps_ptf),
	mca_sysfs_attr_ro(mca_quick_charge_sysfs, 0440, MCA_QUICK_CHG_TYPE,
			  quick_charge_type),
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664,
			  MCA_QUICK_CHG_CURR_LIMIT, current_limit),
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664,
			  MCA_QUICK_CHG_CURR_RATIO, current_ration),
	mca_sysfs_attr_rw(mca_quick_charge_sysfs, 0664, MCA_QUICK_CHG_VOLT_DEC,
			  volt_dec),
	mca_sysfs_attr_ro(mca_quick_charge_sysfs, 0440, MCA_QUICK_CHG_VFC_IOUT,
			  vfc_iout),
};

#define MCA_QUICK_CHG_ATTRS_SIZE ARRAY_SIZE(mca_quick_charge_sysfs_field_tbl)

static struct attribute
	*mca_quick_charge_sysfs_attrs[MCA_QUICK_CHG_ATTRS_SIZE + 1];

static const struct attribute_group mca_quick_charge_sysfs_attr_group = {
	.attrs = mca_quick_charge_sysfs_attrs,
};

static ssize_t mca_quick_charge_sysfs_show(struct device *dev,
					   struct device_attribute *attr,
					   char *buf)
{
	struct mca_quick_charge_info *info = dev_get_drvdata(dev);
	struct mca_sysfs_attr_info *attr_info;
	int len = 0;

	if (!info)
		return -1;

	attr_info = mca_sysfs_lookup_attr(attr->attr.name,
					  mca_quick_charge_sysfs_field_tbl,
					  MCA_QUICK_CHG_ATTRS_SIZE);
	if (!attr_info)
		return -1;

	mutex_lock(&info->data_lock);
	if (!info->ready || info->stopping) {
		mutex_unlock(&info->data_lock);
		return -ENODEV;
	}
	switch (attr_info->sysfs_attr_name) {
	case MCA_QUICK_CHG_MODE_ENABLE:
		len = snprintf(buf, PAGE_SIZE,
			       "div4_en=%d div2_en=%d div1_en=%d\n",
			       info->sysfs_data.mode_enable[CHG_MODE_DIV4],
			       info->sysfs_data.mode_enable[CHG_MODE_DIV2],
			       info->sysfs_data.mode_enable[CHG_MODE_DIV1]);
		break;
	case MCA_QUICK_CHG_CP_PATH_ENABLE:
		len = snprintf(
			buf, PAGE_SIZE,
			"div4_m=%d div4_s=%d div2_m=%d div2_s=%d div1_m=%d div1_s=%d\n",
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV4][CP_ROLE_MASTER],
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV4][CP_ROLE_SLAVE],
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV2][CP_ROLE_MASTER],
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV2][CP_ROLE_SLAVE],
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV1][CP_ROLE_MASTER],
			info->sysfs_data
				.cp_path_enable[CHG_MODE_DIV1][CP_ROLE_SLAVE]);
		break;
	case MCA_QUICK_CHG_FAKE_PPS_PTF:
		len = snprintf(buf, PAGE_SIZE, "%d\n", info->fake_pps_ptf);
		break;
	case MCA_QUICK_CHG_POWER_MAX:
		len = snprintf(buf, PAGE_SIZE, "%d\n",
			       info->proc_data.ui_power);
		break;
	case MCA_QUICK_CHG_TYPE:
		len = snprintf(buf, PAGE_SIZE, "%d\n",
			       info->proc_data.quick_charge_type);
		break;
	case MCA_QUICK_CHG_CURR_LIMIT:
		len = snprintf(
			buf, PAGE_SIZE,
			"div4_s=%d div4_m=%d div2_s=%d div2_m=%d div1_s=%d div1_m=%d\n",
			info->sysfs_data.curr_limit[CHG_MODE_DIV4]
						   [MCA_QUICK_CHG_CH_SINGLE],
			info->sysfs_data.curr_limit[CHG_MODE_DIV4]
						   [MCA_QUICK_CHG_CH_MULTI],
			info->sysfs_data.curr_limit[CHG_MODE_DIV2]
						   [MCA_QUICK_CHG_CH_SINGLE],
			info->sysfs_data.curr_limit[CHG_MODE_DIV2]
						   [MCA_QUICK_CHG_CH_MULTI],
			info->sysfs_data.curr_limit[CHG_MODE_DIV1]
						   [MCA_QUICK_CHG_CH_SINGLE],
			info->sysfs_data.curr_limit[CHG_MODE_DIV1]
						   [MCA_QUICK_CHG_CH_MULTI]);
		break;
	case MCA_QUICK_CHG_CURR_RATIO:
		len = snprintf(buf, PAGE_SIZE, "%d\n",
			       info->sysfs_data.cur_ratio);
		break;
	case MCA_QUICK_CHG_VOLT_DEC:
		len = snprintf(buf, PAGE_SIZE, "%d\n",
			       info->sysfs_data.volt_dec);
		break;
	case MCA_QUICK_CHG_VFC_IOUT:
		len = snprintf(buf, PAGE_SIZE, "%d\n",
			       info->proc_data.vfc_iout);
		break;
	default:
		break;
	}

	mutex_unlock(&info->data_lock);
	return len;
}

static int mca_quick_charge_set_chg_enable(const char *buf,
					   struct mca_quick_charge_info *info)
{
	char name[16], flag[16], extra;
	unsigned int mask;
	int value, ret, i;
	if (sscanf(buf, "%15s %15s %c", name, flag, &extra) != 2 ||
	    kstrtoint(flag, 10, &value) || value < 0 || value > 1)
		return -EINVAL;
	if (!strcmp(name, "all"))
		mask = info->support_mode;
	else if (!strcmp(name, "div4"))
		mask = BIT(CHG_MODE_DIV4);
	else if (!strcmp(name, "div2"))
		mask = BIT(CHG_MODE_DIV2);
	else if (!strcmp(name, "div1"))
		mask = BIT(CHG_MODE_DIV1);
	else
		return -EINVAL;
	if (value && (mask & ~info->support_mode))
		return -EOPNOTSUPP;
	if (info->stop_pending ||
	    (!value && (mask & info->proc_data.work_mode) &&
	     info->proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGING)) {
		ret = mca_quick_charge_force_stop_charging(info);
		if (ret)
			return ret;
	}
	for (i = 0; i < CHG_MODE_MAX; i++)
		if (mask & BIT(i))
			info->sysfs_data.mode_enable[i] = value;
	if (value)
		info->cur_support_mode |= mask;
	else
		info->cur_support_mode &= ~mask;
	return 0;
}

static int
mca_quick_charge_set_cp_path_enable(const char *buf,
				    struct mca_quick_charge_info *info)
{
	int paths[CHG_MODE_MAX][CP_ROLE_MAX];
	char name[16], flag[16];
	int used, mode, role, value, ret, count = 0;
	memcpy(paths, info->sysfs_data.cp_path_enable, sizeof(paths));
	while (*buf) {
		while (isspace(*buf))
			buf++;
		if (!*buf)
			break;
		used = 0;
		if (sscanf(buf, "%15s %15s %n", name, flag, &used) != 2 ||
		    !used || kstrtoint(flag, 10, &value) || value < 0 ||
		    value > 1)
			return -EINVAL;
		if (!strncmp(name, "div4_", 5))
			mode = CHG_MODE_DIV4;
		else if (!strncmp(name, "div2_", 5))
			mode = CHG_MODE_DIV2;
		else if (!strncmp(name, "div1_", 5))
			mode = CHG_MODE_DIV1;
		else
			return -EINVAL;
		if (!strcmp(name + 5, "master"))
			role = CP_ROLE_MASTER;
		else if (!strcmp(name + 5, "slave"))
			role = CP_ROLE_SLAVE;
		else
			return -EINVAL;
		if (value && (!(info->support_mode & BIT(mode)) ||
			      (role == CP_ROLE_SLAVE &&
			       info->cp_type != MCA_CP_TYPE_PARALLEL)))
			return -EOPNOTSUPP;
		paths[mode][role] = value;
		buf += used;
		count++;
	}
	if (!count)
		return -EINVAL;
	/* Validate the entire request before touching state or hardware. */
	if (info->stop_pending ||
	    info->proc_data.charge_flag == MCA_QUICK_CHG_STS_CHARGING) {
		ret = mca_quick_charge_force_stop_charging(info);
		if (ret)
			return ret;
	}
	memcpy(info->sysfs_data.cp_path_enable, paths, sizeof(paths));
	return 0;
}

static ssize_t mca_quick_charge_sysfs_store(struct device *dev,
					    struct device_attribute *attr,
					    const char *buf, size_t count)
{
	struct mca_quick_charge_info *info = dev_get_drvdata(dev);
	struct mca_sysfs_attr_info *attr_info;
	int ret = 0, value, rc;
	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -ENODEV;
	attr_info = mca_sysfs_lookup_attr(attr->attr.name,
					  mca_quick_charge_sysfs_field_tbl,
					  MCA_QUICK_CHG_ATTRS_SIZE);
	if (!attr_info)
		return -EINVAL;
	if (attr_info->sysfs_attr_name == MCA_QUICK_CHG_FAKE_PPS_PTF) {
		ret = kstrtoint(buf, 10, &value);
		if (ret || value < 0 ||
		    value > USBPD_QUICK_DPM_PORT_PPS_PTF_NOT_OVERTEMP)
			return ret ? ret : -EINVAL;
		mutex_lock(&info->data_lock);
		if (!info->ready || info->stopping) {
			mutex_unlock(&info->data_lock);
			return -ENODEV;
		}
		info->fake_pps_ptf = value;
		mutex_unlock(&info->data_lock);
		ret = mca_strategy_func_process(STRATEGY_FUNC_TYPE_BUCK_CHARGE,
						MCA_EVENT_PPS_PTF, value);
		rc = mca_quick_charge_process_event(MCA_EVENT_PPS_PTF, value,
						    info);
		return ret ? ret : rc ? rc : count;
	}
	mutex_lock(&info->data_lock);
	if (!info->ready || info->stopping) {
		ret = -ENODEV;
		goto out;
	}
	switch (attr_info->sysfs_attr_name) {
	case MCA_QUICK_CHG_MODE_ENABLE:
		ret = mca_quick_charge_set_chg_enable(buf, info);
		break;
	case MCA_QUICK_CHG_CP_PATH_ENABLE:
		ret = mca_quick_charge_set_cp_path_enable(buf, info);
		break;
	default:
		/* These legacy knobs have no consumer in this implementation. */
		ret = -EOPNOTSUPP;
		break;
	}
out:
	mutex_unlock(&info->data_lock);
	return ret ? ret : count;
}

static int mca_quick_charge_create_group(struct device *dev)
{
	mca_sysfs_init_attrs(mca_quick_charge_sysfs_attrs,
			     mca_quick_charge_sysfs_field_tbl,
			     MCA_QUICK_CHG_ATTRS_SIZE);
	return mca_sysfs_create_link_group("charger", "quick_charge", dev,
					   &mca_quick_charge_sysfs_attr_group);
}

static void mca_quick_charge_remove_group(struct device *dev)
{
	mca_sysfs_remove_link_group("charger", "quick_charge", dev,
				    &mca_quick_charge_sysfs_attr_group);
}

#else

static inline int mca_quick_charge_create_group(struct device *dev)
{
}

static void mca_quick_charge_remove_group(struct device *dev)
{
}

#endif /* CONFIG_SYSFS */

static void mca_quick_charge_init_data(struct mca_quick_charge_info *info)
{
	info->runtime.qc_get_vbus_change_trend_ibatt_change = 1;
	info->runtime.qc_get_vbus_change_trend_vbatt_change = 1;
	int i, j;

	info->cur_support_mode = info->support_mode;
	info->sysfs_data.chg_enable = 1;
	for (i = 0; i < CHG_MODE_MAX; i++) {
		info->sysfs_data.mode_enable[i] = 1;
		for (j = 0; j < CP_ROLE_MAX; j++)
			info->sysfs_data.cp_path_enable[i][j] = 1;
	}
}

static int mca_quick_charge_shutdown(struct notifier_block *nb,
				     unsigned long action, void *data)
{
	struct mca_quick_charge_info *info = container_of(
		nb, struct mca_quick_charge_info, shutdown_notifier);
	int ret;

	WRITE_ONCE(info->stopping, true);
	WRITE_ONCE(info->ready, false);
	disable_delayed_work_sync(&info->monitor_work);
	disable_delayed_work_sync(&info->pps_ptf_work);
	disable_delayed_work_sync(&info->vfc_work);
	mutex_lock(&info->data_lock);
	ret = mca_quick_charge_quiesce_hardware(info);
	mutex_unlock(&info->data_lock);
	if (ret)
		mca_log_err("reboot stop incomplete: %d\n", ret);
	return NOTIFY_DONE;
}

static int mca_quick_charge_div1_single_voter_cb(struct mca_votable *votable,
						 void *data,
						 int effective_result,
						 const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV1][MCA_QUICK_CHG_CH_SINGLE],
		   effective_result);
	return 0;
}

static int mca_quick_charge_div1_multi_voter_cb(struct mca_votable *votable,
						void *data,
						int effective_result,
						const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV1][MCA_QUICK_CHG_CH_MULTI],
		   effective_result);
	return 0;
}

static int mca_quick_charge_div2_single_voter_cb(struct mca_votable *votable,
						 void *data,
						 int effective_result,
						 const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV2][MCA_QUICK_CHG_CH_SINGLE],
		   effective_result);
	return 0;
}

static int mca_quick_charge_div2_multi_voter_cb(struct mca_votable *votable,
						void *data,
						int effective_result,
						const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV2][MCA_QUICK_CHG_CH_MULTI],
		   effective_result);
	return 0;
}

static int mca_quick_charge_div4_single_voter_cb(struct mca_votable *votable,
						 void *data,
						 int effective_result,
						 const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV4][MCA_QUICK_CHG_CH_SINGLE],
		   effective_result);
	return 0;
}

static int mca_quick_charge_div4_multi_voter_cb(struct mca_votable *votable,
						void *data,
						int effective_result,
						const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal effective_result :%d\n", effective_result);
	WRITE_ONCE(info->thermal_cur[CHG_MODE_DIV4][MCA_QUICK_CHG_CH_MULTI],
		   effective_result);
	return 0;
}

static int mca_quick_charge_request_stop(struct mca_quick_charge_info *info)
{
	int ret;

	if (!mutex_trylock(&info->data_lock)) {
		if (!READ_ONCE(info->stopping))
			mod_delayed_work(system_wq, &info->monitor_work, 0);
		return -EAGAIN;
	}
	if (!info->ready || info->stopping)
		ret = -ENODEV;
	else
		ret = mca_quick_charge_force_stop_charging(info);
	mutex_unlock(&info->data_lock);
	return ret;
}

static int mca_quick_charge_chg_disable_voter_cb(struct mca_votable *votable,
						 void *data,
						 int effective_result,
						 const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	WRITE_ONCE(info->force_stop, effective_result);
	mca_log_info("force_stop: %d\n", READ_ONCE(info->force_stop));

	if (READ_ONCE(info->force_stop))
		return mca_quick_charge_request_stop(info);

	return 0;
}

static int mca_quick_charge_chg_en_voter_cb(struct mca_votable *votable,
					    void *data, int effective_result,
					    const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	WRITE_ONCE(info->sysfs_data.chg_enable, effective_result);
	if (!READ_ONCE(info->sysfs_data.chg_enable))
		return mca_quick_charge_request_stop(info);

	return 0;
}

static int
mca_quick_charge_single_chg_cur_voter_cb(struct mca_votable *votable,
					 void *data, int effective_result,
					 const char *effective_client)
{
	struct mca_quick_charge_info *info = data;
	int i, ret = 0, rc;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	info->sysfs_data.chg_limit[MCA_QUICK_CHG_CH_SINGLE] = effective_result;
	for (i = 0; i < MCA_QUICK_CHG_CH_MAX * CHG_MODE_MAX; i += 2) {
		rc = mca_vote(info->voter[i], "if_ops", !!effective_result,
			      effective_result);
		if (rc && !ret)
			ret = rc;
	}

	return ret;
}

static int mca_quick_charge_thermal_flip_voter_cb(struct mca_votable *votable,
						  void *data,
						  int effective_result,
						  const char *effective_client)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	mca_log_info("target thermal flip effective_result :%d\n",
		     effective_result);
	WRITE_ONCE(info->target_thermal_flip, effective_result);

	return 0;
}

static int mca_quick_charge_multi_chg_cur_voter_cb(struct mca_votable *votable,
						   void *data,
						   int effective_result,
						   const char *effective_client)
{
	struct mca_quick_charge_info *info = data;
	int i, ret = 0, rc;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (effective_result < 0)
		return -EINVAL;

	info->sysfs_data.chg_limit[MCA_QUICK_CHG_CH_MULTI] = effective_result;
	for (i = 1; i < MCA_QUICK_CHG_CH_MAX * CHG_MODE_MAX; i += 2) {
		rc = mca_vote(info->voter[i], "if_ops", !!effective_result,
			      effective_result);
		if (rc && !ret)
			ret = rc;
	}

	return ret;
}

static int mca_quick_charge_create_voter(struct mca_quick_charge_info *info)
{
	struct mca_votable *smartchg_ichg_voter = NULL;

	info->voter[0] = mca_create_owned_votable(
		"div1_single", MCA_VOTE_MIN,
		mca_quick_charge_div1_single_voter_cb, 0, info);
	if (IS_ERR(info->voter[0]))
		return PTR_ERR(info->voter[0]);
	info->voter[1] = mca_create_owned_votable(
		"div1_multi", MCA_VOTE_MIN,
		mca_quick_charge_div1_multi_voter_cb, 0, info);
	if (IS_ERR(info->voter[1]))
		return PTR_ERR(info->voter[1]);
	info->voter[2] = mca_create_owned_votable(
		"div2_single", MCA_VOTE_MIN,
		mca_quick_charge_div2_single_voter_cb, 0, info);
	if (IS_ERR(info->voter[2]))
		return PTR_ERR(info->voter[2]);
	info->voter[3] = mca_create_owned_votable(
		"div2_multi", MCA_VOTE_MIN,
		mca_quick_charge_div2_multi_voter_cb, 0, info);
	if (IS_ERR(info->voter[3]))
		return PTR_ERR(info->voter[3]);
	info->voter[4] = mca_create_owned_votable(
		"div4_single", MCA_VOTE_MIN,
		mca_quick_charge_div4_single_voter_cb, 0, info);
	if (IS_ERR(info->voter[4]))
		return PTR_ERR(info->voter[4]);
	info->voter[5] = mca_create_owned_votable(
		"div4_multi", MCA_VOTE_MIN,
		mca_quick_charge_div4_multi_voter_cb, 0, info);
	if (IS_ERR(info->voter[5]))
		return PTR_ERR(info->voter[5]);
	info->thermal_flip_voter = mca_create_owned_votable(
		"thermal_flip", MCA_VOTE_MIN,
		mca_quick_charge_thermal_flip_voter_cb, 0, info);
	if (IS_ERR(info->thermal_flip_voter))
		return PTR_ERR(info->thermal_flip_voter);

	info->chg_disable_voter = mca_create_owned_votable(
		"quick_chg_disable", MCA_VOTE_OR,
		mca_quick_charge_chg_disable_voter_cb, 0, info);
	if (IS_ERR(info->chg_disable_voter))
		return PTR_ERR(info->chg_disable_voter);
	info->chg_en_voter =
		mca_create_owned_votable("quick_chg_en", MCA_VOTE_AND,
				   mca_quick_charge_chg_en_voter_cb, 1, info);
	if (IS_ERR(info->chg_en_voter))
		return PTR_ERR(info->chg_en_voter);
	info->single_chg_cur_voter = mca_create_owned_votable(
		"single_chg_cur", MCA_VOTE_MIN,
		mca_quick_charge_single_chg_cur_voter_cb, 0, info);
	if (IS_ERR(info->single_chg_cur_voter))
		return PTR_ERR(info->single_chg_cur_voter);
	info->multi_chg_cur_voter = mca_create_owned_votable(
		"multi_chg_cur", MCA_VOTE_MIN,
		mca_quick_charge_multi_chg_cur_voter_cb, 0, info);
	if (IS_ERR(info->multi_chg_cur_voter))
		return PTR_ERR(info->multi_chg_cur_voter);
	smartchg_ichg_voter = mca_find_votable("smartchg_delta_ichg");
	if (smartchg_ichg_voter) {
		int delta = mca_get_effective_result(smartchg_ichg_voter);

		if (delta >= 0)
			info->smartchg_data.delta_ichg = delta;
	}
	mca_log_info("create voter success\n");

	return 0;

}

static int strategy_quickchg_if_set_chg_cur(const char *user, char *value,
					    void *data)
{
	struct mca_quick_charge_info *info = data;
	char first[16], second[16], extra;
	int single_cur, multi_cur, ret, rc;
	if (!user || !value || !info || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -ENODEV;
	if (sscanf(value, "%15[^#]#%15s %c", first, second, &extra) != 2 ||
	    kstrtoint(first, 10, &single_cur) ||
	    kstrtoint(second, 10, &multi_cur) || single_cur < 0 ||
	    multi_cur < 0)
		return -EINVAL;
	ret = mca_vote(info->single_chg_cur_voter, user, true, single_cur);
	rc = mca_vote(info->multi_chg_cur_voter, user, true, multi_cur);
	return ret ? ret : rc;
}

static int strategy_quickchg_if_get_chg_cur(char *buf, void *data)
{
	const char *single_client;
	const char *multi_client;
	int single_cur, multi_cur;
	struct mca_quick_charge_info *info = data;

	if (!buf || !data || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -1;

	single_client = mca_get_effective_client(info->single_chg_cur_voter);
	if (!single_client)
		return -1;
	multi_client = mca_get_effective_client(info->multi_chg_cur_voter);
	if (!multi_client)
		return -1;

	single_cur = mca_get_effective_result(info->single_chg_cur_voter);
	multi_cur = mca_get_effective_result(info->multi_chg_cur_voter);

	if (single_cur < 0 || multi_cur < 0)
		return single_cur < 0 ? single_cur : multi_cur;

	scnprintf(buf, MCA_CHARGE_IF_MAX_VALUE_BUFF,
		  "single:eff_client:%s %d multi:eff_client:%s %d",
		  single_client, single_cur, multi_client, multi_cur);

	return 0;
}

static int strategy_quickchg_if_set_chg_en(const char *user, unsigned int value,
					   void *data)
{
	struct mca_quick_charge_info *info = data;

	if (!user || !data || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -1;

	if (value > 1)
		return -EINVAL;
	return mca_vote(info->chg_en_voter, user, true, value);
}

static int strategy_quickchg_if_get_chg_en(char *buf, void *data)
{
	const char *client_str;
	int value;
	struct mca_quick_charge_info *info = data;

	if (!buf || !data || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -1;

	client_str = mca_get_effective_client(info->chg_en_voter);
	if (!client_str)
		return -1;
	value = mca_get_effective_result(info->chg_en_voter);

	if (value < 0)
		return value;

	scnprintf(buf, MCA_CHARGE_IF_MAX_VALUE_BUFF, "eff_client:%s %d",
		  client_str, value);

	return 0;
}

static int strategy_quickchg_if_set_input_suspend(const char *user, char *value,
						  void *data)
{
	int temp_value = 0;

	if (!user || !value || !data)
		return -1;

	if (kstrtoint(value, 0, &temp_value) || temp_value < 0 ||
	    temp_value > 1)
		return -1;

	mca_log_err("set_input_suspend: %d\n", temp_value);

	return strategy_quickchg_if_set_chg_en(user, !temp_value, data);
}

static int strategy_quickchg_if_get_input_suspend(char *buf, void *data)
{
	const char *client_str;
	int value;
	struct mca_quick_charge_info *info = data;

	if (!buf || !data || !READ_ONCE(info->ready) ||
	    READ_ONCE(info->stopping))
		return -1;

	client_str = mca_get_effective_client(info->chg_en_voter);
	if (!client_str)
		return -1;
	value = mca_get_effective_result(info->chg_en_voter);

	if (value < 0)
		return value;

	scnprintf(buf, MCA_CHARGE_IF_MAX_VALUE_BUFF, "eff_client:%s %d",
		  client_str, !value);

	return 0;
}

static int strategy_quickchg_map_ibus_to_fsw(struct mca_quick_charge_info *info,
					     int *fsw_target)
{
	s64 iout = info->proc_data.ibus_queue.avg;

	if (info->vfc_para.vfc_para_size < 0 ||
	    info->vfc_para.vfc_para_size >
		    ARRAY_SIZE(info->vfc_para.iout_fsw_map))
		return -EINVAL;
	if (info->proc_data.cur_work_cp == MCA_QUICK_CHG_CP_DUAL)
		iout /= 2;
	iout *= info->proc_data.ratio;
	if (iout < 0 || iout > INT_MAX || info->proc_data.ratio <= 0)
		return -ERANGE;
	*fsw_target = MCA_QUICK_CHG_CP_DEFAULT_FSW;
	for (int i = 0; i < info->vfc_para.vfc_para_size; i++) {
		if (iout > info->vfc_para.iout_fsw_map[i].iout) {
			*fsw_target = info->vfc_para.iout_fsw_map[i].fsw;
			break;
		}
	}
	if (*fsw_target <= 0)
		return -ERANGE;
	info->proc_data.vfc_iout = iout;
	return 0;
}

static int strategy_quickchg_update_cp_fsw(struct mca_quick_charge_info *info,
					   int target)
{
	int ret, current_fsw, step, next, role = info->proc_data.cur_work_cp;
	s64 remaining;

	if (role < MCA_QUICK_CHG_CP_MASTER || role > MCA_QUICK_CHG_CP_DUAL ||
	    target <= 0)
		return -EINVAL;
	for (int i = CP_ROLE_MASTER; i <= CP_ROLE_SLAVE; i++) {
		if (role != MCA_QUICK_CHG_CP_DUAL && role != i)
			continue;
		ret = platform_class_cp_get_fsw_step(i, &step);
		if (ret)
			return ret;
		ret = platform_class_cp_get_fsw(i, &current_fsw);
		if (ret)
			return ret;
		if (step <= 0 || current_fsw <= 0)
			return -ERANGE;
		remaining = abs((s64)target - current_fsw);
		if (DIV_ROUND_UP_ULL(remaining, step) > 128)
			return -ERANGE;
		while (current_fsw != target) {
			next = current_fsw < target ?
				       min_t(s64, (s64)current_fsw + step,
					     target) :
				       max_t(s64, (s64)current_fsw - step,
					     target);
			ret = platform_class_cp_set_fsw(i, next);
			if (ret)
				return ret;
			current_fsw = next;
		}
		ret = platform_class_cp_get_fsw(i, &current_fsw);
		if (ret)
			return ret;
		if (current_fsw != target)
			return -EIO;
	}
	return 0;
}

static const struct mca_charge_if_ops g_strategy_quickchg_if_ops = {
	.type_name = "quick",
	.set_charge_enable = strategy_quickchg_if_set_chg_en,
	.get_charge_enable = strategy_quickchg_if_get_chg_en,
	.set_input_suspend = strategy_quickchg_if_set_input_suspend,
	.get_input_suspend = strategy_quickchg_if_get_input_suspend,
	.set_charge_current_limit = strategy_quickchg_if_set_chg_cur,
	.get_charge_current_limit = strategy_quickchg_if_get_chg_cur,
};

static int strategy_quickchg_smartchg_delta_fv_callback(void *data,
							int effective_result)
{
	struct mca_quick_charge_info *info =
		(struct mca_quick_charge_info *)data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	mca_log_err("effective_result: %d\n", effective_result);
	if (effective_result < 0)
		return -EINVAL;
	WRITE_ONCE(info->smartchg_data.delta_fv, effective_result);
	return 0;
}

static int strategy_quickchg_smartchg_delta_ichg_callback(void *data,
							  int effective_result)
{
	struct mca_quick_charge_info *info =
		(struct mca_quick_charge_info *)data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	mca_log_err("effective_result: %d\n", effective_result);
	if (effective_result < 0)
		return -EINVAL;
	WRITE_ONCE(info->smartchg_data.delta_ichg, effective_result);
	return 0;
}

static int strategy_quickchg_smartchg_set_fcc_callback(void *data, int val)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (val < 0)
		return -EINVAL;
	WRITE_ONCE(info->smartchg_data.fcc, val);

	return 0;
}

static int strategy_quickchg_smartchg_soc_limit_callback(void *data,
							 int effective_result)
{
	struct mca_quick_charge_info *info =
		(struct mca_quick_charge_info *)data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	mca_log_err("effective_result: %d\n", effective_result);
	return mca_vote(info->chg_disable_voter, "soc_limit", true,
			effective_result);
}

static int strategy_quickchg_smartchg_update_baa_para(void *data,
	char *baa_para, int ffc_size, int normal_size)
{
	struct mca_quick_charge_info *info = data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -ENODEV;
	/* The inferred BASP layout is not a validated writable ABI. Retain DT
	 * tables instead of replacing voltage/stage arrays while readers run.
	 */
	return -EOPNOTSUPP;
}

static int strategy_quickchg_smartchg_pwr_boost_sts_callback(void *data,
							     int enable)
{
	struct mca_quick_charge_info *info =
		(struct mca_quick_charge_info *)data;

	if (!info || !READ_ONCE(info->ready) || READ_ONCE(info->stopping))
		return -1;

	if (enable < 0 || enable > 1)
		return -EINVAL;
	WRITE_ONCE(info->smartchg_data.pwr_boost_state, enable);

	return 0;
}

static const struct mca_smartchg_if_ops g_quickchg_smartchg_if_ops = {
	.type = MCA_SMARTCHG_IF_CHG_TYPE_QC,
	.data = NULL,
	.set_delta_fv = strategy_quickchg_smartchg_delta_fv_callback,
	.set_delta_ichg = strategy_quickchg_smartchg_delta_ichg_callback,
	.set_fcc = strategy_quickchg_smartchg_set_fcc_callback,
	.set_soc_limit_sts = strategy_quickchg_smartchg_soc_limit_callback,
	.update_baa_para = strategy_quickchg_smartchg_update_baa_para,
	.set_pwr_boost_sts = strategy_quickchg_smartchg_pwr_boost_sts_callback,
};

/* Call only before publication or after all readers/work have drained. */
static void mca_quick_charge_free_batt_para(
	struct mca_quick_charge_batt_para_info *para)
{
	int i;

	for (i = 0; i < para->temp_para_size; i++) {
		kfree(para->temp_info[i].volt_info.stage_para);
		kfree(para->temp_info[i].volt_info.volt_para);
		kfree(para->temp_info[i].volt_ffc_info.stage_para);
		kfree(para->temp_info[i].volt_ffc_info.volt_para);
	}
	kfree(para->temp_info);
	para->temp_info = NULL;
	para->temp_para_size = 0;
}

static int mca_quick_charge_quiesce_hardware(struct mca_quick_charge_info *info)
{
	int ret = mca_quick_charge_stop_charging(info);
	int rc;
	mca_quick_charge_record_error(&ret, mca_vote(info->input_suspend_voter,
						     "wire_qc", true, 1));
	mca_quick_charge_record_error(&ret,
				      mca_vote(info->buck_charge_curr_voter,
					       "wire_qc", true, 0));
	for (int role = CP_ROLE_MASTER; role <= CP_ROLE_SLAVE; role++) {
		if (role == CP_ROLE_SLAVE &&
		    info->cp_type != MCA_CP_TYPE_PARALLEL)
			continue;
		rc = platform_class_cp_set_charging_enable(role, false);
		mca_quick_charge_record_error(&ret, rc);
		/* Keep monitoring available if a pump did not acknowledge disable. */
		if (!rc)
			mca_quick_charge_record_error(
				&ret,
				platform_class_cp_enable_adc(role, false));
	}
	mca_quick_charge_record_error(&ret,
				      strategy_class_fg_set_fastcharge(false));
	return ret;
}

static void mca_quick_charge_stop(struct mca_quick_charge_info *info)
{
	bool was_ready;
	int ret;

	if (!info || info->teardown_done)
		return;
	WRITE_ONCE(info->stopping, true);
	was_ready = info->hardware_ready;
	info->teardown_done = true;
	WRITE_ONCE(info->ready, false);
	if (info->reboot_registered) {
		unregister_reboot_notifier(&info->shutdown_notifier);
		info->reboot_registered = false;
	}
	if (info->sysfs_created) {
		mca_quick_charge_remove_group(info->dev);
		info->sysfs_created = false;
	}
	if (info->strategy_registered) {
		mca_strategy_ops_unregister(STRATEGY_FUNC_TYPE_QUICK_CHARGE,
					    info);
		info->strategy_registered = false;
	}
	if (info->charge_if_registered) {
		mca_charge_if_ops_unregister(&info->charge_if_ops);
		info->charge_if_registered = false;
	}
	if (info->smartchg_registered) {
		mca_smartchg_if_ops_unregister(MCA_SMARTCHG_IF_CHG_TYPE_QC,
					       info);
		info->smartchg_registered = false;
	}
	for (int i = 0; i < ARRAY_SIZE(info->voter); i++)
		if (!IS_ERR_OR_NULL(info->voter[i]))
			mca_detach_owned_votable(info->voter[i], info);
	if (!IS_ERR_OR_NULL(info->thermal_flip_voter))
		mca_detach_owned_votable(info->thermal_flip_voter, info);
	if (!IS_ERR_OR_NULL(info->chg_disable_voter))
		mca_detach_owned_votable(info->chg_disable_voter, info);
	if (!IS_ERR_OR_NULL(info->chg_en_voter))
		mca_detach_owned_votable(info->chg_en_voter, info);
	if (!IS_ERR_OR_NULL(info->single_chg_cur_voter))
		mca_detach_owned_votable(info->single_chg_cur_voter, info);
	if (!IS_ERR_OR_NULL(info->multi_chg_cur_voter))
		mca_detach_owned_votable(info->multi_chg_cur_voter, info);
	disable_delayed_work_sync(&info->monitor_work);
	disable_delayed_work_sync(&info->pps_ptf_work);
	disable_delayed_work_sync(&info->vfc_work);
	/* All producers are drained. Reuse checked CP/FG/adapter stop while
	 * stopping prevents fallback release and asynchronous retry.
	 */
	if (was_ready) {
		mutex_lock(&info->data_lock);
		ret = mca_quick_charge_quiesce_hardware(info);
		mutex_unlock(&info->data_lock);
		if (ret)
			mca_log_err("quick charge teardown incomplete: %d\n",
				    ret);
	}
	for (int i = 0; i < ARRAY_SIZE(info->batt_para); i++)
		mca_quick_charge_free_batt_para(&info->batt_para[i]);
	for (int i = 0; i < ARRAY_SIZE(info->base_flip_para); i++)
		mca_quick_charge_free_batt_para(&info->base_flip_para[i]);
}

static int mca_quick_charge_probe(struct platform_device *pdev)
{
	int ret = 0, master_probe, slave_probe, buck_ready = 0;
	struct mca_quick_charge_info *info;
	struct mca_smartchg_if_ops smartchg_ops = g_quickchg_smartchg_if_ops;

	mca_quick_charge_diag_begin();
	mca_log_info("probe begin\n");

	ret = strategy_class_fg_ops_is_init_ok();
	if (ret <= 0) {
		mca_log_info("fg is not ready, wait for it\n");
		return mca_quick_charge_diag_finish("fg_ready", -EPROBE_DEFER,
						    ret);
	}
	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA)) {
		ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_BUCK_CHARGE,
						   STRATEGY_STATUS_TYPE_CHARGING, &buck_ready);
		if (ret || !buck_ready)
			return mca_quick_charge_diag_finish("buck_ready", -EPROBE_DEFER, ret);
	}

	info = devm_kzalloc(&pdev->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return mca_quick_charge_diag_finish("allocate", -ENOMEM,
						    -ENOMEM);

	ret = platform_class_cp_get_chip_vendor(CP_ROLE_MASTER,
						&info->cp_chip_vendor);
	if (!info->cp_chip_vendor) {
		master_probe = platform_class_cp_get_probe_ok(CP_ROLE_MASTER);
		slave_probe = platform_class_cp_get_probe_ok(CP_ROLE_SLAVE);
		if (master_probe | slave_probe) {
			mca_log_err("cp is not ready, wait for it\n");
			return mca_quick_charge_diag_finish(
				"cp_ready", -EPROBE_DEFER,
				(ret ? ret :
				       (master_probe ? master_probe :
						       slave_probe)));
		}
	}

	info->input_suspend_voter = mca_find_votable("input_suspend");
	if (!info->input_suspend_voter) {
		mca_log_info("get voter fail, wait for it\n");
		return mca_quick_charge_diag_finish("voter_input_suspend",
						    -EPROBE_DEFER, -ENOENT);
	}
	info->buck_input_voter = mca_find_votable("buck_input");
	if (!info->buck_input_voter) {
		mca_log_info("get buck_input voter fail, wait for it\n");
		return mca_quick_charge_diag_finish("voter_buck_input",
						    -EPROBE_DEFER, -ENOENT);
	}
	info->buck_charge_curr_voter = mca_find_votable("buck_charge_curr");
	if (!info->buck_charge_curr_voter) {
		mca_log_info("get buck_charge_curr voter fail, wait for it\n");
		return mca_quick_charge_diag_finish("voter_buck_charge_curr",
						    -EPROBE_DEFER, -ENOENT);
	}
	info->term_volt_voter = mca_find_votable("term_volt");
	if (!info->term_volt_voter) {
		mca_log_info("get term_volt voter fail, wait for it\n");
		return mca_quick_charge_diag_finish("voter_term_volt",
						    -EPROBE_DEFER, -ENOENT);
	}
	info->dev = &pdev->dev;
	platform_set_drvdata(pdev, info);
	mutex_init(&info->data_lock);
	mutex_init(&info->buck_parallel_lock);
	INIT_DELAYED_WORK(&info->monitor_work, mca_quick_charge_monitor_work);
	INIT_DELAYED_WORK(&info->pps_ptf_work, mca_quick_charge_pps_ptf_work);
	INIT_DELAYED_WORK(&info->vfc_work, mca_quick_charge_vfc_work);
	mca_quick_charge_diag_attach(info);
	ret = mca_quick_charge_parse_dt(info);
	if (ret) {
		mca_quick_charge_diag_finish(NULL, ret, ret);
		goto fail;
	}
	if (info->support_base_flip) {
		info->flip_charge_curr_voter =
			mca_find_votable("flip_charge_curr");
		if (!info->flip_charge_curr_voter) {
			ret = mca_quick_charge_diag_finish(
				"voter_flip_charge_curr", -EPROBE_DEFER,
				-ENOENT);
			goto fail;
		}
	}
	mca_quick_charge_init_data(info);
	ret = mca_quick_charge_create_voter(info);
	if (ret)
		goto fail;
	info->hardware_ready = true;
	WRITE_ONCE(info->ready, true);
	ret = mca_quick_charge_create_group(info->dev);
	if (ret)
		goto fail;
	info->sysfs_created = true;
	ret = mca_strategy_ops_register(STRATEGY_FUNC_TYPE_QUICK_CHARGE,
					mca_quick_charge_process_event,
					mca_quick_charge_get_status, NULL,
					info);
	if (ret)
		goto fail;
	info->strategy_registered = true;
	info->charge_if_ops = g_strategy_quickchg_if_ops;
	info->charge_if_ops.data = info;
	ret = mca_charge_if_ops_register(&info->charge_if_ops);
	if (ret)
		goto fail;
	info->charge_if_registered = true;
	smartchg_ops.data = info;
	ret = mca_smartchg_if_ops_register(&smartchg_ops);
	if (ret)
		goto fail;
	info->smartchg_registered = true;
	info->shutdown_notifier.notifier_call = mca_quick_charge_shutdown;
	info->shutdown_notifier.priority = 255;
	ret = register_reboot_notifier(&info->shutdown_notifier);
	if (ret)
		goto fail;
	info->reboot_registered = true;
	return mca_quick_charge_diag_finish("bound", 0, 0);
fail:
	mca_quick_charge_stop(info);
	return mca_quick_charge_diag_finish("publish", ret, ret);
}

static void mca_quick_charge_remove(struct platform_device *pdev)
{
	mca_quick_charge_stop(platform_get_drvdata(pdev));
}

static void mca_quick_charge_platform_shutdown(struct platform_device *pdev)
{
	mca_quick_charge_stop(platform_get_drvdata(pdev));
}

static const struct of_device_id mca_quick_charge_info_of_match[] = {
	{
		.compatible = "mca,quick_charger",
	},
	{},
};

static struct platform_driver mca_quick_charge_info_driver = {
	.driver = {
		.name = "strtategy-quick-charge",
		.owner = THIS_MODULE,
		.of_match_table = of_match_ptr(mca_quick_charge_info_of_match),
	},
	.probe = mca_quick_charge_probe,
	.remove = mca_quick_charge_remove,
	.shutdown = mca_quick_charge_platform_shutdown,
};

static int __init mca_quick_charge_info_init(void)
{
	return platform_driver_register(&mca_quick_charge_info_driver);
}

late_initcall(mca_quick_charge_info_init);

static void __exit mca_quick_charge_info_exit(void)
{
	return platform_driver_unregister(&mca_quick_charge_info_driver);
}
module_exit(mca_quick_charge_info_exit);

MODULE_DESCRIPTION("strategy quick charger");
MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("getian@xiaomi.com");
MODULE_AUTHOR("lvchen@xiaomi.com");
