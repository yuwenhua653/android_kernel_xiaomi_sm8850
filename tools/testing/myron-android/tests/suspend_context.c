// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
struct task_struct { bool idle; };
struct sleep_stack_data { int unused; };
static struct task_struct task, *current = &task;
static bool masked, tracing_paused, in_idle;
static int entry, finish_result;
static unsigned int enters, exits, restores, finish_calls;
#define is_idle_task(t) ((t)->idle)
#define WARN_ON(v) assert(!(v))
static bool system_capabilities_finalized(void) { return true; }
static void mte_suspend_enter(void) { assert(!masked); }
static unsigned long local_daif_save(void) { masked = true; return 123; }
static void local_daif_restore(unsigned long f)
{ assert(f == 123 && masked && !tracing_paused && !in_idle); masked = false; }
static void pause_graph_tracing(void) { assert(masked); tracing_paused = true; }
static void unpause_graph_tracing(void) { assert(masked); tracing_paused = false; }
static void ct_cpuidle_enter(void)
{ assert(task.idle && masked && !in_idle); in_idle = true; enters++; }
static void ct_cpuidle_exit(void)
{ assert(task.idle && in_idle); in_idle = false; exits++; }
static int __cpu_suspend_enter(struct sleep_stack_data *s)
{ (void)s; assert(masked && tracing_paused); return entry; }
static void __cpu_suspend_exit(void)
{ assert(masked && !in_idle); restores++; }
static int finisher(unsigned long arg)
{ assert(arg == 42 && masked); finish_calls++; return finish_result; }
/* DRIVER FUNCTIONS */
int main(void)
{
	for (int idle = 0; idle < 2; idle++) {
		task.idle = idle;
		for (int scenario = 0; scenario < 3; scenario++) {
			enters = exits = restores = finish_calls = 0;
			entry = scenario != 0;
			finish_result = scenario == 2 ? -EBUSY : 0;
			int ret = cpu_suspend(42, finisher);
			assert(ret == (scenario == 0 ? 0 : scenario == 1 ? -EOPNOTSUPP : -EBUSY));
			assert(enters == (unsigned int)idle && exits == enters);
			assert(restores == (unsigned int)!entry && finish_calls == (unsigned int)entry);
			assert(!masked && !in_idle && !tracing_paused);
		}
	}
	puts("PASS suspend context: idle/system tasks, resume/zero/error finisher, balanced context and DAIF restore");
}
