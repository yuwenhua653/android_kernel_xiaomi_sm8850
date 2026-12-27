// SPDX-License-Identifier: GPL-2.0-only
/* Control the bus, not the state machine: all driver code is included below. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "fts_myron_frame.h"

enum injection { OK, TIMEOUT, WRITE_REACHED, BAD_CRC, BAD_VALUE };
enum { WAKE_ON = 0x200, WAKE_OFF };
#define WR(r) (0x100 | (r))
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

struct fts_myron {
	u8 regs[256], e1[9];
	bool wake, pressed;
	unsigned int edges, n;
	int calls[64];
	enum injection fail[64];
};

static int fts_read(struct fts_myron *ts, u8 reg, u8 *dest, size_t len);
static int fts_write_byte(struct fts_myron *ts, u8 reg, u8 value);
static void usleep_range(int lo, int hi)
{
	assert(lo == 1000 && hi == 1100);
}

#include "fts_myron_fod.h"

static const int arm[] = {
	0xd0, 0xcf, 0xd1, WR(0xcf), 0xcf, WAKE_ON, WR(0xd1), 0xd1,
	WR(0xd0), 0xd0, WR(0xcf), 0xcf
};
static const int disarm[] = {
	WAKE_OFF, WR(0xd0), 0xd0, WR(0xcf), 0xcf, WR(0xd1), 0xd1
};
static const int irq[] = { 0xe1, 0xd0, 0xd3 };

static enum injection record(struct fts_myron *ts, int op)
{
	assert(ts->n < COUNT(ts->calls));
	ts->calls[ts->n] = op;
	return ts->fail[ts->n++];
}

static void reset_trace(struct fts_myron *ts)
{
	ts->n = 0;
	memset(ts->fail, 0, sizeof(ts->fail));
}

static void expect_ops(struct fts_myron *ts, const int *ops, size_t len)
{
	assert(ts->n == len && !memcmp(ops, ts->calls, len * sizeof(*ops)));
}

static int fts_read(struct fts_myron *ts, u8 reg, u8 *dest, size_t len)
{
	enum injection fail = record(ts, reg);

	if (reg == 0xe1) {
		assert(len == sizeof(ts->e1));
		memcpy(dest, ts->e1, len);
	} else if (reg == 0xd3) {
		assert(len == 26);
		memset(dest, 0x26, len); /* Gesture content cannot synthesize E1. */
	} else {
		assert(len == 1 && (reg == 0xd0 || reg == 0xd1 || reg == 0xcf));
		*dest = ts->regs[reg];
	}
	/* Even a valid-looking payload must be discarded on a transport error. */
	if (fail == TIMEOUT) return -ETIMEDOUT;
	if (fail == BAD_CRC) return -EBADMSG;
	if (fail == BAD_VALUE) *dest ^= 0x80;
	else assert(!fail);
	return 0;
}

static int fts_write_byte(struct fts_myron *ts, u8 reg, u8 value)
{
	enum injection fail = record(ts, WR(reg));

	assert(reg == 0xd0 || reg == 0xd1 || reg == 0xcf);
	if (reg == 0xcf) assert(!((ts->regs[reg] ^ value) & 0xfc));
	if (reg == 0xd0 && value) {
		assert(value == 1 && ts->wake && !ts->regs[0xd1]);
		assert((ts->regs[0xcf] & 3) == 2);
	}
	if (fail == TIMEOUT) return -ETIMEDOUT;
	ts->regs[reg] = value;
	if (fail == WRITE_REACHED) return -EREMOTEIO;
	assert(!fail);
	return 0;
}

static int fts_fod_wake(struct fts_myron *ts, bool enable)
{
	enum injection fail = record(ts, enable ? WAKE_ON : WAKE_OFF);

	assert(enable != ts->wake);
	if (fail == TIMEOUT) return -ETIMEDOUT;
	assert(!fail);
	ts->wake = enable;
	return 0;
}

static void fts_fod_notify(struct fts_myron *ts, bool pressed)
{
	assert(ts->pressed != pressed);
	ts->pressed = pressed;
	ts->edges++;
}

static void event(u8 *e, u8 id, u8 code, u16 x, u16 y, u8 up)
{
	u8 raw[] = { id, code, 0xaa, 0x55, x >> 8, x & 255, y >> 8, y & 255, up };
	memcpy(e, raw, sizeof(raw));
}

