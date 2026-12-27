// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, val) ((x) = (val))
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define msleep(x) ((void)0)
#define usleep_range(x, y) ((void)0)
/* DRIVER TYPES */

union cp_propval { int dummy; };
struct sc8581_device {
	void *client;
	int chip_vendor, work_mode, operation_mode;
	bool chip_ok, stopping, i2c_is_working, ovpgate_en;
	struct sc8581_cfg cfg;
	int control_lock;
	unsigned long ovp_blockers;
};
static int *lock(int *held)
{
	assert(!*held);
	*held = 1;
	return held;
}
static void unlock(int **held)
{
	assert(**held);
	**held = 0;
}
#define guard(kind) int *guarded __attribute__((cleanup(unlock))) = lock
static int path_error, stop_pending, reset_error;
static int mca_charge_allow_power_path(void) { return path_error; }
static int mca_charge_allow_enable(void) { return path_error; }
static int platform_class_cp_stop_state(void) { return stop_pending; }
static int sc8581_init_device(struct sc8581_device *cp)
{
	assert(cp->control_lock);
	cp->work_mode = CP_MODE_DIV2;
	cp->operation_mode = SC8581_FORWARD_2_1_CHARGER_MODE;
	return reset_error;
}
static void sc8581_abnormal_charging_judge(struct sc8581_device *cp, u8 *reg) {}

static u8 regs[256];
static int fail_at, writes, lost_ack, stuck, bad_read, bad_mode, chg_stops, qb_stops;
static int cp_read_i2c_block_data(void *client, u8 reg, unsigned short len, u8 *out)
{
	assert((unsigned)reg + len <= sizeof(regs));
	memcpy(out, regs + reg, len);
	return len;
}
static int cp_read_byte(void *client, u8 reg, u8 *out)
{
	if (reg == bad_read)
		return -ETIMEDOUT;
	*out = regs[reg];
	if (reg == 0x0e && bad_mode)
		*out ^= 1;
	return 0;
}
static int cp_update_bits(void *client, u8 reg, u8 mask, u8 val)
{
	const struct sc8581_device *cp = client;
	assert(cp->control_lock);
	if (reg == 0x0b && mask == 0x80 && !val)
		chg_stops++;
	if (reg == 0x0b && mask == 0x40 && !val)
		qb_stops++;
	writes++;
	if (writes != fail_at || lost_ack) {
		regs[reg] = (regs[reg] & ~mask) | (val & mask);
		if (reg == 0x0b)
			regs[reg] |= stuck;
	}
	return writes == fail_at ? -EREMOTEIO : 0;
}
/* DRIVER FUNCTIONS */

