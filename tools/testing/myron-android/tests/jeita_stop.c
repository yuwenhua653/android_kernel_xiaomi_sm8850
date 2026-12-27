// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* DRIVER TYPES */
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define msecs_to_jiffies(ms) (ms)
#define jiffies 10
#define container_of(p, t, f) ((t *)((char *)(p) - offsetof(t, f)))
#define MCA_CP_STOP_PENDING 1U
#define MCA_BUCKCHG_JEITA_UPDATE_NORMAL_INTERVAL 3000
#define MCA_BUCKCHG_JEITA_UPDATE_FAST_INTERVAL 5000
#define MCA_BUCKCHG_JEITA_INIT_VOTER_INTERVAL 1000
enum { FG_IC_MASTER, CP_ROLE_MASTER, MAIN_BUCK_CHARGER, MCA_EVENT_USB_CONNECT,
       MCA_EVENT_WIRELESS_CONNECT, MCA_EVENT_USB_DISCONNECT,
       MCA_EVENT_WIRELESS_DISCONNECT, MCA_EVENT_BATTERY_DTPT };
struct mca_buckchg_jeita_data {
	int max_current, vterm, iterm, temp_high, temp_low, low_temp_hys, high_temp_hys;
	struct { int size; struct { int max_current, voltage; } *volt_data; } volt_para;
};
struct work_struct { int scheduled; };
struct delayed_work { struct work_struct work; };
struct mca_buckchg_jeita_dev {
	struct delayed_work monitor_work;
	bool stopping, voter_ok, support_base_flip, jeita_hot_blocked, baacfg_update;
	int online, dtpt_status, cold_zone, base_flip_same, vterm, jeita_hot_termination_hyst;
	int vbat_low_cold_hyst, vbat_low_hyst;
	int en_voter, fcc_voter, vterm_voter, iterm_voter;
	struct { int delta_fv; } smartchg_data;
	struct { int size, fcc_size; struct mca_buckchg_jeita_data *jeita_data, *jeita_ffc_data; } jeita_para;
	struct { int max_chg_curr, cur_jeita_index, temp_hys_en; } proc_data, flip_proc_data, base_proc_data;
};

static bool ready, bound, healthy, in_event, thermal_failure;
static int cp_calls, stop_error, pmic_off, stop_state, mv, vote_error;
static int measurement, hot_vote, current_vote, attempted_enable;
static struct mca_buckchg_jeita_data row;
static struct mca_buckchg_jeita_dev dev;
static void mca_strategy_jeita_publish(bool allow, unsigned long deadline)
{
	assert(!allow || (!stop_state && deadline > jiffies && dev.online));
	ready = allow;
}
static int platform_class_cp_get_present(int role, bool *present)
{
	assert(role == CP_ROLE_MASTER && !in_event);
	*present = healthy;
	return bound ? 0 : -1;
}
static int platform_class_cp_stop_state(void) { return stop_state; }
static int platform_class_cp_set_charging_enable(int role, bool enable)
{
	assert(!ready && !enable && role == CP_ROLE_MASTER && !in_event);
	cp_calls++;
	stop_state = !bound || stop_error ? MCA_CP_STOP_PENDING : 0;
	return !bound ? -ENODEV : stop_error;
}
static void platform_class_buckchg_ops_set_chg(int index, bool enable)
{
	assert(index == MAIN_BUCK_CHARGER && !enable && !in_event);
	pmic_off++;
}
static int mca_vote(int voter, const char *name, bool enabled, int value)
{
	assert(!in_event && enabled);
	if (vote_error == voter)
		return -EIO;
	if (voter != dev.en_voter)
		return 0;
	if (!strcmp(name, "jeita-measurement"))
		measurement = value;
	else if (!strcmp(name, "jeita-hot"))
		hot_vote = value;
	else {
		assert(!strcmp(name, "jeita"));
		current_vote = value;
	}
	if (measurement && hot_vote && current_vote) {
		assert(ready);
		attempted_enable++;
	}
	return 0;
}
static int mca_charge_require_thermal(void) { return thermal_failure ? -EIO : 0; }
static int platform_fg_ops_get_temp(int role, int *out) { *out = 300; return 0; }
static int platform_fg_ops_get_volt(int role, int *out) { *out = mv; return 0; }
static int strategy_class_fg_get_fastcharge(void) { return 0; }
static bool mca_smartchg_is_extreme_cold_enabled(void) { return false; }
static bool mca_adsp_glink_is_up(void) { return true; }
static void mca_buckchg_jeita_init_voter(struct mca_buckchg_jeita_dev *info) {}
static void schedule_delayed_work(struct delayed_work *w, int delay) { w->work.scheduled = delay; }
#define mod_delayed_work(q, w, d) schedule_delayed_work(w, d)
static void cancel_delayed_work_sync(struct delayed_work *w)
{
	assert(!in_event);
	w->work.scheduled = -1;
}