static void decode(void)
{
	u8 e[9], point = 0xff;
	bool down = false;
	const u16 xs[] = {0, 525, 526, 673, 674, 65535};
	const u16 ys[] = {0, 1955, 1956, 2103, 2104, 65535};

	event(e, 0, 0x26, 600, 2030, 0);
	for (size_t n = 0; n <= 26; n++)
		if (n != 9)
			assert(fts_fod_decode(e, n, &down, &point) == -EMSGSIZE);
	for (int v = 0; v < 256; v++) {
		event(e, 0, v, 600, 2030, 0);
		if (v != 0x26) assert(fts_fod_decode(e, 9, &down, &point) == -ENOMSG);
		event(e, v, 0x26, 600, 2030, 0);
		if (v >= 10) assert(fts_fod_decode(e, 9, &down, &point) == -EBADMSG);
		event(e, 0, 0x26, 600, 2030, v);
		if (v > 1) assert(fts_fod_decode(e, 9, &down, &point) == -EBADMSG);
	}
	assert(!down && point == 0xff);
	for (int id = 0; id < 10; id++) {
		for (size_t x = 0; x < COUNT(xs); x++) {
			for (size_t y = 0; y < COUNT(ys); y++) {
				bool inside = (x == 2 || x == 3) && (y == 2 || y == 3);
				event(e, id, 0x26, xs[x], ys[y], 0);
				point = 0xff;
				down = false;
				assert(fts_fod_decode(e, 9, &down, &point) == (inside ? 0 : -ERANGE));
				assert(down == inside && point == (inside ? id : 0xff));
				e[8] = 1;
				assert(!fts_fod_decode(e, 9, &down, &point) && !down && point == id);
			}
		}
	}
	puts("PASS P11U E1 length, event tags, 10 point IDs, ROI boundaries and invalid UP coordinates");
}

static void ownership(void)
{
	for (int v = 0; v < 256; v++) {
		struct fts_myron ts = { 0 };
		struct fts_fod_state f = { 0 };

		if (v != 0xcf && v != 0xd0 && v != 0xd1)
			assert(fts_fod_set(&ts, v, 1) == -EINVAL && !ts.n);
		ts.regs[0xd1] = v;
		ts.regs[0xcf] = v;
		if (v & 0xc3) {
			assert(fts_fod_enter(&ts, &f) == -EBUSY);
			expect_ops(&ts, arm, 2);
			assert(!fts_fod_dirty(&f) && ts.regs[0xcf] == v);
		}
		reset_trace(&ts);
		ts.regs[0xcf] = v & 0x3c;
		if (v) {
			ts.regs[0xd0] = v;
			assert(fts_fod_enter(&ts, &f) == -EBUSY);
			expect_ops(&ts, arm, 2);
			assert(ts.regs[0xd0] == v && !fts_fod_dirty(&f));
			ts.regs[0xd0] = 0;
		}
		reset_trace(&ts);
		assert(!fts_fod_enter(&ts, &f));
		assert(!fts_fod_enter(&ts, &f));
		expect_ops(&ts, arm, COUNT(arm));
		assert(ts.regs[0xcf] == ((v & 0x3c) | 3) && !ts.regs[0xd1]);
		assert(f.running && ts.wake && ts.regs[0xd0] == 1);
		reset_trace(&ts);
		assert(!fts_fod_leave(&ts, &f) && !fts_fod_leave(&ts, &f));
		expect_ops(&ts, disarm, COUNT(disarm));
		assert(!f.running && !fts_fod_dirty(&f) && !ts.wake && !ts.regs[0xd0]);
		assert(ts.regs[0xcf] == (v & 0x3c) && ts.regs[0xd1] == v);
		assert(!ts.edges);
	}
	puts("PASS P11U ownership, forbidden register access, interrupt wake order and restoration");
}

static struct fts_myron fresh(void)
{
	struct fts_myron ts = { 0 };
	ts.regs[0xcf] = 0x3c;
	ts.regs[0xd1] = 0xa5;
	event(ts.e1, 9, 0x26, 600, 2030, 0);
	return ts;
}

static void restored(struct fts_myron *ts, struct fts_fod_state *f)
{
	assert(!ts->wake && !f->running && !f->pressed && !ts->pressed && !fts_fod_dirty(f));
	assert(!ts->regs[0xd0] && ts->regs[0xd1] == 0xa5 && ts->regs[0xcf] == 0x3c);
}

