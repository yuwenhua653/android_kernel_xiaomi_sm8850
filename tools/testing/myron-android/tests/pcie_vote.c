// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define QCOM_ICC_TAG_PWR_ST_0 1
#define QCOM_ICC_TAG_PWR_ST_1 2
#define ICC_AVG_BW 500
#define ICC_PEAK_BW 800
#define PCIE_ERR(dev, ...) ((void)0)
#define PCIE_DBG(dev, ...) ((void)0)
struct msm_pcie_dev_t {
	void *icc_path, *pcie_sm, *crm_dev;
	u32 rc_idx;
	bool no_client_based_bw_voting;
};
static u32 tag, average, peak;
static int bw_errno, commit_errno, commits;
static void icc_set_tag(void *path, u32 value) { assert(path); tag = value; }
static int icc_set_bw(void *path, u32 a, u32 p)
{
	assert(path);
	average = a;
	peak = p;
	return bw_errno;
}
static int crm_write_pwr_states(void *dev, u32 id)
{
	assert(dev && !id);
	commits++;
	return commit_errno;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct msm_pcie_dev_t dev = { .icc_path = &dev, .pcie_sm = &dev, .crm_dev = &dev };

	assert(!msm_pcie_icc_vote(&dev, 1, 1, false));
	assert(tag == 3 && average == 500 && peak == 800 && commits == 1);
	dev.no_client_based_bw_voting = true;
	assert(!msm_pcie_icc_vote(&dev, 4, 2, true));
	assert(tag == 2 && average == 4000000 && !peak && commits == 2);
	bw_errno = -EIO;
	assert(msm_pcie_icc_vote(&dev, 3, 1, false) == -EIO && commits == 2);
	bw_errno = 0;
	commit_errno = -EBUSY;
	assert(msm_pcie_icc_vote(&dev, 0, 1, false) == -EBUSY && commits == 3);
	assert(!average && !peak);
	dev.pcie_sm = NULL;
	assert(!msm_pcie_icc_vote(&dev, 2, 1, false) && commits == 3);
	puts("PASS PCIe bandwidth, power-state tags, zero vote, and error propagation before hardware commit");
}
