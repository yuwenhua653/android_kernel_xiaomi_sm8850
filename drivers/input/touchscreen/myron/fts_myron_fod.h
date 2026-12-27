/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Myron P11U, FT3683 application protocol in TIC mode.
 * Reference: MiCode/vendor_xiaomi_proprietary_touch-driver 8fff10e6622b,
 * p11u/focaltech_3683/focaltech_{core,gesture}.c. Bus and PM are serialized
 * by the parent driver. No firmware, test commands or key injection.
 */
#ifndef FTS_MYRON_FOD_H
#define FTS_MYRON_FOD_H

#define FTS_FOD_CF		0xcf
#define FTS_FOD_ENABLE		0x02
#define FTS_FOD_GESTURE		0x01
#define FTS_FOD_MODE		0xd0
#define FTS_FOD_TAPS		0xd1
#define FTS_FOD_GESTURE_DATA	0xd3
#define FTS_FOD_EVENT		0xe1
#define FTS_FOD_EVENT_LEN	9
#define FTS_FOD_GESTURE_LEN	26
#define FTS_FOD_MAX_IDLE_IRQ	3

struct fts_fod_state {
	u8 saved_cf, saved_taps;
	bool cf_dirty, mode_dirty, taps_dirty, wake;
	bool running, pressed, fault;
	u8 point, idle;
	u16 x, y;
};

static bool fts_fod_dirty(const struct fts_fod_state *f)
{
	return f->wake || f->cf_dirty || f->mode_dirty || f->taps_dirty;
}

/* E1 has its own coordinate system (panel pixels, not V2 subpixels).
 * Ordinary reports, single tap and double tap can never start a scan.
 */
static int fts_fod_decode(const u8 *buf, size_t len, bool *down, u8 *point)
{
	u16 x, y;

	if (len != FTS_FOD_EVENT_LEN)
		return -EMSGSIZE;
	if (buf[1] != 0x26)
		return -ENOMSG;
	if (buf[0] >= FTS_MYRON_POINTS || buf[8] > 1)
		return -EBADMSG;
	x = ((u16)buf[4] << 8) | buf[5];
	y = ((u16)buf[6] << 8) | buf[7];
	/* Sensor area from the P11U DT. UP coordinates can be invalid. */
	if (!buf[8] && (x < 526 || x >= 674 || y < 1956 || y >= 2104))
		return -ERANGE;
	*point = buf[0];
	*down = !buf[8];
	return 0;
}

/* The two routines below are supplied by focaltech_myron.c. */
static void fts_fod_notify(struct fts_myron *ts, bool pressed);
static int fts_fod_wake(struct fts_myron *ts, bool enable);

static int fts_fod_set(struct fts_myron *ts, u8 reg, u8 value)
{
	u8 actual;
	int ret;

	if (reg != FTS_FOD_CF && reg != FTS_FOD_MODE && reg != FTS_FOD_TAPS)
		return -EINVAL;
	ret = fts_write_byte(ts, reg, value);
	if (ret)
		return ret;
	usleep_range(1000, 1100);
	ret = fts_read(ts, reg, &actual, 1);
	if (ret)
		return ret;
	return actual == value ? 0 : -EIO;
}

/* Mark dirty BEFORE a write. Even an unacknowledged write may have reached
 * the controller. Attempt every inverse operation, preserving the first error.
 */
static int fts_fod_leave(struct fts_myron *ts, struct fts_fod_state *f)
{
	int err = 0, ret;

	f->running = false;
	if (f->pressed) {
		f->pressed = false;
		fts_fod_notify(ts, false);
	}
	if (f->wake) {
		ret = fts_fod_wake(ts, false);
		if (!ret)
			f->wake = false;
		else
			err = ret;
	}
	if (f->mode_dirty) {
		ret = fts_fod_set(ts, FTS_FOD_MODE, 0);
		if (!ret)
			f->mode_dirty = false;
		else if (!err)
			err = ret;
	}
	if (f->cf_dirty) {
		ret = fts_fod_set(ts, FTS_FOD_CF, f->saved_cf);
		if (!ret)
			f->cf_dirty = false;
		else if (!err)
			err = ret;
	}
	if (f->taps_dirty) {
		ret = fts_fod_set(ts, FTS_FOD_TAPS, f->saved_taps);
		if (!ret)
			f->taps_dirty = false;
		else if (!err)
			err = ret;
	}
	return err;
}

