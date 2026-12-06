// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
#define QCOM_ICC_NUM_BUCKETS 5
#define BCM_TCS_CMD_VOTE_MASK 0x3fffU
#define BCM_TCS_CMD(c, v, x, y) (((u32)(c) << 30) | ((u32)(v) << 29) | ((x) << 14) | (y))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define IS_ERR(p) ((intptr_t)(p) < 0)
#define PTR_ERR(p) ((intptr_t)(p))
enum crm_drv_type { CRM_HW_DRV, CRM_SW_DRV };
enum { CRM_ACTIVE_STATE };
struct device { int unused; };
struct device_node { const char *name; u32 idx, states; bool sw, missing; };
struct qcom_icc_bcm {
	u32 crm_node;
	u64 vote_x[5], vote_y[5];
	struct qcom_icc_bcm *next;
};
struct bcm_voter {
	const char *crm_name;
	u32 crm_idx, crm_states;
	enum crm_drv_type crm_type;
	struct qcom_icc_bcm *commit_list;
};
struct crm_cmd { union { unsigned hw, sw; } pwr_state; u32 resource_idx, data; bool wait; };
#define list_for_each_entry(pos, head, member) for (pos = *(head); pos; pos = pos->next)
static int of_property_read_string(struct device_node *np, const char *prop, const char **out)
{
	assert(!strcmp(prop, "qcom,crm-name")); *out = np->name; return *out ? 0 : -EINVAL;
}
static bool of_property_read_bool(struct device_node *np, const char *prop)
{
	assert(!strcmp(prop, "qcom,crm-sw-client")); return np->sw;
}
static int of_property_read_u32(struct device_node *np, const char *prop, u32 *out)
{
	if (np->missing) return -EINVAL;
	if (!strcmp(prop, "qcom,crm-client-idx")) *out = np->idx;
	else { assert(!strcmp(prop, "qcom,crm-pwr-states")); *out = np->states; }
	return 0;
}
static struct device dev;
static int missing_device, calls, fail_at = -1;
static struct crm_cmd written[30];
static const struct device *crm_get_device(const char *name)
{
	assert(!strcmp(name, "pcie_crm"));
	return missing_device ? (void *)(intptr_t)-ENODEV : &dev;
}
static int crm_write_bw_pt_vote(const struct device *d, enum crm_drv_type type, u32 idx,
				const struct crm_cmd *cmd)
{
	assert(d == &dev && type == CRM_HW_DRV && idx == 0 && calls < 30);
	written[calls++] = *cmd;
	return calls == fail_at ? -EIO : 0;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct bcm_voter voter = {};
	struct device_node np = {};
	struct qcom_icc_bcm bcms[6] = {};

	assert(!bcm_voter_configure_crm(&voter, &np) && !voter.crm_name);
	np = (struct device_node){ .name = "disp_crm", .sw = true, .idx = 1, .states = 1 };
	assert(!bcm_voter_configure_crm(&voter, &np) && voter.crm_type == CRM_SW_DRV);
	np = (struct device_node){ .name = "disp_crm", .idx = 8, .states = 2 };
	assert(!bcm_voter_configure_crm(&voter, &np) && voter.crm_type == CRM_HW_DRV);
	np.idx = 9;
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np = (struct device_node){ .name = "pcie_crm", .states = 5, .idx = 1 };
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np.idx = 0; np.sw = true;
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np.sw = false; np.states = 2;
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np.states = 6;
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np.states = 5; np.missing = true;
	assert(bcm_voter_configure_crm(&voter, &np) == -EINVAL);
	np.missing = false;
	assert(!bcm_voter_configure_crm(&voter, &np));
	voter.commit_list = bcms;
	for (unsigned r = 0; r < 6; r++) {
		bcms[r].next = r < 5 ? &bcms[r + 1] : NULL;
		bcms[r].crm_node = r;
		bcms[r].vote_x[0] = r + 2;
		bcms[r].vote_y[1] = UINT64_MAX;
	}
	missing_device = 1;
	assert(bcm_commit_crm(&voter) == -ENODEV && !calls);
	missing_device = 0;
	fail_at = 8;
	assert(bcm_commit_crm(&voter) == -EIO && calls == 8);
	calls = 0; fail_at = -1;
	assert(!bcm_commit_crm(&voter) && calls == 30);
	for (unsigned i = 0; i < 30; i++) {
		u32 r = i / 5, state = i % 5;
		const struct crm_cmd *c = &written[i];

		assert(c->resource_idx == r && c->pwr_state.hw == state && c->wait);
		assert(c->data == BCM_TCS_CMD(1, 1, state == 0 ? r + 2 : 0,
					     state == 1 ? BCM_TCS_CMD_VOTE_MASK : 0));
	}
	puts("PASS PCIe six BCMs by five states, zero and saturated votes, partial failure/retry and display voter layouts");
}
