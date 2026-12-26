/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
typedef int64_t s64;
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define msecs_to_jiffies(x) (x)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
struct work_struct { int dummy; };
struct delayed_work { struct work_struct work; };
struct platform_device { void *data; };
#define platform_get_drvdata(dev) ((dev)->data)
#define MAIN_BUCK_CHARGER 0
#define WIRELESS_ROLE_MASTER 0
#define MCA_EVENT_TYPE_HW_INFO 42
#define MCA_EVENT_VBAT_OVP_CHANGE 1
#define MCA_EVENT_IBAT_OCP_CHANGE 2
static int online = 1, usb_error, wireless_queries, ffc, last_event, events, pending;
static int fg_error, samples, cancels;
static int platform_class_buckchg_ops_get_online(int role, int *out)
{
	if (usb_error) return usb_error;
	*out = online;
	return 0;
}
static int platform_class_wireless_is_present(int role, int *out)
{
	wireless_queries++;
	return -EOPNOTSUPP;
}
static int strategy_class_fg_get_fastcharge(void) { return ffc; }
static void schedule_delayed_work(struct delayed_work *work, int delay) { pending = delay; }
static void cancel_delayed_work_sync(struct delayed_work *work) { cancels++; pending = 0; }
/* DRIVER TYPES */
#ifdef VBAT
#define expected_event MCA_EVENT_VBAT_OVP_CHANGE
static int temp = 280, temp_error, mv = 4510;
static int strategy_class_fg_ops_get_temperature(int *out)
{
	if (temp_error) return temp_error;
	*out = temp;
	return 0;
}
static int strategy_class_fg_ops_get_voltage(int *out)
{
	samples++;
	if (fg_error) return fg_error;
	*out = mv;
	return 0;
}
#else
#define expected_event MCA_EVENT_IBAT_OCP_CHANGE
#define LOADSW_ROLE_MASTER 0
#define FG_IC_MASTER 0
#define FG_IC_SLAVE 1
#define abs(v) llabs(v)
#define mca_charge_mievent_report(...) ((void)0)
static int currents[] = { 100, 200 };
static int platform_class_loadsw_get_present(int role, bool *out)
{
	*out = true;
	return 0;
}
static int platform_fg_ops_get_curr(int role, int *out)
{
	samples++;
	if (fg_error && role == FG_IC_SLAVE) return fg_error;
	*out = currents[role];
	return 0;
}
#endif
static void mca_event_block_notify(int type, int which, int *status)
{
	assert(type == MCA_EVENT_TYPE_HW_INFO && which == expected_event);
	events++;
	last_event = *status;
}
/* DRIVER FUNCTIONS */

int main(void)
{
#ifdef VBAT
	struct mca_vbat_ovp_mon_dev info = {
		.fg_type = MCA_FG_TYPE_SINGLE,
		.vbat_ovp_thr_ffr_mv = 4560, .vbat_ovp_thr_nor_mv = 4510,
		.vbat_ovp_thr_hys_mv = 15, .vbat_ovp_recharge_delta_mv = 50,
	};
#define run_monitor() mca_vbat_ovp_monitor_workfunc(&info.monitor_vbat_ovp_work.work)
#define stop_monitor mca_vbat_ovp_mon_stop
	mv = 4525;
	run_monitor();
	assert(!events && samples == 1 && !wireless_queries);
	mv = 4526;
	run_monitor();
	assert(events == 1 && last_event == 1 && pending == FAST_HEARTBEAT_TIMER_MS);
	mv = 4500;
	run_monitor();
	assert(events == 1 && !wireless_queries);
	mv = 4450;
	temp_error = -EIO;
	run_monitor();
	temp_error = 0;
	temp = 480;
	run_monitor();
	temp = 280;
	usb_error = -ENOTCONN;
	run_monitor();
	usb_error = 0;
	fg_error = -EIO;
	run_monitor();
	fg_error = 0;
	ffc = -EAGAIN;
	run_monitor();
	ffc = 0;
	mv = 0;
	run_monitor();
	assert(events == 1 && !wireless_queries && last_event == 1);
	online = 0;
	run_monitor();
	assert(wireless_queries == 1 && events == 1 && last_event == 1);
	online = 1;
	mv = 4461;
	run_monitor();
	assert(events == 2 && last_event == 1);
	mv = 4460;
	run_monitor();
	assert(events == 3 && last_event == 0 && pending == NORMAL_HEARTBEAT_TIMER_MS);
	ffc = 1;
	mv = 4575;
	run_monitor();
	assert(events == 3);
	mv++;
	run_monitor();
	assert(events == 4 && last_event == 1);
#else
	struct mca_ibat_ocp_mon_dev info = {
		.fg_type = MCA_FG_TYPE_SINGLE,
		.ocp_threshold = { 1000, 500 },
	};
#define run_monitor() mca_ibat_ocp_monitor_workfunc(&info.monitor_ibat_ocp_work.work)
#define stop_monitor mca_ibat_ocp_mon_stop
	run_monitor();
	assert(!events && !samples);
	info.fg_type = MCA_FG_TYPE_PARALLEL;
	ffc = 1;
	currents[0] = INT_MIN;
	run_monitor();
	assert(events == 1 && last_event == 2 && samples == 2 && !wireless_queries);
	fg_error = -EIO;
	currents[0] = 200;
	run_monitor();
	assert(events == 1 && last_event == 2);
	fg_error = 0;
	run_monitor();
	assert(events == 2 && !last_event);
#endif
	struct platform_device pdev = { .data = &info };
	stop_monitor(&pdev);
	assert(info.stopping && !pending && cancels == 1);
	int count = samples;
	run_monitor();
	assert(!pending && samples == count);
#ifdef VBAT
	puts("PASS VBAT wired-only monitor, failed samples, overvoltage, hysteresis and stop");
#else
	puts("PASS IBAT parallel-only gate, signed current, failed samples and stop");
#endif
}