static int fts_fod_enter(struct fts_myron *ts, struct fts_fod_state *f)
{
	u8 mode, cf;
	int ret;

	if (f->running)
		return 0;
	if (fts_fod_dirty(f) || f->fault)
		return -EBUSY;

	ret = fts_read(ts, FTS_FOD_MODE, &mode, 1);
	if (ret)
		return ret;
	ret = fts_read(ts, FTS_FOD_CF, &cf, 1);
	if (ret)
		return ret;
	/* No ownership of pre-existing gesture mode or ATTN overrides. */
	if (mode || (cf & 0xc3))
		return -EBUSY;
	ret = fts_read(ts, FTS_FOD_TAPS, &f->saved_taps, 1);
	if (ret)
		return ret;

	f->saved_cf = cf;
	f->cf_dirty = true;
	ret = fts_fod_set(ts, FTS_FOD_CF, cf | FTS_FOD_ENABLE);
	if (ret)
		goto rollback;
	ret = fts_fod_wake(ts, true);
	if (ret)
		goto rollback;
	f->wake = true;

	/* Only the FOD gesture. Never turn on single or double tap. */
	f->taps_dirty = true;
	ret = fts_fod_set(ts, FTS_FOD_TAPS, 0);
	if (ret)
		goto rollback;
	f->mode_dirty = true;
	ret = fts_fod_set(ts, FTS_FOD_MODE, 1);
	if (ret)
		goto rollback;
	ret = fts_fod_set(ts, FTS_FOD_CF, cf | FTS_FOD_ENABLE | FTS_FOD_GESTURE);
	if (ret)
		goto rollback;

	f->running = true;
	f->idle = 0;
	return 0;
rollback:
	fts_fod_leave(ts, f);
	return ret;
}

/* Caller already drained the regular 0x01 interrupt report and validated
 * the session. Verify all transfer CRCs before publishing even one edge.
 */
static int fts_fod_irq(struct fts_myron *ts, struct fts_fod_state *f)
{
	u8 e1[FTS_FOD_EVENT_LEN], gesture[FTS_FOD_GESTURE_LEN], mode, point;
	bool down;
	int ret;

	if (!f->running || f->fault)
		return -EPIPE;
	ret = fts_read(ts, FTS_FOD_EVENT, e1, sizeof(e1));
	if (ret)
		return ret;
	ret = fts_read(ts, FTS_FOD_MODE, &mode, 1);
	if (ret || mode != 1)
		return ret ? ret : -EIO;
	ret = fts_read(ts, FTS_FOD_GESTURE_DATA, gesture, sizeof(gesture));
	if (ret)
		return ret;

	ret = fts_fod_decode(e1, sizeof(e1), &down, &point);
	if (ret == -ENOMSG || (!ret && !f->pressed && !down))
		return ++f->idle >= FTS_FOD_MAX_IDLE_IRQ ? -EPROTO : 0;
	if (ret)
		return ret;
	if (f->pressed && f->point != point)
		return -EPROTO;
	if (f->pressed == down)
		return ++f->idle >= FTS_FOD_MAX_IDLE_IRQ ? -EPROTO : 0;
	f->idle = 0;
	f->point = point;
	f->x = down ? ((u16)e1[4] << 8) | e1[5] : 0;
	f->y = down ? ((u16)e1[6] << 8) | e1[7] : 0;
	f->pressed = down;
	fts_fod_notify(ts, down);
	return 0;
}
#endif
