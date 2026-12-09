// SPDX-License-Identifier: GPL-2.0-only
/* Run the driver's cache and channel switch against a register model. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#define __iomem
#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((~0U >> (31 - (h))) & (~0U << (l)))
#define FIELD_GET(mask, v) (((v) & (mask)) >> __builtin_ctz(mask))
#define EPROBE_DEFER 517
#define MAX_RPMH_PAYLOAD 16
#define guard(type) (void)
#define dev_info(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
struct device { unsigned id; };
struct tcs_cmd { u32 addr, data, wait; };
/* DRIVER TYPES */
static int cam_rsc_lock;
static struct device dev;
static u32 regs[1024];
static struct cam_rsc_drv bank = { .dev = &dev, .base = regs, .pending_channel = -1 };
static bool ack = true, follow = true, stuck_clear;
static unsigned writes;

static unsigned offset(void *p)
{
	uintptr_t pos = (uintptr_t)p - (uintptr_t)regs;
	assert(pos < sizeof(regs) && !(pos & 3));
	return pos / 4;
}
static u32 readl(void *p) { return regs[offset(p)]; }
static void writel(u32 value, void *p)
{
	unsigned n = offset(p);
	writes++;
	if (n == CHANNEL_COMPLETE / 4 && value == CLEAR_COMPLETION) {
		if (!stuck_clear)
			regs[n] = 0;
		return;
	}
	regs[n] = value;
	if (n == CHANNEL_UPDATE / 4 && follow) {
		regs[CHANNEL_BUSY / 4] = value;
		if (value && ack)
			regs[CHANNEL_COMPLETE / 4] |= value == 1 ? 1 : 4;
	}
}
#define writel_relaxed writel
#define readl_poll_timeout_atomic(addr, val, cond, delay, timeout) ({ \
		int rc = -ETIMEDOUT; \
		for (unsigned i = 0; i < 3; i++) { \
			(val) = readl(addr); if (cond) { rc = 0; break; } \
		} rc; })
static struct cam_rsc_drv *cam_rsc_lookup(const struct device *d) { return d == &dev ? &bank : NULL; }
/* DRIVER FUNCTIONS */

int main(void)
{
	struct tcs_cmd hi[] = { { 16, 42, 1 }, { 32, 0, 0 } }, lo[] = { { 16, 3, 0 }, { 32, 0, 1 } };
	unsigned prev;
	for (unsigned id = 0; id < 3; id++) {
		bank.id = id;
		bank.count = 0;
		bank.pending_channel = -1;
		memset(regs, 0, sizeof(regs));
		writes = 0;
		assert(cam_rsc_apply(&bank, CAM_START) == -ENODATA);
		assert(rpmh_rsc_cache_channel(NULL, hi, lo, 2) == -EPROBE_DEFER);
		assert(rpmh_rsc_cache_channel(&dev, hi, lo, 17) == -EINVAL);
		assert(!rpmh_rsc_cache_channel(&dev, hi, lo, 2));
		struct tcs_cmd wrong = { 18, 4, 1 };
		assert(rpmh_rsc_cache_channel(&dev, hi, &wrong, 1) == -EINVAL);
		assert(bank.count == 2 && bank.sleep[0].data == 3 && bank.wake[0].data == 42);
		assert(cam_rsc_apply(&bank, CAM_START) == -ENOSPC && !writes);
		regs[RSC_VERSION/4] = 3U << 16;
		regs[RSC_CONFIG/4] = (2U << (6 * id)) | (1U << 27);
		assert(cam_rsc_apply(&bank, CAM_START) == -ENOSPC && !writes);
		regs[RSC_CONFIG/4] = (2U << (6 * id)) | (8U << 27);
		regs[RSC_CONFIG/4] = (1U << (6 * id)) | (8U << 27);
		assert(cam_rsc_apply(&bank, CAM_START) == -ENOSPC && !writes);
		regs[RSC_CONFIG/4] = (2U << (6 * id)) | (8U << 27);
		assert(cam_rsc_apply(&bank, CAM_UPDATE) == -EAGAIN && !writes);
		/* HW-channel layout follows verified DT, not generic revision. */
		for (unsigned major = 0; major <= 4; major++) {
			regs[RSC_VERSION/4] = major << 16;
			assert(!cam_rsc_check_capacity(&bank) && !writes);
		}
		assert(!cam_rsc_apply(&bank, CAM_START));
		assert(regs[CHANNEL_BUSY/4] == 1 && regs[CHANNEL_ENABLE/4] == 1);
		for (unsigned state = 0; state < 2; state++) {
			u32 *tcs = regs + (TCS_BASE + state * TCS_STRIDE) / 4;
			assert(tcs[CMD_ENABLE/4] == 3 && tcs[CMD_WAIT/4] == (state ? 2U : 1U));
			assert(tcs[CMD_ADDR/4] == 16 && tcs[(CMD_ADDR+CMD_STRIDE)/4] == 32);
			assert(tcs[CMD_DATA/4] == (state ? 3U : 42U));
			assert(tcs[CMD_MSGID/4] == (MSGID_WRITE | (state ? 0 : MSGID_RESPONSE)));
		}
		assert(!rpmh_rsc_cache_channel(&dev, hi, lo, 1));
		assert(!cam_rsc_apply(&bank, CAM_UPDATE));
		assert(regs[CHANNEL_BUSY/4] == 2 && regs[(TCS_BASE+2*TCS_STRIDE+CMD_ENABLE)/4] == 1);
		prev = writes;
		regs[CHANNEL_BUSY/4] = 3;
		assert(cam_rsc_apply(&bank, CAM_STOP) == -ETIMEDOUT && writes == prev);
		regs[CHANNEL_UPDATE/4] = 3;
		assert(cam_rsc_apply(&bank, CAM_STOP) == -EBUSY && writes == prev);
		regs[CHANNEL_BUSY/4] = regs[CHANNEL_UPDATE/4] = 2;
		regs[CHANNEL_COMPLETE/4] = 1;
		stuck_clear = true;
		assert(cam_rsc_apply(&bank, CAM_STOP) == -ETIMEDOUT);
		assert(regs[CHANNEL_UPDATE/4] == 2 && regs[CHANNEL_ENABLE/4] == 1);
		stuck_clear = false;
		ack = false;
		assert(cam_rsc_apply(&bank, CAM_STOP) == -ETIMEDOUT);
		assert(bank.pending_channel == 0 && regs[CHANNEL_ENABLE/4] == 1);
		prev = writes;
		assert(cam_rsc_apply(&bank, CAM_UPDATE) == -ETIMEDOUT && prev == writes);
		regs[CHANNEL_COMPLETE/4] = 1; /* previous switch finally completed */
		ack = true;
		assert(!cam_rsc_apply(&bank, CAM_STOP));
		assert(!regs[CHANNEL_ENABLE/4] && !regs[CHANNEL_UPDATE/4] && bank.pending_channel < 0);
	}
	puts("PASS camera RSC: 3 DRVs, paired votes, 2 banks, MMIO geometry, timeout, late ACK and retry");
}
