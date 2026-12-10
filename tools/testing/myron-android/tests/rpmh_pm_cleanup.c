// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
struct notifier_block { int (*notifier_call)(void); };
struct device { bool runtime, registered; };
struct rsc_drv { struct notifier_block genpd_nb; };
static unsigned int fail_at, step, cleanup_count, cpu_unregisters;
static struct { void (*fn)(void *); void *data; } actions[4];
static int rpmh_rsc_pd_callback(void) { return 0; }
static void runtime_disable(void *data)
{ struct device *d=data; assert(d->runtime && !d->registered); d->runtime=false; }
static int devm_pm_runtime_enable(struct device *d)
{
	if (++step == fail_at) return -ENOMEM;
	d->runtime=true;
	actions[cleanup_count].fn=runtime_disable;
	actions[cleanup_count++].data=d;
	return 0;
}
static int dev_pm_genpd_add_notifier(struct device *d, struct notifier_block *nb)
{
	assert(d->runtime && nb->notifier_call == rpmh_rsc_pd_callback);
	if (++step == fail_at) return -EINVAL;
	d->registered=true; return 0;
}
static void dev_pm_genpd_remove_notifier(struct device *d)
{ assert(d->runtime && d->registered); d->registered=false; }
static int devm_add_action_or_reset(struct device *d, void (*fn)(void *), void *data)
{
	(void)d;
	if (++step == fail_at) { fn(data); return -ENOMEM; }
	actions[cleanup_count].fn=fn;
	actions[cleanup_count++].data=data;
	return 0;
}
static void cpu_pm_unregister_notifier(void *data) { assert(data); cpu_unregisters++; }
/* DRIVER FUNCTIONS */
int main(void)
{
	for (unsigned int failure=0; failure<=3; failure++) {
		struct device d={0}; struct rsc_drv drv={0};
		fail_at=failure; step=cleanup_count=0;
		int ret=rpmh_rsc_pd_attach(&drv, &d);
		assert((ret < 0) == (failure != 0));
		if (!failure) assert(d.runtime && d.registered);
		/* Model devres release on probe failure, child failure, or detach. */
		while (cleanup_count) {
			cleanup_count--;
			actions[cleanup_count].fn(actions[cleanup_count].data);
		}
		assert(!d.runtime && !d.registered);
	}
	rpmh_rsc_cpu_pm_unregister(&cpu_unregisters);
	assert(cpu_unregisters == 1);
	puts("PASS RPMh PM cleanup: allocation/registration/action failure and detach drain notifier before runtime PM");
}
