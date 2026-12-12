// SPDX-License-Identifier: GPL-2.0-only
/* Test the gauge's real poll and system-resume callbacks with frozen work. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint64_t u64;
#define NSEC_PER_SEC 1000000000L
#define HZ 250
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; };
struct bq_sample { int temp, uv, ua, soc, rm, fcc; };
struct myron_bq {
	struct delayed_work poll;
	struct bq_sample sample;
	u64 refresh_at_ns;
	unsigned int errors;
	bool valid, lock;
	int i2c, psy;
};
struct device { struct myron_bq *data; };
static struct myron_bq gauge;
static struct device dev = { &gauge };
static u64 now;
static bool frozen, fail;
static int reads, changes, expedited;
static unsigned int ticks;
static struct bq_sample next = { .soc = 82, .rm = 5600000 };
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

	/* A failed read invalidates once. Short wakes cannot bypass backoff. */
	fail = true;
	for (int i = 1; i <= 7; i++) {
		resume_at(gauge.refresh_at_ns - 1, false);
		resume_at(gauge.refresh_at_ns, true);
		thaw_and_poll(1U << (i < 5 ? i : 5));
		assert(!gauge.valid && changes == 3);
	}
	fail = false;
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(gauge.valid && !gauge.errors && changes == 4);
	resume_at(gauge.refresh_at_ns, true);
	thaw_and_poll(10);
	assert(changes == 4);
	puts("PASS BQ resume: deferred refresh, short wakes, 11h sleep, retry backoff and recovery");
}
