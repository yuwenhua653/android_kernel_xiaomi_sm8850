// SPDX-License-Identifier: GPL-2.0-only
#include <errno.h>
#include <assert.h>
#include <stdio.h>
#define EPROBE_DEFER 517
struct platform_device { int dev; };
#define dev_err_probe(dev, ret, ...) (ret)
static int loads, removals, result;
static int hdd_driver_load(void) { loads++; return result; }
static void hdd_driver_unload(void) { removals++; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct platform_device pdev = {};
	result = -EAGAIN;
	assert(hdd_peach_probe(&pdev) == -EPROBE_DEFER);
	result = -ETIMEDOUT;
	assert(hdd_peach_probe(&pdev) == -ETIMEDOUT);
	result = 0;
	assert(hdd_peach_probe(&pdev) == 0);
	hdd_peach_remove(&pdev);
	assert(loads == 3 && removals == 1);
	puts("PASS Peach client probe, supplier deferral, original firmware error and removal");
}
