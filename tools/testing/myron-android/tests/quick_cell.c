// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int64_t s64;
enum { FG_IC_MASTER, STRATEGY_FUNC_TYPE_FG, STRATEGY_STATUS_TYPE_FG_SAMPLE_READY,
       XM_CHARGER_TYPE_PPS, MCA_QUICK_TEMP_HYS_DIS, MCA_QUICK_TEMP_HYS_LOW,
       MCA_QUICK_TEMP_HYS_HIGH, CountryCN, MCA_QUICK_CHG_MAX_CURR_MA = 15600 };
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
/* DRIVER TYPES */
struct mca_quick_charge_info {
	struct mca_quick_charge_batt_para_info batt_para[1];
	struct {
		int temp_para_index[1], temp_max_cur[1], temp_hys_en;
		int temp_max_fv[1], adp_type, ffc_flag, zone_changed;
		struct mca_quick_charge_volt_para_info *cur_volt_para[1];
	} proc_data;
	bool init_volt_para, force_normal_volt_para, support_curr_monitor;
	int curr_monitor_time_s, fastchg_temp_flag;
};
struct mca_hwid { const char *product_name; int platform_version, country_version; };
static struct mca_hwid *mca_get_hwid_info(void) { return NULL; }
static int sample = 1, live = 300, cached = 300, io, fail, writes, gauge_off;
static bool valid = true, auth = true, expire;
static bool mca_strategy_jeita_ready(void) { return valid; }
static bool mca_quick_charge_pack_ready(struct mca_quick_charge_info *f) { return auth; }
static int mca_strategy_func_get_status(int type, int key, int *out)
{
	assert(type == STRATEGY_FUNC_TYPE_FG && key == STRATEGY_STATUS_TYPE_FG_SAMPLE_READY);
	*out = sample;
	return fail;
}
static int strategy_class_fg_ops_get_temperature(int *out) { *out = cached; return 0; }
static int platform_fg_ops_get_temp(int role, int *out)
{
	assert(role == FG_IC_MASTER);
	*out = live;
	if (expire)
		sample = 0;
	return io;
}
static int strategy_class_fg_set_fastcharge(bool enable)
{
	assert(!enable);
	gauge_off++;
	return 0;
}
static int platform_class_cp_set_charging_enable(int role, bool enable)
{
	assert(role == 0 && enable);
	writes++;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct mca_quick_charge_temp_para_info bands[] = {
		{ .temp_para = { -65535, 10 } },
		{ .temp_para = { 10, 48, 2, 2, 12000 }, .volt_info.volt_para_size = 1 },
		{ .temp_para = { 48, 65535 } },
	};
	struct mca_quick_charge_info q = { .batt_para = { { 3, bands } } };

	q.proc_data.temp_hys_en = MCA_QUICK_TEMP_HYS_DIS;
	assert(!mca_quick_charge_can_tbat_do_charge(0, &q, true));
	assert(!mca_quick_charge_enable_cp(&q, 0));
	assert(writes == 1);
	live = 479;
	assert(!mca_quick_charge_can_tbat_do_charge(0, &q, false));
	live = 480;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, false) < 0 && gauge_off == 1);
	live = 490;
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, true) < 0);
	live = 470;
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, true) < 0);
	live = 450;
	assert(!mca_quick_charge_can_tbat_do_charge(0, &q, true));
	cached = 481;
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, false) < 0);
	cached = 300;
	live = 99;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	live = 300;
	valid = false;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	valid = true;
	auth = false;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	auth = true;
	fail = -ENODEV;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	fail = 0;
	io = -EIO;
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, false) < 0);
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	io = 0;
	expire = true;
	assert(mca_quick_charge_enable_cp(&q, 0) < 0);
	assert(!sample && writes == 1);
	expire = false;
	assert(mca_quick_charge_can_tbat_do_charge(0, &q, false) < 0);
	sample = 1;
	assert(!mca_quick_charge_enable_cp(&q, 0) && writes == 2);
	puts("PASS live CP temperature, 47.9/48 C edge, stale pack, JEITA withdrawal, retry and hysteresis");
}
