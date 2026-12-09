/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#define RPMH_REGULATOR_LEVEL_RETENTION 16
#define dev_err(...) ((void)0)
struct clk { int enabled; };
struct icc_path { int peak; };
struct cam_cc_runtime { struct clk *iface; struct icc_path *path; bool iface_enabled; };
struct device { struct cam_cc_runtime *access; };
static char ops[64];
static int count, voltage, fail;
static void op(char c) { ops[count++] = c; ops[count] = 0; }
static void *dev_get_drvdata(struct device *d) { return d->access; }
static void pm_runtime_disable(struct device *d) { op('D'); }
static int canoe_set_access_level(unsigned int v)
{
	op(v ? 'V' : 'v');
	if (fail == (v ? 1 : 5)) return -EIO;
	voltage = v;
	return 0;
}
static int icc_set_bw(struct icc_path *p, int ab, int ib)
{
	assert(!ab);
	op(ib ? 'B' : 'b');
	if (fail == (ib ? 2 : 4)) return -EAGAIN;
	p->peak = ib;
	return 0;
}
static int clk_prepare_enable(struct clk *c)
{
	op('C');
	if (fail == 3) return -ENODEV;
	assert(voltage && !c->enabled);
	c->enabled = 1;
	return 0;
}
static void clk_disable_unprepare(struct clk *c)
{
	op('c'); assert(c->enabled); c->enabled = 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct clk clk = {};
	struct icc_path path = {};
	struct cam_cc_runtime access = { &clk, &path };
	struct device dev = { &access };
	assert(!cam_cc_runtime_resume(&dev));
	assert(!strcmp(ops, "VBC") && voltage == 16 && path.peak && clk.enabled);
	assert(!cam_cc_runtime_suspend(&dev));
	assert(!strcmp(ops, "VBCcbv") && !voltage && !path.peak && !clk.enabled);
	for (fail = 1; fail <= 3; fail++) {
		count = 0;
		assert(cam_cc_runtime_resume(&dev) < 0);
		assert(!voltage && !path.peak && !clk.enabled);
		assert(!strcmp(ops, fail == 1 ? "V" : fail == 2 ? "VBv" : "VBCbv"));
	}
	fail = 0; count = 0;
	assert(!cam_cc_runtime_resume(&dev));
	for (fail = 4; fail <= 5; fail++) {
		count = 0;
		assert(cam_cc_runtime_suspend(&dev) < 0);
		assert(voltage && path.peak && clk.enabled);
		assert(!strcmp(ops, fail == 4 ? "cbC" : "cbvBC"));
	}
	fail = 0;
	assert(!cam_cc_runtime_suspend(&dev));
	assert(!voltage && !path.peak && !clk.enabled);
	count = 0;
	cam_cc_runtime_cleanup(&dev);
	assert(!strcmp(ops, "Dbv") && !access.iface_enabled);
	assert(!cam_cc_runtime_resume(&dev));
	count = 0;
	cam_cc_runtime_cleanup(&dev);
	assert(!strcmp(ops, "Dcbv") && !voltage && !path.peak &&
	       !clk.enabled && !access.iface_enabled);
	puts("PASS CAMCC access voltage/bandwidth/clock ordering, supplier failures and suspend rollback");
}
