// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#define CPUFREQ_RELATION_L 0U
#define CPUFREQ_RELATION_H 1U
#define CPUFREQ_RELATION_E 2U
#define CPUFREQ_RELATION_LE CPUFREQ_RELATION_L
#define CPUFREQ_NEED_UPDATE_LIMITS 1U
#define FREQ_QOS_MIN 0
#define FREQ_QOS_MAX 1
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define unlikely(x) (x)
#define clamp_val(v,lo,hi) ((v)<(lo)?(lo):(v)>(hi)?(hi):(v))
#define pr_debug(...) ((void)0)
#define trace_android_vh_cpufreq_resolve_freq(p,f,o) ((void)0)
#define trace_android_vh_cpufreq_target(p,f,o) ((void)0)
#define trace_cpu_frequency_limits(p) ((void)0)
struct cpufreq_frequency_table { unsigned int frequency; };
struct cpufreq_governor { const char *name; };
struct cpufreq_policy {
	unsigned int min, max, cur, cached_target_freq, cached_resolved_idx, cpu, policy;
	int cpuinfo;
	unsigned int constraints[2];
	struct cpufreq_frequency_table *freq_table;
	struct cpufreq_governor *governor;
	bool efficiencies_available;
};
struct cpufreq_policy_data {
	int cpuinfo;
	unsigned int cpu, min, max;
	struct cpufreq_frequency_table *freq_table;
};
struct driver {
	unsigned int flags;
	int (*target)(struct cpufreq_policy *, unsigned int, unsigned int);
	int (*target_index)(struct cpufreq_policy *, unsigned int);
	int (*verify)(struct cpufreq_policy_data *);
	int (*setpolicy)(struct cpufreq_policy *);
};
static struct driver drv, *cpufreq_driver = &drv;
static bool running, disabled;
static unsigned int chosen, expected_cache, expected_idx;
static unsigned int cpufreq_frequency_table_target(struct cpufreq_policy *p,
	unsigned int target, unsigned int min, unsigned int max, unsigned int relation)
{
	unsigned int best = UINT_MAX;
	for (unsigned int i = 0; i < 3; i++) {
		unsigned int f = p->freq_table[i].frequency;
		if (f < min || f > max) continue;
		if (relation == CPUFREQ_RELATION_H) {
			if (f <= target) best = i;
		} else if (f >= target) return i;
	}
	assert(best != UINT_MAX);
	return best;
}
static bool cpufreq_disabled(void) { return disabled; }
static int __target_index(struct cpufreq_policy *p, int idx)
{ (void)p; chosen = idx; return 0; }
static int target_index(struct cpufreq_policy *p, unsigned int idx)
{ (void)p; (void)idx; return 0; }
static int verify(struct cpufreq_policy_data *p) { (void)p; return 0; }
static unsigned int freq_qos_read_value(unsigned int (*c)[2], int which) { return (*c)[which]; }
static void cpufreq_update_pressure(struct cpufreq_policy *p)
{ assert(p->cached_target_freq == expected_cache && p->cached_resolved_idx == expected_idx); }
static void cpufreq_governor_limits(struct cpufreq_policy *p)
{ assert(running && p->cached_target_freq == expected_cache); }
static void cpufreq_stop_governor(struct cpufreq_policy *p) { (void)p; assert(running); running = false; }
static void cpufreq_exit_governor(struct cpufreq_policy *p) { (void)p; assert(!running); }
static int cpufreq_init_governor(struct cpufreq_policy *p)
{ assert(!running && p->cached_target_freq == UINT_MAX); return 0; }
static int cpufreq_start_governor(struct cpufreq_policy *p) { (void)p; running = true; return 0; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct cpufreq_frequency_table table[] = {{300}, {600}, {900}};
	struct cpufreq_governor old = {"old"}, next = {"next"};
	struct cpufreq_policy p = {.min=300, .max=900, .cur=900, .freq_table=table,
		.governor=&old, .constraints={300,600}};
	drv.verify = verify; drv.target_index = target_index;
	assert(cpufreq_driver_resolve_freq(&p, 450) == 600);
	assert(p.cached_target_freq == 600 && p.cached_resolved_idx == 1);
	expected_cache = 600; expected_idx = 1; running = true;
	/* Interleave limits update between governor resolution and fast switch. */
	assert(cpufreq_set_policy(&p, &old, 0) == 0);
	assert(p.min == 300 && p.max == 600 && p.cached_resolved_idx == 1);
	assert(__cpufreq_driver_target(&p, 300, CPUFREQ_RELATION_L) == 0);
	assert(chosen == 0 && p.cached_resolved_idx == 1 && p.cached_target_freq == 600);
	assert(cpufreq_set_policy(&p, &next, 0) == 0);
	assert(running && p.governor == &next && p.cached_target_freq == UINT_MAX);
	/* A torn limit snapshot must honor the thermal maximum. */
	p.min=900; p.max=600;
	assert(cpufreq_driver_resolve_freq(&p, 900) == 600);
	p.freq_table=NULL; p.min=300;
	assert(cpufreq_driver_resolve_freq(&p, 450) == 450 && p.cached_target_freq == 450);
	disabled=true;
	assert(__cpufreq_driver_target(&p, 300, CPUFREQ_RELATION_L) == -ENODEV);
	puts("PASS cpufreq cache: limits/slow target preserve fast-switch cache, governor reset ordering, rounded and thermal-capped targets");
}
