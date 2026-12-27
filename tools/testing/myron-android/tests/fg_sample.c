// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef int64_t s64, ktime_t;
typedef int spinlock_t, pm_message_t;
static ktime_t now;
static int held, reads, fault_rc, sample_rc, dod_rc, delay_ms, last_work;
static bool fault, fast_charge;
static void (*during_read)(void);
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, value) ((x) = (value))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define container_of(p, t, field) ((t *)((char *)(p) - offsetof(t, field)))
#define spin_lock_irqsave(p, f) do { (f) = 0; assert(!held++ && !(*(p))++); } while (0)
#define spin_unlock_irqrestore(p, f) do { assert(!(f) && held-- == 1 && (*(p))-- == 1); } while (0)
#define ktime_get_boottime() now
#define ktime_get_boottime_seconds() (now / 1000)
#define ktime_ms_delta(a, b) ((a) - (b))
#define msecs_to_jiffies(ms) (ms)
#define platform_get_drvdata(dev) ((dev)->fg)
#define mca_mod_delayed_work(w, delay) do { assert(!held); last_work = (delay); } while (0)
#define cancel_delayed_work_sync(w) assert(!held)
#define schedule_delayed_work(...) assert(!held)
#define queue_delayed_work(...) assert(!held)
#define mca_vote(...) assert(!held)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define mca_charge_mievent_report(...) assert(!held)
#define strategy_fg_report_battery_status_changed(...) assert(!held)
#define strategy_fg_get_parallel_batt_info(fg) (-ENODEV)
#define strategy_fg_get_parallel_error_state(fg) (-ENODEV)
#define platform_class_loadsw_set_lowpower_mode(...) assert(0)
#define dfx_fg_check_vbat_diff(fg) assert(!held)
#define strategy_fg_set_clear_count_data(fg) assert(!held)
#define strategy_fg_check_extreme_cold_temp_compensation(fg, temp) (temp)
#define strategy_fg_update_original_temp(fg) assert(!held)
#define strategy_fg_ops_get_curr(...) 0
#define strategy_fg_update_batt_temp(...) 0
#define strategy_fg_ops_get_rsoc(...) 0
#define strategy_fg_update_batt_volt(...) 0
#define strategy_fg_update_cycle(...) 0
#define strategy_fg_update_soh(...) 0
#define strategy_fg_update_rm(...) 0
#define strategy_fg_update_fcc(...) 0
#define strategy_fg_get_dod_count(...) dod_rc
#define strategy_fg_get_fast_charge(fg) fast_charge
#define platform_fg_ops_get_ota_update_flag(...) assert(0)
#define NVT1000_OTA_UPDATE_FLAG 1

enum { FG_IC_MASTER, FG_IC_SLAVE };
enum { MCA_FG_TYPE_SINGLE, MCA_FG_TYPE_SINGLE_SERIES,
       MCA_FG_TYPE_SINGLE_NUM_MAX = MCA_FG_TYPE_SINGLE_SERIES,
       MCA_FG_TYPE_PARALLEL, MCA_FG_TYPE_SERIES };
enum { MCA_EVENT_USB_CONNECT, MCA_EVENT_USB_DISCONNECT,
       MCA_EVENT_WIRELESS_CONNECT, MCA_EVENT_WIRELESS_DISCONNECT,
       MCA_EVENT_IS_EU_MODEL, MCA_EVENT_CHARGE_TYPE_CHANGE, MCA_EVENT_BQ_FG_ERROR };
struct fg_batt_info {
	int curr, volt, vcell_max, temp, rsoc, rm, fcc, cycle_count, soh;
};
struct strategy_fg {
	struct { int fg_type; bool support_base_flip, support_dtpt, support_nvt1000_ota; } cfg;
	struct fg_batt_info batt_info;
	int batt_current, batt_voltage, batt_vcell_max, batt_temperature, original_temp;
	int batt_rsoc, batt_rm, batt_fcc, batt_cyclecount, batt_soh, batt_raw_soc, batt_ui_soc;
	int cyclecount_hundred, update_interval, first_termination, plugin_time, online_time;
	int eu_policy_errno, real_type;
	ktime_t suspend_time;
	bool power_present, fg_init_flag, fg_error, dual_error[2], fast_charge, resume_update_soc;
	bool non_std_charger_reported, co_ctrl_support, co_ctrl_active, charging_done;
	bool recharging, en_smooth_full, near_vterm, keep_full_flag, eu_policy_valid, is_eu_model;
	bool fg1_batt_ctr_enabled, fg2_batt_ctr_enabled, monitor_soc_flag, fg_lock_flag;
	bool lossless_recharge, voter_ok, boot_update_soc, auth_power_matched;
};
struct platform_device { struct strategy_fg *fg; };
static struct fg_batt_info pack = {
	.curr = -1800000, .volt = 3810, .temp = 290, .rm = 3300000, .fcc = 7100000
};
static int platform_fg_ops_get_error_state(int role, bool *value)
{
	assert(!held && role == FG_IC_MASTER);
	*value = fault;
	return fault_rc;
}
static int platform_fg_ops_get_batt_info(int role, struct fg_batt_info *out)
{
	assert(!held && role == FG_IC_MASTER);
	reads++;
	now += delay_ms;
	if (during_read)
		during_read();
	*out = pack;
	return sample_rc;
}
static int strategy_fg_confirmed_auth(struct strategy_fg *fg, int *value)
{
	*value = fg->auth_power_matched;
	return 0;
}

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

