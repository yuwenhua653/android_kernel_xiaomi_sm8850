// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#define mca_log_info(...) ((void)0)
#define READ_ONCE(v) (v)
#define WRITE_ONCE(v, n) ((v) = (n))
#define mutex_lock(p) assert(!(*(p))++)
#define mutex_unlock(p) assert((*(p))-- == 1)
#define cancel_delayed_work_sync(...) ((void)0)
#define business_charger_update_wired_quick_charge_type(...) ((void)0)
enum {
	FG_IC_MASTER = 0, FG_IC_SLAVE = 1, MCA_FG_TYPE_SINGLE_NUM_MAX = 0,
	MCA_EVENT_TYPE_HW_INFO = 4, MCA_EVENT_BATT_AUTH_PASS = 0x28,
	MCA_EVENT_BATT_AUTH_RECHECK = 0x100,
	STRATEGY_FUNC_TYPE_FG, STRATEGY_STATUS_TYPE_FG_BATT_MATCH,
	STRATEGY_FUNC_TYPE_BMD, STRATEGY_STATUS_TYPE_BMD_BATT_MISSING,
	STRATEGY_FUNC_TYPE_QUICK_CHARGE, STRATEGY_FUNC_TYPE_BUCK_CHARGE,
	STRATEGY_FUNC_TYPE_BASIC_WIRELESS, STRATEGY_FUNC_TYPE_QUICK_WIRELESS
};
struct strategy_fg {
	int batt_auth, batt_slave_auth, auth_lock, fake_bap_match;
	bool fg_init_flag, fg_error, auth_power_matched;
	struct { int fg_type, adapt_power, support_base_flip; } cfg;
};
struct strategy_buckchg_dev {
	int batt_auth, input_voltage_voter, charge_limit_voter, chg_batt_auth_failed;
};
struct mca_quick_charge_info { int batt_auth, batt_missing; };
struct business_charger {
	struct { int batt_auth_failed; } abnormal_info;
	int bc12_active;
};
static struct strategy_fg fg;
static struct strategy_buckchg_dev buck = {
	.input_voltage_voter = 1, .charge_limit_voter = 2, .chg_batt_auth_failed = 2000
};
static struct mca_quick_charge_info quick;
static struct business_charger biz;
static int last_event, actual[2], power[2] = {100, 100}, reads, error, missing;
static int chip = 1, disabled[3], provider_fault, wireless;
static void mca_event_block_notify(int type, int event, void *data)
{
	assert(!fg.auth_lock && type == MCA_EVENT_TYPE_HW_INFO && !data);
	last_event = event;
}
static int platform_fg_ops_set_authentic(int role, int v)
{
	if (error == 1) return -EIO;
	actual[role] = v;
	return 0;
}
static int platform_fg_ops_get_authentic(int role, int *v)
{
	*v = actual[role];
	return error == 2 ? -EIO : 0;
}
static int platform_fg_ops_get_adapt_power(int role, int *v)
{
	reads++;
	*v = power[role];
	return error == 3 ? -EIO : 0;
}
static int strategy_class_fg_is_chip_ok(void) { return chip; }
static void mca_vote(int voter, const char *client, int active, int limit)
{
	assert(!strcmp(client, "batt_auth"));
	assert((voter == 1 && !limit) || (voter == 2 && limit == 2000));
	disabled[voter] = active;
}
static int mca_strategy_func_get_status(int which, int what, int *value);
static int mca_strategy_func_process(int which, int event, int value);
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
static int mca_strategy_func_get_status(int which, int what, int *value)
{
	if (provider_fault == which) return -ENODEV;
	if (which == STRATEGY_FUNC_TYPE_FG) {
		assert(what == STRATEGY_STATUS_TYPE_FG_BATT_MATCH);
		return strategy_fg_confirmed_auth(&fg, value);
	}
	assert(which == STRATEGY_FUNC_TYPE_BMD && what == STRATEGY_STATUS_TYPE_BMD_BATT_MISSING);
	*value = missing;
	return 0;
}
static int mca_strategy_func_process(int which, int event, int value)
{
	if (which == STRATEGY_FUNC_TYPE_BUCK_CHARGE)
		strategy_buckchg_sync_auth(&buck);
	else if (which == STRATEGY_FUNC_TYPE_QUICK_CHARGE)
		mca_quick_charge_pack_ready(&quick);
	else {
		assert(event == MCA_EVENT_BATT_AUTH_PASS && value);
		wireless++;
	}
	return 0;
}
static void verify(int event, bool good)
{
	int n = reads;
	business_charger_sync_auth(&biz, event);
	assert(biz.abnormal_info.batt_auth_failed == !good);
	assert(buck.batt_auth == good && disabled[1] == !good && disabled[2] == !good);
	assert(mca_quick_charge_pack_ready(&quick) == good);
	assert(reads == n);
}
int main(void)
{
	fg.cfg.adapt_power = 100;
	fg.fake_bap_match = -1;
	verify(MCA_EVENT_BATT_AUTH_PASS, false);
	assert(strategy_fg_update_auth(&fg, 1, 1) == -ENODEV);
	assert(!strategy_fg_update_auth(&fg, 0, 1));
	assert(last_event == MCA_EVENT_BATT_AUTH_PASS);
	verify(last_event, false);
	fg.fg_init_flag = true;
	verify(MCA_EVENT_BATT_AUTH_RECHECK, true);
	assert(!wireless);
	provider_fault = STRATEGY_FUNC_TYPE_BMD;
	assert(!mca_quick_charge_pack_ready(&quick));
	provider_fault = STRATEGY_FUNC_TYPE_FG;
	verify(last_event, false);
	provider_fault = 0;
	chip = -ENODEV;
	assert(!mca_quick_charge_pack_ready(&quick));
	chip = 1;
	missing = 1;
	assert(!mca_quick_charge_pack_ready(&quick));
	missing = 0;
	fg.fg_error = true;
	verify(last_event, false);
	fg.fg_error = false;
	assert(!strategy_fg_update_auth(&fg, 0, 0));
	assert(last_event == MCA_EVENT_BATT_AUTH_RECHECK);
	verify(MCA_EVENT_BATT_AUTH_PASS, false);
	for (error = 1; error <= 3; error++) {
		int rc = strategy_fg_update_auth(&fg, 0, 1);
		assert(rc == (error == 2 ? 0 : -EIO));
		verify(last_event, false);
	}
	error = 0;
	fg.fake_bap_match = 1;
	assert(!strategy_fg_update_auth(&fg, 0, 1));
	verify(last_event, false);
	fg.fake_bap_match = -1;
	power[0] = 67;
	assert(!strategy_fg_update_auth(&fg, 0, 1));
	verify(last_event, false);
	power[0] = 100;
	fg.cfg.fg_type = 1;
	for (int first = 0; first < 2; first++) {
		assert(!strategy_fg_update_auth(&fg, 0, 0));
		assert(!strategy_fg_update_auth(&fg, 1, 0));
		assert(!strategy_fg_update_auth(&fg, first, 1));
		verify(last_event, false);
		assert(!strategy_fg_update_auth(&fg, 1 - first, 1));
		verify(last_event, true);
		actual[first] = 0;
		verify(last_event, false);
	}
	power[1] = 67;
	assert(!strategy_fg_update_auth(&fg, 1, 1));
	verify(last_event, false);
	puts("PASS pack auth replay, revocation, real power match, single/dual FG and stale PASS");
}