/* DRIVER FUNCTIONS */

static void tick(int delay)
{
	dev.monitor_work.work.scheduled = -1;
	mca_buckchg_jeita_monitor_work(&dev.monitor_work.work);
	assert(dev.monitor_work.work.scheduled == delay);
}
static void event(int ev)
{
	in_event = true;
	assert(!mca_buckchg_jeita_process_event(ev, 0, &dev));
	in_event = false;
	assert(!ready && !dev.monitor_work.work.scheduled);
}

int main(void)
{
	const int normal = MCA_BUCKCHG_JEITA_UPDATE_NORMAL_INTERVAL;
	const int retry = MCA_BUCKCHG_JEITA_INIT_VOTER_INTERVAL;
	row = (struct mca_buckchg_jeita_data) {
		.temp_low = 0, .temp_high = 60, .max_current = 1200, .vterm = 4450, .iterm = 120,
	};
	dev = (struct mca_buckchg_jeita_dev) {
		.jeita_para = { .size = 1, .jeita_data = &row },
		.voter_ok = true, .en_voter = 1, .fcc_voter = 2, .vterm_voter = 3, .iterm_voter = 4,
		.jeita_hot_termination_hyst = 20, .jeita_hot_blocked = true,
		.proc_data = { .cur_jeita_index = -1 },
	};
	mv = 4000;
	/* An absent provider cannot set a permanent PMIC block at probe. */
	tick(-1);
	event(MCA_EVENT_USB_CONNECT);
	thermal_failure = true;
	tick(normal);
	assert(!ready && !measurement && !cp_calls && pmic_off == 1);
	thermal_failure = false;
	tick(normal);
	assert(ready && measurement && !cp_calls && !stop_state);
	bound = healthy = true;
	tick(normal);
	assert(ready && !cp_calls);
	/* Successful buck votes still require a separate master stop. */
	row.vterm = 4100;
	mv = 4090;
	tick(normal);
	assert(!ready && !measurement && !hot_vote && current_vote && cp_calls == 1);
	int before = attempted_enable;
	row.vterm = 4450;
	row.max_current = 0;
	dev.baacfg_update = true;
	tick(normal);
	assert(!ready && !measurement && hot_vote && !current_vote && cp_calls == 2);
	assert(attempted_enable == before);
	row.max_current = 1200;
	dev.baacfg_update = true;
	tick(normal);
	assert(ready && measurement && cp_calls == 2);

	/* A failed stop must inhibit both paths and preserve hot hysteresis. */
	row.vterm = 4100;
	mv = 4090;
	stop_error = -EBUSY;
	tick(retry);
	assert(!ready && !measurement && cp_calls == 3 && stop_state && pmic_off == 2);
	mv = 4020;
	stop_error = 0;
	tick(normal);
	assert(!ready && !hot_vote && cp_calls == 4 && !stop_state);
	stop_error = -EIO;
	tick(retry);
	mv = 3900;
	bound = false;
	tick(retry);
	assert(!ready && !measurement && cp_calls == 6 && stop_state);
	bound = true;
	stop_error = 0;
	tick(normal);
	assert(ready && measurement && cp_calls == 7 && !stop_state);

	/* Disconnect callbacks cannot acquire the vote or CP command locks. */
	event(MCA_EVENT_USB_DISCONNECT);
	healthy = false;
	stop_error = -EIO;
	tick(retry);
	assert(!ready && cp_calls == 8 && stop_state);
	stop_error = 0;
	tick(-1);
	assert(!ready && cp_calls == 9 && !stop_state);
	event(MCA_EVENT_USB_CONNECT);
	healthy = true;
	dev.voter_ok = false;
	tick(retry);
	assert(!ready && cp_calls == 10);
	dev.voter_ok = true;
	row.max_current = 0;
	tick(normal);
	assert(!ready && cp_calls == 11 && !current_vote);
	row.max_current = 1200;
	dev.baacfg_update = true;
	vote_error = dev.fcc_voter;
	tick(normal);
	assert(!ready && !measurement && cp_calls == 12);
	vote_error = 0;
	tick(normal);
	assert(ready && measurement);
	thermal_failure = true;
	tick(normal);
	assert(!ready && !measurement && cp_calls == 13);
	mca_buckchg_jeita_stop(&dev);
	tick(-1);
	assert(!ready && dev.stopping && cp_calls == 14);
	puts("PASS JEITA independent master stop, late probe, hysteresis, retries and callback safety");
}
