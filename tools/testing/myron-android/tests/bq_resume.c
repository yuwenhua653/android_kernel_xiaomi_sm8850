// SPDX-License-Identifier: GPL-2.0-only
/* Test the gauge's real poll and system-resume callbacks with frozen work. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define NSEC_PER_MSEC 1000000L

typedef uint64_t u64;
#define NSEC_PER_SEC 1000000000L
#define HZ 250
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; };
struct bq_sample { int temp, uv, ua, soc, rm, fcc; };
struct myron_bq {
	struct delayed_work poll;
	struct bq_sample sample;
	u64 refresh_at_ns, last_sample_ns;
	bool confirm, input_changed;
	unsigned int errors;
	bool valid, lock;
	int i2c, psy;
};
struct device { struct myron_bq *data; };
static struct myron_bq gauge;
static struct device dev = { &gauge };
static u64 now;
static bool frozen, fail;
static int reads, changes, expedited, traces;
#define dev_info_ratelimited(dev, ...) do { \
	char line[256]; \
	int count = snprintf(line, sizeof(line), __VA_ARGS__); \
	assert(count > 0 && (size_t)count < sizeof(line)); \
	traces++; \
} while (0)
static unsigned int ticks;
static struct bq_sample next = { .soc = 82, .rm = 5600000, .fcc = 6800000 };
#define dev_get_drvdata(d) ((d)->data)
#define ktime_get_boottime_ns() now
#define system_freezable_wq 1
#define dev_warn(...) ((void)0)
#define dev_info(...) ((void)0)
#define container_of(p, type, field) ((type *)(p))
#define to_delayed_work(p) ((struct delayed_work *)(p))
static void mutex_lock(bool *lock) { assert(!*lock); *lock = true; }
static void mutex_unlock(bool *lock) { assert(*lock); *lock = false; }
static int sample_read(int i2c, struct bq_sample *s)
{
	assert(!frozen && !gauge.lock);
	reads++;
	*s = next;
	return fail ? -EIO : 0;
}
static void power_supply_changed(int psy)
{
	assert(!frozen && !gauge.lock);
	changes++;
}
static void queue_delayed_work(int wq, struct delayed_work *work, unsigned int delay)
{
	assert(!frozen && wq == system_freezable_wq && work == &gauge.poll);
	assert(!ticks);
	ticks = delay;
}
static void mod_delayed_work(int wq, struct delayed_work *work, unsigned int delay)
{
	assert(frozen && wq == system_freezable_wq && work == &gauge.poll);
	assert(ticks && !delay);
	ticks = 0;
	expedited++;
}

/* DRIVER FUNCTIONS */

static void resume_at(u64 time, bool due)
{
	int old_reads = reads, old_changes = changes, old_expedited = expedited;
	unsigned int old_ticks = ticks;

	assert(time >= now);
	now = time;
	frozen = true;
	assert(!bq_resume(&dev));
	assert(!gauge.lock && reads == old_reads && changes == old_changes);
	assert(expedited == old_expedited + due);
	assert(ticks == (due ? 0 : old_ticks));
}

static void thaw_and_poll(unsigned int interval)
{
	frozen = false;
	assert(!ticks && !gauge.lock);
	bq_poll(&gauge.poll.work);
	assert(!gauge.lock && ticks == HZ * interval);
	assert(gauge.refresh_at_ns == now + (u64)interval * NSEC_PER_SEC);
}

int main(void)
{
	/* The initial poll was already queued by probe. */
	resume_at(100ULL * NSEC_PER_SEC, false);
	thaw_and_poll(10);
	assert(changes == 1 && gauge.valid && gauge.sample.soc == 82);
	for (int i = 1; i <= 100; i++)
		resume_at(now + NSEC_PER_SEC / 20, false);
	resume_at(gauge.refresh_at_ns - 1, false);
	resume_at(now + 11ULL * 3600 * NSEC_PER_SEC, true);
	resume_at(now + NSEC_PER_SEC, false);
	assert(gauge.sample.soc == 82);
	next.soc = 70;
	next.rm = 4745000;
	thaw_and_poll(10);
	assert(changes == 2 && gauge.sample.soc == 70 && gauge.sample.rm == 4745000);

	assert(reads == 2 && traces == 1 && gauge.confirm);
	/* A failed read invalidates once. Short wakes cannot bypass backoff. */
	fail = true;
	for (int i = 1; i <= 7; i++) {
		resume_at(gauge.refresh_at_ns - 1, false);
		resume_at(gauge.refresh_at_ns, true);
		thaw_and_poll(1U << (i < 5 ? i : 5));
		assert(!gauge.valid && !gauge.confirm && changes == 3 && traces == 1);
	}
	fail = false;
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(gauge.valid && !gauge.errors && changes == 4);
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(changes == 4 && traces == 1);
	int baseline = reads;
	next.soc = 69;
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(traces == 1 && !gauge.confirm);
	next.fcc = 6460001; /* one unit below a 5 percent change */
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(traces == 1 && !gauge.confirm);
	next.fcc = 6800000;
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(traces == 2 && gauge.confirm);
	next.fcc = 6460000; /* exact threshold */
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(traces == 3 && gauge.confirm);
	for (int i = 0; i < 2; i++) {
		resume_at(gauge.refresh_at_ns, true);
		thaw_and_poll(10);
		assert(traces == 4 && !gauge.confirm);
	}
	next.soc = 72;
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(gauge.sample.soc == 72 && gauge.confirm && traces == 5);
	assert(reads - baseline == 7);
	puts("PASS BQ SOC and FCC step diagnostics, no extra reads or clamping");
	puts("PASS BQ resume: deferred refresh, short wakes, 11h sleep, retry backoff and recovery");
}