static int error_for(enum injection fail)
{
	switch (fail) {
	case TIMEOUT: return -ETIMEDOUT;
	case WRITE_REACHED: return -EREMOTEIO;
	case BAD_CRC: return -EBADMSG;
	case BAD_VALUE: return -EIO;
	default: assert(0); return 0;
	}
}

static bool applies(int op, enum injection fail)
{
	if (fail == TIMEOUT) return true;
	if (op >= WAKE_ON) return false;
	return op >= WR(0) ? fail == WRITE_REACHED : fail == BAD_CRC || fail == BAD_VALUE;
}

static void enter_errors(void)
{
	for (size_t step = 0; step < COUNT(arm); step++) {
		for (enum injection failure = TIMEOUT; failure <= BAD_VALUE; failure++) {
			if (!applies(arm[step], failure) || (failure == BAD_VALUE && step < 3))
				continue;
			struct fts_myron ts = fresh();
			struct fts_fod_state f = { 0 };
			ts.fail[step] = failure;
			assert(fts_fod_enter(&ts, &f) == error_for(failure));
			assert(ts.n > step && !ts.edges);
			assert(!memcmp(ts.calls, arm, (step + 1) * sizeof(int)));
			restored(&ts, &f);
			reset_trace(&ts);
			assert(!fts_fod_enter(&ts, &f));
			assert(!fts_fod_leave(&ts, &f));
			restored(&ts, &f);
		}
	}
}

static void leave_errors(void)
{
	for (size_t step = 0; step < COUNT(disarm); step++) {
		for (enum injection failure = TIMEOUT; failure <= BAD_VALUE; failure++) {
			if (!applies(disarm[step], failure)) continue;
			struct fts_myron ts = fresh();
			struct fts_fod_state f = { 0 };
			assert(!fts_fod_enter(&ts, &f));
			assert(!fts_fod_irq(&ts, &f) && ts.edges == 1);
			reset_trace(&ts);
			ts.fail[step] = failure;
			assert(fts_fod_leave(&ts, &f) == error_for(failure));
			assert(!f.pressed && !f.running && ts.edges == 2);
			assert(f.wake == (step == 0) && ts.wake == f.wake);
			assert(f.mode_dirty == (step == 1 || step == 2));
			assert(f.cf_dirty == (step == 3 || step == 4));
			assert(f.taps_dirty == (step == 5 || step == 6));
			reset_trace(&ts);
			assert(fts_fod_enter(&ts, &f) == -EBUSY && !ts.n);
			assert(!fts_fod_leave(&ts, &f));
			assert(ts.n == (step ? 2 : 1) && ts.edges == 2);
			restored(&ts, &f);
		}
		/* An entry failure outranks a second error during its unwinding. */
		struct fts_myron ts = fresh();
		struct fts_fod_state f = { 0 };
		ts.fail[COUNT(arm) - 1] = BAD_CRC;
		ts.fail[COUNT(arm) + step] = TIMEOUT;
		assert(fts_fod_enter(&ts, &f) == -EBADMSG && fts_fod_dirty(&f));
		reset_trace(&ts);
		assert(!fts_fod_leave(&ts, &f));
		restored(&ts, &f);
	}
	struct fts_myron ts = fresh();
	struct fts_fod_state f = { 0 };
	assert(!fts_fod_enter(&ts, &f));
	reset_trace(&ts);
	ts.fail[0] = TIMEOUT;
	ts.fail[2] = BAD_CRC;
	ts.fail[4] = BAD_VALUE;
	ts.fail[6] = BAD_CRC;
	assert(fts_fod_leave(&ts, &f) == -ETIMEDOUT);
	expect_ops(&ts, disarm, COUNT(disarm));
	assert(f.wake && f.mode_dirty && f.cf_dirty && f.taps_dirty);
	reset_trace(&ts);
	assert(!fts_fod_leave(&ts, &f));
	restored(&ts, &f);
	puts("PASS P11U arm, disarm, lost ACK, CRC, readback, wake failure, rollback and retry");
}

