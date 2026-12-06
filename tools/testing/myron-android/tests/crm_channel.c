// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define BIT(i) (1U << (i))
#define CH0_CHN_BUSY BIT(0)
#define CH1_CHN_BUSY BIT(1)
#define IS_ENABLED(x) 0
enum { CRM_HW_DRV, CRM_SW_DRV, CHN_FREE, CHN_BUSY, MAX_VCD_TYPE = 3 };
struct crm_vcd { unsigned unused; };
struct crm_drv {
	int drv_type;
	struct crm_vcd vcd[MAX_VCD_TYPE];
	const char *name;
	int cache_lock;
};
struct crm_drv_top { struct descriptor { u32 crm_capability; } *desc; };
struct device { struct crm_drv_top top; struct crm_drv drv; };
static unsigned ack_after, polls, state_bit, flushes, switches;
static int channel_errno, switch_errno;

static unsigned read_crm_channel(const struct crm_drv *drv, unsigned reg)
{
	assert(reg == CHN_BUSY);
	return ++polls == ack_after ? state_bit : 0;
}
#define udelay(us) ((void)0)
#define trace_crm_switch_channel(...) ((void)0)
#define spin_lock(lock) assert(!(*(lock))++)
#define spin_unlock(lock) assert((*(lock))-- == 1)
#define dev_err_ratelimited(...) ((void)0)
static struct crm_drv_top *dev_get_drvdata(const struct device *d) { return (void *)&d->top; }
static struct crm_drv *get_crm_drv(const struct device *d, unsigned t, u32 id)
{
	assert(t == CRM_HW_DRV);
	return id ? NULL : (struct crm_drv *)&d->drv;
}
static int crm_get_channel(const struct crm_drv *d, int type, u32 *ch)
{
	assert(type == CHN_FREE && d->cache_lock); *ch = 1; return channel_errno;
}
static void crm_flush_cache(struct crm_drv *d, struct crm_vcd *v, u32 ch, int i)
{
	assert(d->cache_lock && ch == 1 && (i == 0 || i == 2) && v == &d->vcd[i]);
	flushes++;
}
static int crm_switch_channel(struct crm_drv *d, u32 ch)
{
	assert(d->cache_lock && ch == 1); switches++; return switch_errno;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct descriptor desc = { .crm_capability = BIT(0) | BIT(2) };
	struct device d = { .top.desc = &desc };

	for (int ch = 0; ch < 2; ch++) {
		polls = 0; state_bit = BIT(ch); ack_after = 100;
		assert(!crm_channel_switch_complete(&d.drv, ch) && polls == 100);
		polls = 0; ack_after = 101;
		assert(crm_channel_switch_complete(&d.drv, ch) == -EBUSY && polls == 100);
	}
	assert(crm_write_pwr_states(&d, 1) == -EINVAL);
	channel_errno = -EBUSY;
	assert(crm_write_pwr_states(&d, 0) == -EBUSY && !flushes && !switches && !d.drv.cache_lock);
	channel_errno = 0; switch_errno = -ETIMEDOUT;
	assert(crm_write_pwr_states(&d, 0) == -ETIMEDOUT && flushes == 2 && switches == 1);
	switch_errno = 0;
	assert(!crm_write_pwr_states(&d, 0) && flushes == 4 && switches == 2 && !d.drv.cache_lock);
	puts("PASS CRM last-poll completion, timeouts, free-channel failure and retry");
}
