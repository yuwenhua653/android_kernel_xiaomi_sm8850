// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define EPROBE_DEFER 517
#define MAIN_BUCK_CHARGER 0
#define CP_ROLE_MASTER 0
#define BIT(n) (1UL << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define READ_ONCE(x) (x)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
typedef int atomic_t;
#define ATOMIC_INIT(v) (v)
static int atomic_xchg(int *v, int n) { int old = *v; *v = n; return old; }

/* DRIVER TYPES */

struct mca_votable { int id; };
struct strategy_buckchg_dev {
	bool stopping, hvdcp_allow_flag;
	int buck_5v_in, buck_5v_ich, buck_9v_in, buck_9v_ich, chg_batt_auth_failed;
	struct mca_votable *chg_enable_voter, *input_voltage_voter, *charge_limit_voter, *input_limit_voter;
	struct { int voltage; } proc_data;
};
struct mca_quick_charge_info {
	int online, batt_type, cur_support_mode, div_max_curr[CHG_MODE_MAX], cur_cp_work_mode;
	int cp_default_work_mode, is_eu_model;
	struct {
		int soc, cur_protocol, adp_type, adp_mode, adp_mode_power[CHG_MODE_MAX];
		struct mca_quick_charge_adp_info adp_info[ADAPTER_CAP_MAX_NR];
		int adp_info_index[CHG_MODE_MAX], cur_adp_index, max_ibat_final, work_mode;
		int min_adp_volt, max_adp_volt, max_adp_curr, max_power;
	} proc_data;
};

static int pmic, sleeps, ready_after, buck, buck_error, fail_vote, fail_code, votes;
static struct mca_votable limit, volt, input;
static struct strategy_buckchg_dev device = {
	.charge_limit_voter = &limit, .input_voltage_voter = &volt, .input_limit_voter = &input,
	.chg_batt_auth_failed = 1234,
};
static int platform_class_buckchg_ops_is_init_ok(int role)
{
	assert(role == MAIN_BUCK_CHARGER);
	return pmic;
}
static void msleep(int ms)
{
	assert(ms == 20);
	if (++sleeps == ready_after)
		pmic = 1;
}
static int cable, link_error, chip_error, hot_vote, soc;
static bool present, fresh, pack;
static bool mca_strategy_jeita_ready(void) { return fresh; }
static int mca_get_client_vote(struct mca_votable *v, const char *name)
{
	assert(v == device.chg_enable_voter && !strcmp(name, "jeita-hot"));
	return hot_vote;
}
static bool mca_quick_charge_pack_ready(struct mca_quick_charge_info *info) { return pack; }
static int strategy_class_fg_ops_get_soc(void) { return soc; }
static int platform_class_cp_get_present(int role, bool *out)
{
	assert(role == CP_ROLE_MASTER);
	*out = present;
	return chip_error;
}
static int mca_strategy_func_get_status(int role, int prop, int *value)
{
	assert(role == STRATEGY_FUNC_TYPE_BUCK_CHARGE);
	if (prop == STRATEGY_STATUS_TYPE_ONLINE) {
		*value = cable;
		return link_error;
	}
	assert(prop == STRATEGY_STATUS_TYPE_CHARGING);
	*value = buck;
	return buck_error;
}
static int mca_quick_charge_diag_finish(const char *name, int rc, int cause)
{
	assert(!strcmp(name, "buck_ready") && cause == (buck_error ? buck_error : -EAGAIN));
	return rc;
}
static int strategy_buckchg_input_voltage(struct mca_votable *, void *, int, const char *);
static int mca_vote(struct mca_votable *v, const char *name, bool enabled, int value)
{
	int n = ++votes;

	if (n == 1)
		assert(v == &limit && enabled && value == device.chg_batt_auth_failed && !strcmp(name, "batt_auth"));
	else if (n == 2)
		assert(v == &volt && enabled && !value && !strcmp(name, "batt_auth"));
	else if (n == 3)
		assert(v == &input && !enabled && !strcmp(name, "volt_limit"));
	else
		assert(n == 4 && v == &limit && !enabled && !strcmp(name, "volt_thermal_limit"));
	if (n == fail_vote)
		return fail_code;
	if (v == &volt)
		return strategy_buckchg_input_voltage(v, &device, value, name);
	return 0;
}
static struct adapter_power_cap_info advertised;
static int cap_error;
static int protocol_class_get_adapter_power_cap(int protocol, struct adapter_power_cap_info *caps)
{
	assert(protocol == ADAPTER_PROTOCOL_PD || protocol == ADAPTER_PROTOCOL_PPS);
	*caps = advertised;
	return cap_error;
}
static int protocol_class_pd_get_zimi_cypress_flag(int port, int *flag)
{
	assert(port == TYPEC_PORT_0);
	*flag = 0;
	return 0;
}

/* DRIVER FUNCTIONS */

static void check_probe(void)
{
	pmic = 1;
	assert(!strategy_buckchg_wait_for_pmic() && !sleeps);
	pmic = -EAGAIN;
	ready_after = 16;
	assert(!strategy_buckchg_wait_for_pmic() && sleeps == 16);
	pmic = 0;
	assert(strategy_buckchg_wait_for_pmic() == -EPROBE_DEFER && sleeps == 16);
	pmic = 1;
	assert(!strategy_buckchg_init_auth_limits(&device) && votes == 4);
	assert(device.proc_data.voltage == STATEGY_CHARGE_VBUS_5V);
	for (fail_vote = 1; fail_vote <= 4; fail_vote++) {
		votes = 0;
		fail_code = -ETIMEDOUT;
		assert(strategy_buckchg_init_auth_limits(&device) == -EPROBE_DEFER);
		assert(votes == (fail_vote < 3 ? fail_vote : 4));
		votes = 0;
		fail_code = -EIO;
		assert(strategy_buckchg_init_auth_limits(&device) == -EIO);
	}
	pmic = -EAGAIN;
	votes = 0;
	assert(strategy_buckchg_init_auth_limits(&device) == -EPROBE_DEFER);
	assert(mca_quick_charge_wait_for_buck() == -EPROBE_DEFER);
	buck = 1;
	buck_error = -ENODEV;
	assert(mca_quick_charge_wait_for_buck() == -EPROBE_DEFER);
	buck_error = 0;
	assert(!mca_quick_charge_wait_for_buck());
	puts("PASS sub-PMIC readiness, auth limit ordering, nested vote failure and deferred quick charge");
}

