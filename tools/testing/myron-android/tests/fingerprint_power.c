/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#define FUNC_ENTRY() ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err(...) ((void)0)
#define IS_ERR_OR_NULL(p) (!(p) || (intptr_t)(p) < 0)
struct regulator { int unused; };
struct fp_vreg { bool enable, IsGpio, optional_absent; struct regulator *mRegulator; int mPwrGpio; };
static int enable_error, disable_error, enables, disables;
static int regulator_enable(struct regulator *r) { assert(r); enables++; return enable_error; }
static int regulator_disable(struct regulator *r) { assert(r); disables++; return disable_error; }
static int regulator_get_voltage(struct regulator *r) { assert(r); return 3300000; }
static bool gpio_is_valid(int g) { return g >= 0; }
static int gpio_calls, gpio_fail_at;
static int gpio_direction_output(int g, int v) { assert(g>=0); return ++gpio_calls == gpio_fail_at ? -EIO : 0; }
#define mdelay(x) ((void)0)
/* DRIVER FUNCTIONS */
int main(void)
{
 struct regulator r;
 struct fp_vreg v={.mRegulator=&r};
 enable_error=-EPERM;
 assert(fp_power_on(&v)==-EPERM && !v.enable && enables==1);
 enable_error=0;
 assert(!fp_power_on(&v) && v.enable);
 assert(!fp_power_on(&v) && enables==2);
 disable_error=-EIO;
 assert(fp_power_off(&v)==-EIO && v.enable && disables==1);
 disable_error=0;
 assert(!fp_power_off(&v) && !v.enable);
 assert(!fp_power_off(&v) && disables==2);
 v.mRegulator=NULL;
 assert(fp_power_on(&v)==-ENXIO && fp_power_off(&v)==-ENXIO);
 v.mRegulator=(void *)(intptr_t)-517;
 assert(fp_power_on(&v)==-ENXIO);
 v=(struct fp_vreg){.optional_absent=true};
 assert(!fp_power_on(&v) && !fp_power_off(&v) && !v.enable);
 v.IsGpio=true;
 v.mPwrGpio=-EINVAL;
 assert(!fp_power_on(&v) && !fp_power_off(&v) && !gpio_calls && !v.enable);
 v.optional_absent=false;
 assert(fp_power_on(&v)==-ENXIO && fp_power_off(&v)==-ENXIO);
 v.mPwrGpio=10;
 gpio_fail_at=1;
 assert(fp_power_on(&v)==-EIO && !v.enable && gpio_calls==1);
 gpio_fail_at=3;
 assert(fp_power_on(&v)==-EIO && !v.enable && gpio_calls==3);
 assert(!fp_power_on(&v) && v.enable && gpio_calls==5);
 gpio_fail_at=6;
 assert(fp_power_off(&v)==-EIO && v.enable);
 assert(!fp_power_off(&v) && !v.enable);
 puts("PASS fingerprint supply failure propagation, acknowledged state and absent/deferred optional supplies");
}