static struct strategy_fg_device primary, secondary;
static struct strategy_fg *fg = &primary.fg;
static bool ready(struct strategy_fg *g)
{
	int value = -1;
	assert(!strategy_fg_get_status(STRATEGY_STATUS_TYPE_FG_SAMPLE_READY, &value, g));
	assert(!held && (value == 0 || value == 1));
	return value;
}
static void reconnect(void)
{
	assert(!strategy_fg_process_event(MCA_EVENT_USB_DISCONNECT, 0, fg));
	assert(!strategy_fg_process_event(MCA_EVENT_USB_CONNECT, 1, fg));
}
static void report_error(void)
{
	assert(!strategy_fg_process_event(MCA_EVENT_BQ_FG_ERROR, 1, fg));
	assert(last_work == 0 && !ready(fg));
}
static void short_sleep(void)
{
	struct platform_device pdev = { .fg = fg };
	assert(!strategy_fg_suspend(&pdev, 0));
	assert(!ready(fg));
	assert(mca_strategy_update_fg_info(fg) == -EAGAIN);
	now += 20;
	assert(!strategy_fg_resume(&pdev));
	assert(last_work == 0 && !ready(fg));
}
static void single_good_sample(void)
{
	assert(!mca_strategy_update_fg_info(fg));
	assert(ready(fg));
}
int main(void)
{
	int result = 0;
	fg->fg_init_flag = fg->auth_power_matched = true;
	fg->update_interval = STRATEGY_FG_WORK_INTERVAL_SCREEN_OFF;
	secondary.fg = *fg;
	assert(!ready(fg));
	assert(!mca_strategy_update_fg_info(&secondary.fg));
	assert(ready(&secondary.fg) && !ready(fg));
	assert(strategy_fg_poll_delay(fg) == 30000);
	single_good_sample();
	assert(!strategy_fg_process_event(MCA_EVENT_USB_CONNECT, 1, fg));
	assert(!ready(fg) && ready(&secondary.fg));
	assert(last_work == 1000 && strategy_fg_poll_delay(fg) == 5000);
	single_good_sample();
	assert(!strategy_fg_process_event(MCA_EVENT_USB_CONNECT, 1, fg));
	assert(ready(fg));
	now += 5999;
	assert(ready(fg));
	now++;
	assert(!ready(fg));
	fast_charge = true;
	single_good_sample();
	assert(strategy_fg_poll_delay(fg) == 1000);
	now += 1999;
	assert(ready(fg));
	now++;
	assert(!ready(fg));
	delay_ms = 2001;
	assert(!mca_strategy_update_fg_info(fg) && !ready(fg));
	delay_ms = 0;
	puts("PASS per-device readiness, charge polling, duplicate connect, BOOTTIME and stale reads");

	single_good_sample();
	pack.temp = 490;
	sample_rc = -EIO;
	assert(mca_strategy_update_fg_info(fg) == -EIO && !ready(fg));
	assert(fg->batt_temperature == 290 && strategy_fg_ops_is_chip_ok(fg));
	assert(!strategy_fg_get_status(STRATEGY_STATUS_TYPE_FG_BATT_MATCH, &result, fg) && result);
	sample_rc = 0;
	single_good_sample();
	assert(fg->batt_temperature == 490);
	pack.fcc = 999;
	assert(mca_strategy_update_fg_info(fg) == -ERANGE && !ready(fg));
	pack.fcc = 7100000;
	single_good_sample();
	fault_rc = -ETIMEDOUT;
	fault = true;
	assert(mca_strategy_update_fg_info(fg) == -ETIMEDOUT && !ready(fg));
	assert(strategy_fg_ops_is_chip_ok(fg));
	fault_rc = 0;
	assert(mca_strategy_update_fg_info(fg) && !ready(fg));
	assert(!strategy_fg_ops_is_chip_ok(fg));
	fault = false;
	single_good_sample();
	dod_rc = -EIO;
	assert(mca_strategy_update_fg_info(fg) == -EIO && !ready(fg));
	dod_rc = 0;
	single_good_sample();
	puts("PASS failed aggregate, FCC, transport, gauge and auxiliary reads, independent BTB and auth");

	void (*events[])(void) = { reconnect, short_sleep, report_error };
	for (size_t i = 0; i < sizeof(events) / sizeof(events[0]); i++) {
		int before = reads;
		during_read = events[i];
		assert(!mca_strategy_update_fg_info(fg));
		assert(!ready(fg) && reads == before + 1);
		during_read = NULL;
		single_good_sample();
	}
	assert(!strategy_fg_process_event(MCA_EVENT_USB_DISCONNECT, 0, fg));
	assert(!ready(fg) && strategy_fg_poll_delay(fg) == 30000);
	puts("PASS unplug/replug, suspend and BQ fault crossing an in-flight read, recovery and idle polling");
	return 0;
}
