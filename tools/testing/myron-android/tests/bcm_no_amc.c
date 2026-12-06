// SPDX-License-Identifier: GPL-2.0-only
/* Exercise commit list lifetimes with the actual BCM voter commit function. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <linux/list.h>

enum { QCOM_ICC_BUCKET_AMC, QCOM_ICC_BUCKET_WAKE, QCOM_ICC_BUCKET_SLEEP };
enum { RPMH_ACTIVE_ONLY_STATE, RPMH_WAKE_ONLY_STATE, RPMH_SLEEP_STATE };
enum { MAX_VCD = 1, MAX_BCMS = 1 };
struct tcs_cmd { unsigned x, y; };
struct qcom_icc_bcm {
	struct list_head list, ws_list;
	bool enable_mask, is_mask;
	unsigned vote_x[3], vote_y[3];
};
struct bcm_voter {
	struct list_head commit_list, ws_list;
	bool no_amc, cam_ife, removed;
	const char *crm_name;
	int lock, dev;
};
static struct { unsigned state, x, y; } writes[3];
static unsigned nwrite, invalidates;
static int fail_state = -1;
#define mutex_lock(x) assert(!(*(x))++)
#define mutex_unlock(x) assert((*(x))-- == 1)
#define pr_err(...) do {} while (0)
#define list_sort(priv, head, cmp) do {} while (0)

static void bcm_aggregate_mask(struct qcom_icc_bcm *b) { assert(!b->is_mask); }
static void bcm_aggregate(struct qcom_icc_bcm *b) { assert(!b->enable_mask); }
static unsigned staged;
static int bcm_cache_cam_ife(struct bcm_voter *v)
{
	assert(v->no_amc && v->cam_ife && !list_empty(&v->commit_list));
	staged++;
	return 0;
}
static int bcm_commit_crm(struct bcm_voter *v) { assert(v->crm_name); return 0; }
static void rpmh_invalidate(int dev) { invalidates++; }

static void tcs_list_gen(struct bcm_voter *v, int bucket, struct tcs_cmd *cmds, int *counts)
{
	assert(!list_empty(&v->commit_list) && list_is_singular(&v->commit_list));
	struct qcom_icc_bcm *b = list_first_entry(&v->commit_list, struct qcom_icc_bcm, list);
	cmds[0] = (struct tcs_cmd){ b->vote_x[bucket], b->vote_y[bucket] };
	counts[0] = 1;
	counts[1] = 0;
}

static int rpmh_write_batch(int dev, int state, struct tcs_cmd *cmds, int *counts)
{
	assert(invalidates == 1 && counts[0] == 1 && !counts[1] && nwrite < 3);
	writes[nwrite++] = (typeof(writes[0])){ state, cmds[0].x, cmds[0].y };
	return state == fail_state ? -EIO : 0;
}

/* DRIVER FUNCTIONS */

static void run_vote(struct bcm_voter *v, struct qcom_icc_bcm *b, int fail, bool equal)
{
	unsigned changed = equal ? 0 : 12;
	b->vote_x[QCOM_ICC_BUCKET_WAKE] = changed;
	b->vote_y[QCOM_ICC_BUCKET_WAKE] = changed;
	nwrite = 0;
	invalidates = 0;
	fail_state = fail;
	assert(list_empty(&b->list));
	list_add_tail(&b->list, &v->commit_list);
	if (list_empty(&b->ws_list))
		list_add_tail(&b->ws_list, &v->ws_list);
	assert(qcom_icc_bcm_voter_commit(v) == (fail < 0 ? 0 : -EIO));
	assert(!v->lock && list_empty(&v->commit_list));
	unsigned pos = 0;
	if (!v->no_amc) {
		assert(writes[pos++].state == RPMH_ACTIVE_ONLY_STATE);
		if (fail == RPMH_ACTIVE_ONLY_STATE)
			goto done;
	}
	if (v->no_amc || !equal) {
		assert(writes[pos].state == RPMH_WAKE_ONLY_STATE);
		assert(writes[pos].x == changed && writes[pos++].y == changed);
		if (fail != RPMH_WAKE_ONLY_STATE) {
			assert(writes[pos].state == RPMH_SLEEP_STATE);
			assert(!writes[pos].x && !writes[pos++].y);
		}
	}
done:
	assert(nwrite == pos);
}

int main(void)
{
	for (unsigned no_amc = 0; no_amc < 2; no_amc++) {
		struct bcm_voter v = { .no_amc = no_amc };
		struct qcom_icc_bcm b = {};
		INIT_LIST_HEAD(&v.commit_list);
		INIT_LIST_HEAD(&v.ws_list);
		INIT_LIST_HEAD(&b.list);
		INIT_LIST_HEAD(&b.ws_list);
		invalidates = 0;
		assert(!qcom_icc_bcm_voter_commit(&v) && !invalidates);
		run_vote(&v, &b, -1, true);
		assert(!!list_empty(&b.ws_list) == !no_amc);
		if (!no_amc)
			run_vote(&v, &b, RPMH_ACTIVE_ONLY_STATE, false);
		run_vote(&v, &b, RPMH_WAKE_ONLY_STATE, false);
		run_vote(&v, &b, RPMH_SLEEP_STATE, false);
		run_vote(&v, &b, -1, false);
		run_vote(&v, &b, -1, true);
		v.removed = true;
		assert(qcom_icc_bcm_voter_commit(&v) == -ENODEV && !v.lock);
		v.removed = false;
		if (no_amc) {
			v.cam_ife = true;
			list_add_tail(&b.list, &v.commit_list);
			nwrite = invalidates = 0;
			assert(!qcom_icc_bcm_voter_commit(&v));
			assert(staged == 1 && !nwrite && !invalidates && list_empty(&b.list));
		}
	}
	puts("PASS BCM voters with and without an active TCS, equal and zero votes, wake/sleep failure and retry");
	return 0;
}