static void irq_errors(void)
{
	for (int up = 0; up <= 1; up++) {
		for (size_t i = 0; i < COUNT(irq); i++) {
			for (int n = 0; n < 2; n++) {
				struct fts_myron ts = fresh();
				struct fts_fod_state f = { 0 };
				assert(!fts_fod_enter(&ts, &f));
				if (up) {
					assert(!fts_fod_irq(&ts, &f));
					event(ts.e1, 9, 0x26, 0xffff, 0xffff, 1);
				}
				reset_trace(&ts);
				ts.fail[i] = n ? BAD_CRC : TIMEOUT;
				assert(fts_fod_irq(&ts, &f) == (n ? -EBADMSG : -ETIMEDOUT));
				expect_ops(&ts, irq, i + 1);
				assert(f.pressed == up && ts.edges == (unsigned int)up);
				reset_trace(&ts);
				assert(!fts_fod_irq(&ts, &f));
				expect_ops(&ts, irq, COUNT(irq));
				assert(f.pressed != up && ts.edges == (unsigned int)up + 1);
				assert(!fts_fod_leave(&ts, &f));
				restored(&ts, &f);
			}
		}
	}
}

static void edges(void)
{
	struct fts_myron ts = fresh();
	struct fts_fod_state f = { .fault = true };
	assert(fts_fod_enter(&ts, &f) == -EBUSY && !ts.n);
	assert(fts_fod_irq(&ts, &f) == -EPIPE && !ts.n);
	f.fault = false;
	assert(fts_fod_irq(&ts, &f) == -EPIPE && !ts.n);
	assert(!fts_fod_enter(&ts, &f));
	reset_trace(&ts);
	f.fault = true;
	assert(fts_fod_irq(&ts, &f) == -EPIPE && !ts.n);
	f.fault = false;
	ts.regs[0xd0] = 0;
	assert(fts_fod_irq(&ts, &f) == -EIO && !ts.edges);
	expect_ops(&ts, irq, 2);
	ts.regs[0xd0] = 1;
	event(ts.e1, 9, 0x26, 1, 2, 0);
	assert(fts_fod_irq(&ts, &f) == -ERANGE && !ts.edges);
	event(ts.e1, 9, 0x26, 1, 2, 1);
	assert(!fts_fod_irq(&ts, &f) && !ts.edges);
	assert(!fts_fod_irq(&ts, &f) && !ts.edges);
	assert(fts_fod_irq(&ts, &f) == -EPROTO && !ts.edges);
	assert(!fts_fod_leave(&ts, &f));
	reset_trace(&ts);
	assert(!fts_fod_enter(&ts, &f) && !f.idle);
	event(ts.e1, 9, 0x26, 526, 2103, 0);
	assert(!fts_fod_irq(&ts, &f) && f.pressed && ts.edges == 1);
	event(ts.e1, 2, 0x26, 0, 0, 1);
	assert(fts_fod_irq(&ts, &f) == -EPROTO && f.pressed && ts.edges == 1);
	event(ts.e1, 2, 0x26, 600, 2030, 0);
	assert(fts_fod_irq(&ts, &f) == -EPROTO && f.pressed && ts.edges == 1);
	event(ts.e1, 9, 0x26, 600, 2030, 0);
	assert(!fts_fod_irq(&ts, &f) && f.idle == 1);
	assert(!fts_fod_irq(&ts, &f) && f.idle == 2);
	assert(fts_fod_irq(&ts, &f) == -EPROTO && ts.edges == 1);
	assert(!fts_fod_leave(&ts, &f) && ts.edges == 2);
	reset_trace(&ts);
	assert(!fts_fod_enter(&ts, &f));
	event(ts.e1, 9, 0x24, 600, 2030, 0);
	assert(!fts_fod_irq(&ts, &f));
	ts.e1[1] = 0x25;
	assert(!fts_fod_irq(&ts, &f) && ts.edges == 2);
	ts.e1[1] = 0x26;
	assert(!fts_fod_irq(&ts, &f) && !f.idle && ts.edges == 3);
	ts.e1[8] = 2;
	assert(fts_fod_irq(&ts, &f) == -EBADMSG && f.pressed && ts.edges == 3);
	event(ts.e1, 9, 0x26, 0xffff, 0xffff, 1);
	assert(!fts_fod_irq(&ts, &f) && !f.pressed && ts.edges == 4);
	ts.e1[1] = 0;
	assert(!fts_fod_irq(&ts, &f) && !fts_fod_irq(&ts, &f));
	assert(fts_fod_irq(&ts, &f) == -EPROTO && ts.edges == 4);
	assert(!fts_fod_leave(&ts, &f) && ts.edges == 4);
	restored(&ts, &f);
	puts("PASS P11U IRQ CRC, owner tracking, stray UP, duplicate and non-FOD suppression");
}

int main(void)
{
	decode();
	ownership();
	enter_errors();
	leave_errors();
	irq_errors();
	edges();
}