static void check_gates(void)
{
	struct mca_quick_charge_info info = {};

	fresh = true;
	hot_vote = -EINVAL;
	assert(!strategy_buckchg_quick_allowed(&device));
	hot_vote = 0;
	assert(!strategy_buckchg_quick_allowed(&device));
	hot_vote = 1;
	assert(strategy_buckchg_quick_allowed(&device));
	fresh = false;
	assert(!strategy_buckchg_quick_allowed(&device));
	pack = present = true;
	cable = 1;
	link_error = -EIO;
	assert(!mca_quick_charge_source_ready(&info) && !info.online);
	link_error = 0;
	cable = 2;
	assert(!mca_quick_charge_source_ready(&info) && !info.online);
	cable = 1;
	chip_error = -EIO;
	assert(!mca_quick_charge_source_ready(&info));
	chip_error = 0;
	present = false;
	assert(!mca_quick_charge_source_ready(&info));
	present = true;
	pack = false;
	assert(!mca_quick_charge_source_ready(&info));
	pack = true;
	assert(mca_quick_charge_source_ready(&info));
	soc = -EIO;
	assert(mca_quick_charge_judge_soc(&info));
	soc = ALLOW_ENABLE_CP_BATT_SOC_THR;
	assert(!mca_quick_charge_judge_soc(&info));
	soc++;
	assert(mca_quick_charge_judge_soc(&info));
	puts("PASS JEITA hot vote semantics, stale thermal state, failed cable/CP reads and SOC guard");
}

static void check_caps(void)
{
	struct mca_quick_charge_info info = {
		.proc_data = { .adp_type = XM_CHARGER_TYPE_PPS, .cur_protocol = ADAPTER_PROTOCOL_PPS },
		.cur_support_mode = MCA_QUICK_CHG_MODE_DIV_2 | MCA_QUICK_CHG_MODE_DIV_4,
		.div_max_curr = { 3000, 6000, 9000 },
	};
	advertised.nums = 2;
	advertised.cap[0] = (struct adapter_power_cap){ .min_voltage=3300, .max_voltage=11000, .max_current=2000 };
	advertised.cap[1] = (struct adapter_power_cap){ .min_voltage=3300, .max_voltage=20000, .max_current=3000 };
	assert(!mca_quick_charge_adjust_adapter_mode(&info));
	assert(!mca_quick_charge_select_cur_work_mode(&info));
	assert(info.proc_data.cur_adp_index == 1 && info.proc_data.adp_mode_power[CHG_MODE_DIV4] > 0);
	advertised.nums = 1;
	assert(!mca_quick_charge_adjust_adapter_mode(&info));
	assert(!info.proc_data.adp_info[1].cap_info.max_voltage);
	assert(!info.proc_data.adp_mode_power[CHG_MODE_DIV4] && !info.proc_data.adp_info_index[CHG_MODE_DIV4]);
	assert(!mca_quick_charge_select_cur_work_mode(&info));
	assert(!info.proc_data.cur_adp_index && info.proc_data.work_mode == MCA_QUICK_CHG_MODE_DIV_2);
	assert(info.proc_data.max_adp_curr == 2000 && info.proc_data.max_adp_volt == 11000);
	advertised.cap[0].max_voltage = 9000;
	advertised.cap[0].min_voltage = 9000;
	assert(stategy_quickchg_is_pdo_9v(&info));
	for (int n = -1; n <= ADAPTER_CAP_MAX_NR + 1; n++) {
		if (n > 0 && n <= ADAPTER_CAP_MAX_NR)
			continue;
		advertised.nums = n;
		assert(!stategy_quickchg_is_pdo_9v(&info));
		assert(mca_quick_charge_adjust_adapter_mode(&info) == -EINVAL);
	}
	advertised.nums = 1;
	advertised.cap[0].max_current = INT_MAX;
	assert(!stategy_quickchg_is_pdo_9v(&info));
	assert(mca_quick_charge_adjust_adapter_mode(&info) == -EINVAL);
	advertised.cap[0].max_current = 3000;
	advertised.cap[0].min_voltage = 11000;
	assert(mca_quick_charge_adjust_adapter_mode(&info) == -EINVAL);
	cap_error = -EIO;
	assert(mca_quick_charge_adjust_adapter_mode(&info) == -EIO);
	assert(!stategy_quickchg_is_pdo_9v(&info));
	puts("PASS shrinking PPS list reselects only current offers, malformed and failed capabilities rejected");
}

int main(int argc, char **argv)
{
	if (argc == 2) {
		assert(strategy_buckchg_wait_for_pmic() == -EPROBE_DEFER && sleeps == 16);
		assert(strategy_buckchg_wait_for_pmic() == -EPROBE_DEFER && sleeps == 16);
		pmic = 1;
		assert(!strategy_buckchg_wait_for_pmic());
		puts("PASS no sub-PMIC: one 16 x 20 ms wait, deferred reprobe, late recovery");
		return 0;
	}
	check_probe();
	check_gates();
	check_caps();
	return 0;
}
