// SPDX-License-Identifier: GPL-2.0
/* Exercise the board transfer entry point with a simulated runtime-PM device. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned int u32;
enum { GSI_ONLY = 1 };
enum { MYRON_I2C_MCA_NATIVE = 4 };
struct i2c_msg { unsigned int addr, len; };
struct dbg_buf_ctxt { int unused; };
struct power {
	int users, ios, reads, resume_error, transfer_error, cancels;
	bool enabled, active, drop_client;
};
struct geni_i2c_dev {
	struct power *dev, *base;
	bool is_le_vm, pm_ctrl_client, prev_cancel_pending, first_xfer_done, is_shared;
	bool shared_lock_uncertain;
	int bus, is_xfer_in_progress, err, dbg_num, se_mode;
	void *cur, *dbg_buf_ptr;
};
struct i2c_adapter { struct geni_i2c_dev *controller; };

#define i2c_get_adapdata(a) ((a)->controller)
#define I2C_LOG_ERR(...) ((void)0)
#define I2C_LOG_DBG(...) ((void)0)
#define geni_capture_start_time(...) 0
#define geni_capture_stop_time(...) ((void)0)
#define atomic_set(p, n) (*(p) = (n))
#define kfree(p) free(p)
#define kcalloc(n, s, flags) calloc(n, s)
#define pm_runtime_enabled(p) ((p)->enabled)
#define pm_runtime_put_noidle(p) (--(p)->users)
#define pm_runtime_put(p) (--(p)->users)
#define pm_runtime_put_autosuspend(p) (--(p)->users)
#define pm_runtime_set_suspended(p) ((p)->active = false)
#define pm_runtime_mark_last_busy(p) ((void)(p))
#define myron_i2c_messages_allowed(bus, msgs, n) ((msgs) && (n) > 0)
#define geni_i2c_prepare(c) 0
#define geni_i2c_lock_bus(c) 0
#define geni_read_reg(base, reg) read_ios(base)
#define geni_i2c_execute_xfer(c, msgs, n) ((c)->dev->transfer_error)
#define geni_i2c_gsi_xfer(adap, msgs, n) ((adap)->controller->dev->transfer_error)

static int pm_runtime_get_if_in_use(struct power *p)
{
	if (!p->active || !p->users)
		return 0;
	p->users++;
	return 1;
}

static int pm_runtime_get_sync(struct power *p)
{
	p->users++;
	if (!p->resume_error)
		p->active = true;
	return p->resume_error;
}

static int read_ios(struct power *p)
{
	if (p->drop_client)
		p->users--;
	p->reads++;
	assert(p->active && p->users > 0);
	return p->ios;
}

static int do_pending_cancel(struct geni_i2c_dev *c)
{
	c->dev->cancels++;
	return -ETIMEDOUT;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct power power = { .enabled = true, .ios = 3 };
	struct geni_i2c_dev controller = {
		.dev = &power, .base = &power, .pm_ctrl_client = true, .se_mode = GSI_ONLY
	};
	struct i2c_adapter adap = { &controller };
	struct i2c_msg msg = { .addr = 0x50, .len = 2 };

	/* A pending cancellation can also touch registers. */
	controller.prev_cancel_pending = true;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EHOSTDOWN);
	assert(!power.cancels && !power.reads && !power.users && !controller.is_xfer_in_progress);
	power.active = true;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EHOSTDOWN);
	power.users = 1;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -ETIMEDOUT);
	assert(power.cancels == 1 && !power.reads && power.users == 1);
	controller.prev_cancel_pending = false;
	power.ios = 0;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -ENXIO);
	assert(power.users == 1 && !controller.is_xfer_in_progress);
	power.ios = 3;
	msg.len = 0;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EINVAL);
	assert(power.users == 1 && !controller.is_xfer_in_progress);
	msg.len = 2;
	power.transfer_error = -EIO;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EIO);
	assert(power.users == 1);
	power.transfer_error = 0;
	power.drop_client = true;
	assert(geni_i2c_xfer(&adap, &msg, 1) == 1);
	assert(!power.users && !controller.is_xfer_in_progress);

	controller.pm_ctrl_client = false;
	power.drop_client = false;
	power.active = false;
	power.resume_error = -EAGAIN;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EAGAIN);
	assert(!power.users && !controller.is_xfer_in_progress);
	power.resume_error = 0;
	assert(geni_i2c_xfer(&adap, &msg, 1) == 1);
	assert(!power.users);
	power.enabled = false;
	assert(geni_i2c_xfer(&adap, &msg, 1) == -EACCES);
	assert(!power.users && !controller.is_xfer_in_progress);
	free(controller.dbg_buf_ptr);
	puts("PASS camera transfer power, cancellation, error cleanup and ordinary I2C");
}
