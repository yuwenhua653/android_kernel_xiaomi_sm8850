// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <stddef.h>
typedef uint32_t u32;
#define __iomem
#define U32_MAX UINT32_MAX
#define BHI_STATUS_MASK 0xc0000000U
#define BHI_STATUS_SUCCESS 2
#define BHI_STATUS_ERROR 3
#define BHIE_TXVECSTATUS_SEQNUM_BMSK 0x3fffffffU
#define FIELD_GET(m, x) (((x) & (m)) >> __builtin_ctz(m))
#define READ_ONCE(x) (x)
#define MHI_EVENT_ACCESS_INVALID(s) ((s) != 1)
#define MHI_REG_ACCESS_VALID(s) ((s) == 1)
#define read_lock_bh(x) ((void)(x))
#define read_unlock_bh(x) ((void)(x))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define msecs_to_jiffies(x) ((unsigned long)(x))
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
struct mhi_controller { unsigned int timeout_ms; int pm_state, pm_lock, state_event; };
static unsigned long jiffies;
static u32 samples[8];
static unsigned int n_samples, idx, reads;
static int read_error;
static bool fail_pm;
static int mhi_read_reg(struct mhi_controller *c, void *base, u32 offset, u32 *val)
{
	reads++;
	if (read_error)
		return read_error;
	*val = samples[idx];
	if (idx + 1 < n_samples)
		idx++;
	return 0;
}
#define wait_event_timeout(wq, condition, delta) do { \
	assert((delta) > 0 && (delta) <= 20); \
	jiffies += (delta); if (fail_pm) c_unused->pm_state = 2; \
	(void)(condition); } while (0)
static struct mhi_controller *c_unused;

/* DRIVER FUNCTIONS */

int main(void)
{
	struct mhi_controller c = { .timeout_ms = 50, .pm_state = 1 };
	c_unused = &c;
	assert(mhi_fw_xfer_result(0, false, 0) == -EAGAIN);
	assert(mhi_fw_xfer_result(1U << 30, false, 0) == -EAGAIN);
	assert(!mhi_fw_xfer_result(2U << 30, false, 0));
	assert(mhi_fw_xfer_result(3U << 30, false, 0) == -EIO);
	assert(mhi_fw_xfer_result(UINT32_MAX, true, 1) == -EIO);
	samples[0] = 2U << 30 | 7; /* completion from the previous vector */
	samples[1] = 0;
	samples[2] = 2U << 30 | 8;
	n_samples = 3;
	assert(!mhi_wait_fw_xfer(&c, NULL, 0, true, 8));
	assert(reads == 3 && jiffies == 40);
	jiffies = 0; idx = 0; n_samples = 1; reads = 0;
	assert(mhi_wait_fw_xfer(&c, NULL, 0, true, 8) == -ETIMEDOUT);
	assert(jiffies == 50 && reads == 4);
	read_error = -ENOTCONN;
	assert(mhi_wait_fw_xfer(&c, NULL, 0, false, 0) == -ENOTCONN);
	read_error = 0;
	samples[0] = 0;
	fail_pm = true;
	assert(mhi_wait_fw_xfer(&c, NULL, 0, false, 0) == -EIO);
	puts("PASS MHI BHI/BHIE actual completion, stale sequence, read failure, PM loss and bounded polling");
	return 0;
}
