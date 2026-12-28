/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Nezha camera task demand accounting. P1 policy reference:
 * JohnTheFarm3r/android_kernel_xiaomi_nezha d0275a26d614.
 * No callback into mi_cam, no global frequency or idle override.
 */
#ifndef NEZHA_CAM_WALT_H
#define NEZHA_CAM_WALT_H

#include <linux/cred.h>
#include <linux/math64.h>
#include <linux/moduleparam.h>
#include <linux/sched/signal.h>
#include <linux/seqlock.h>
#include <linux/timekeeping.h>

struct nezha_cam_slot {
	struct pid *owner;
	u64 expires, epoch;
};

struct nezha_cam_sample {
	u64 epoch, time, cycles, stalls;
	pid_t tid;
};

struct nezha_cam_cpu {
	struct nezha_cam_sample prev;
	u64 samples, adjusted;
};

static DEFINE_PER_CPU(struct nezha_cam_cpu, nezha_cam_cpu_data);
static DEFINE_RAW_SPINLOCK(nezha_cam_lock);
static seqcount_t nezha_cam_seq = SEQCNT_ZERO(nezha_cam_seq);
static struct nezha_cam_slot nezha_cam_slots[2];
static u64 nezha_cam_serial;
static bool nezha_cam_live;

extern bool nezha_camera_amu_local(u64 *cycles, u64 *stalls);
void nezha_walt_camera_lease(unsigned int slot, u64 until);

/*
 * 0 = CRM and 1 = explicit device ioctl. The only grant target is current.
 * mi_cam holds the struct pid reference until after this slot is revoked.
 * Readers compare the pointer without following it. No spin or sleep in
 * the rq path if an update races a sample.
 */
void nezha_walt_camera_lease(unsigned int slot, u64 until)
{
	struct nezha_cam_slot *s;
	struct pid *owner = NULL;
	unsigned long flags;
	u64 now;

	if (slot >= ARRAY_SIZE(nezha_cam_slots))
		return;
	if (until) {
		if (__kuid_val(current_uid()) != 1047 ||
		    __kuid_val(current_euid()) != 1047)
			return;
		owner = task_tgid(current);
	}
	s = &nezha_cam_slots[slot];
	raw_spin_lock_irqsave(&nezha_cam_lock, flags);
	now = ktime_get_boottime_ns();
	raw_write_seqcount_begin(&nezha_cam_seq);
	if (s->owner != owner || now >= s->expires)
		s->epoch = ++nezha_cam_serial;
	s->expires = min_t(u64, until, now + 5 * NSEC_PER_SEC);
	s->owner = owner;
	WRITE_ONCE(nezha_cam_live, nezha_cam_slots[0].owner ||
				   nezha_cam_slots[1].owner);
	raw_write_seqcount_end(&nezha_cam_seq);
	raw_spin_unlock_irqrestore(&nezha_cam_lock, flags);
}
EXPORT_SYMBOL_GPL(nezha_walt_camera_lease);

static u64 nezha_cam_epoch_for(struct pid *tgid)
{
	unsigned int i, seq = raw_seqcount_begin(&nezha_cam_seq);
	u64 epoch = 0;

	for (i = 0; i < ARRAY_SIZE(nezha_cam_slots); ++i) {
		struct nezha_cam_slot *s = &nezha_cam_slots[i];

		if (s->owner == tgid && ktime_get_boottime_ns() < s->expires) {
			epoch = s->epoch;
			break;
		}
	}
	return read_seqcount_retry(&nezha_cam_seq, seq) ? 0 : epoch;
}

/* Conservative 10% bound. Never change busy time, cpufreq or idle policy. */
static unsigned int nezha_cam_ratio(const struct nezha_cam_sample *prev,
				   const struct nezha_cam_sample *now, u64 start)
{
	u64 cycles, stalls;

	if (prev->epoch != now->epoch || prev->tid != now->tid ||
	    !start || prev->time != start || now->time <= start ||
	    !prev->cycles || !prev->stalls ||
	    now->cycles <= prev->cycles || now->stalls <= prev->stalls)
		return 0;
	cycles = now->cycles - prev->cycles;
	stalls = now->stalls - prev->stalls;
	if (stalls >= cycles || stalls > U64_MAX / 100)
		return 0;
	return min_t(u64, div64_u64(stalls * 100, cycles), 10);
}

/*
 * android_rvh_schedule charges prev before picking next. PICK gives us a
 * local starting sample even for camera threads shorter than one tick.
 * Only charge the matching thread while it runs on this CPU. Never use
 * the next task's baseline to discount time waiting to be scheduled.
 */
static unsigned int nezha_cam_percent(struct task_struct *p, int cpu, int event,
				     u64 start, u64 wallclock, u64 irqtime)
{
	struct nezha_cam_sample now;
	struct nezha_cam_cpu *c;
	unsigned int pct = 0;

	if (likely(!READ_ONCE(nezha_cam_live)) || irqtime ||
	    cpu != raw_smp_processor_id())
		return 0;
	if (event != PICK_NEXT_TASK && (p != current ||
	    (event != PUT_PREV_TASK && event != TASK_UPDATE) ||
	    __kuid_val(current_uid()) != 1047 || __kuid_val(current_euid()) != 1047))
		return 0;

	now.epoch = nezha_cam_epoch_for(task_tgid(p));
	if (!now.epoch || !nezha_camera_amu_local(&now.cycles, &now.stalls))
		return 0;
	now.tid = task_pid_nr(p);
	now.time = wallclock;
	c = this_cpu_ptr(&nezha_cam_cpu_data);
	WRITE_ONCE(c->samples, c->samples + 1);
	if (event != PICK_NEXT_TASK)
		pct = nezha_cam_ratio(&c->prev, &now, start);
	if (event == PUT_PREV_TASK)
		c->prev.epoch = 0;
	else
		c->prev = now;
	if (pct)
		WRITE_ONCE(c->adjusted, c->adjusted + 1);
	return pct;
}

static int nezha_cam_count(char *buf, const struct kernel_param *kp)
{
	unsigned int cpu;
	u64 count = 0;

	for_each_possible_cpu(cpu) {
		struct nezha_cam_cpu *c = &per_cpu(nezha_cam_cpu_data, cpu);

		count += kp->arg ? READ_ONCE(c->adjusted) : READ_ONCE(c->samples);
	}
	return scnprintf(buf, PAGE_SIZE, "%llu\n", count);
}

static const struct kernel_param_ops nezha_cam_count_ops = {
	.get = nezha_cam_count,
};
module_param_cb(nezha_cam_samples, &nezha_cam_count_ops, NULL, 0444);
module_param_cb(nezha_cam_adjusted, &nezha_cam_count_ops, &nezha_cam_live, 0444);
#endif