static void reset(struct sc8581_device *cp)
{
	memset(regs, 0, sizeof(regs));
	bad_read = -1;
	bad_mode = fail_at = writes = lost_ack = stuck = chg_stops = qb_stops = 0;
	path_error = stop_pending = reset_error = 0;
	*cp = (struct sc8581_device) {
		.client = cp, .chip_vendor = SC8585, .i2c_is_working = true,
		.chip_ok = true, .work_mode = CP_MODE_DIV2,
		.operation_mode = SC8581_FORWARD_2_1_CHARGER_MODE,
		.cfg = {
			.bat_ovp_th = 4700, .bat_ovp_alarm_th = 4650,
			.wpc_ovp_th = 21000, .out_ovp_th = 5000,
			.pmid2out_uvp_th = {350, 350, 100}, .pmid2out_ovp_th = 600,
			.bus_ovp_th = {21000, 12000, 6000},
			.usb_ovp_th = {21000, 14000, 7500},
			.bus_ocp_th = {5000, 5500, 5000},
		},
	};
	regs[0x0e] = cp->operation_mode;
}
static void blocked(struct sc8581_device *cp)
{
	int before = writes, mode = 42;
	assert(ops_cp_enable_charge(true, cp) == -EAGAIN);
	assert(ops_cp_enable_qb(true, cp) == -EAGAIN);
	assert(ops_cp_enable_ovpgate(true, cp) == -EAGAIN);
	assert(ops_cp_enable_wpcgate(true, cp) == -EAGAIN);
	assert(ops_enable_acdrv_manual(true, cp) == -EAGAIN);
	assert(ops_cp_set_revchg(true, cp) == -EAGAIN);
	assert(ops_cp_get_mode(&mode, cp) == -EAGAIN && mode == 42);
	assert(writes == before);
	assert(!ops_cp_enable_charge(false, cp));
	assert(!ops_cp_enable_qb(false, cp));
}
int main(void)
{
	struct sc8581_device cp;
	int mode;
	const int mapped[8] = { 0, 1, 2, 2, 4, 5, 6, 6 };

	for (int req = 0; req < 8; req++) {
		for (int n = 1; n <= 17; n++) {
			for (int ack = 0; ack < 2; ack++) {
				reset(&cp);
				regs[0x0b] = 0xc0;
				fail_at = n;
				lost_ack = ack;
				assert(ops_cp_set_mode(req, &cp) == -EREMOTEIO);
				assert(cp.work_mode == -1 && cp.operation_mode == -1);
				assert(chg_stops && qb_stops && !(regs[0x0b] & 0xc0));
				blocked(&cp);
				assert(!ops_cp_set_mode(req, &cp));
				assert(!ops_cp_get_mode(&mode, &cp) && mode == mapped[req]);
				assert(!ops_cp_enable_charge(true, &cp));
			}
		}
	}
	reset(&cp);
	bad_mode = 1;
	assert(ops_cp_set_mode(0, &cp) == -EIO);
	blocked(&cp);
	bad_mode = 0;
	bad_read = 0x0e;
	assert(ops_cp_set_mode(1, &cp) == -ETIMEDOUT);
	blocked(&cp);
	puts("PASS SC8585 mode rollback, 272 protection/write faults, mode readback and rearm");

	for (int i = 0; i < 5; i++) {
		reset(&cp);
		if (i < 2)
			stuck = i ? 0x80 : 0x40;
		else if (i == 2)
			regs[0x0a] = 0x02;
		else
			bad_read = i == 3 ? 0x0a : 0x0b;
		assert(ops_cp_set_revchg(false, &cp) == (i < 3 ? -EBUSY : -ETIMEDOUT));
		assert(chg_stops == 3 && qb_stops == 3 && writes == 6);
		blocked(&cp);
		assert(ops_cp_set_mode(2, &cp) < 0 && cp.work_mode == -1);
		assert(regs[0x0e] == SC8581_FORWARD_2_1_CHARGER_MODE);
	}
	reset(&cp);
	cp.control_lock = 1;
	fail_at = 1;
	regs[0x15] = 0x80;
	sc8581_quiesce_device(&cp);
	assert(chg_stops == 2 && qb_stops == 2 && !(regs[0x15] & 0x80));
	reset(&cp);
	assert(!ops_cp_set_revchg(true, &cp) && regs[0x0e] == 5);
	assert(!ops_cp_set_revchg(false, &cp) && regs[0x0e] == 1);
	puts("PASS SC8585 independent charge/QB stop, switching readback, finite retries and cleanup");

	reset(&cp);
	cp.ovpgate_en = true;
	cp.ovp_blockers = 1;
	assert(!sc8581_dump_important_regs(&cp, NULL) && !writes);
	sc8581_enforce_gate_off(&cp);
	assert(!writes && !regs[0x0b]);
	regs[0x0b] = 0x08;
	assert(!sc8581_dump_important_regs(&cp, NULL) && !writes);
	sc8581_enforce_gate_off(&cp);
	assert(writes == 1 && !regs[0x0b] && !cp.ovpgate_en);
	cp.ovp_blockers = 0;
	regs[0x0b] = 0x08;
	assert(!sc8581_dump_important_regs(&cp, NULL) && writes == 1);
	sc8581_enforce_gate_off(&cp);
	assert(writes == 2 && !regs[0x0b]);
	regs[0x0b] = 0x08;
	stuck = 0x08;
	sc8581_enforce_gate_off(&cp);
	assert(cp.work_mode == -1 && chg_stops && qb_stops);
	blocked(&cp);
	reset(&cp);
	cp.ovp_blockers = 1;
	assert(ops_cp_device_init(0, &cp) == -EAGAIN && !writes);
	cp.ovp_blockers = 0;
	path_error = -ENOTCONN;
	assert(ops_cp_device_init(0, &cp) == -ENOTCONN && !writes);
	path_error = 0;
	stop_pending = 1;
	assert(ops_cp_device_init(0, &cp) == -EAGAIN && !writes);
	stop_pending = 0;
	reset_error = -EIO;
	assert(ops_cp_device_init(0, &cp) == -EIO);
	assert(ops_cp_set_mode(1, &cp) == -EAGAIN);
	blocked(&cp);
	reset_error = 0;
	assert(!ops_cp_device_init(0, &cp) && cp.chip_ok);
	for (int i = 0; i < 5; i++) {
		reset(&cp);
		fail_at = 1;
		lost_ack = 1;
		int rc = i == 0 ? ops_cp_enable_charge(true, &cp) :
			 i == 1 ? ops_cp_enable_qb(true, &cp) :
			 i == 2 ? ops_cp_set_busovp(12000, &cp) :
			 i == 3 ? ops_cp_enable_busucp(true, &cp) :
				  ops_cp_set_pmid2outuvp_th(1, &cp);
		assert(rc == -EREMOTEIO && !(regs[0x0b] & 0xc0));
		blocked(&cp);
	}
	puts("PASS SC8585 read-only diagnostics, reset guard and uncertain enable/protection writes");
}
