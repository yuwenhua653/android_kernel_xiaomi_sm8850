// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#define EPROBE_DEFER 517
#define ERR_PTR(n) ((void *)(long)(n))
#define PTR_ERR(p) ((long)(p))
#define IS_ERR(p) ((unsigned long)(p) >= (unsigned long)-4095)
#define IS_ERR_OR_NULL(p) (!(p) || IS_ERR(p))
#define ERR_CAST(p) ((void *)(p))
#define QCOM_ICC_NUM_BUCKETS 5
#define kfree free
struct bcm_voter { int add, commit, refs; bool removed; };
struct qcom_icc_node {
	bool late_voter; const char *voter_name; struct bcm_voter *voter;
	int sum_avg[5], max_peak[5], bcms[1]; size_t num_bcms;
};
struct qcom_icc_provider { void *dev; struct bcm_voter *voter; };
struct icc_node { struct qcom_icc_node *data; struct qcom_icc_provider *provider; };
struct of_phandle_args { int tag; };
struct icc_node_data { struct icc_node *node; int tag; };
#define to_qcom_provider(x) (x)
static struct bcm_voter hlos, camera, *supplier;
static struct bcm_voter *of_bcm_voter_get_ref(void *dev, const char *name)
{
	assert(dev && name); if (!IS_ERR(supplier)) supplier->refs++; return supplier;
}
static void qcom_icc_bcm_voter_put(struct bcm_voter *v) { if (!IS_ERR_OR_NULL(v)) assert(v->refs-- > 0); }
static struct icc_node_data *qcom_icc_xlate_extended(const struct of_phandle_args *spec, void *data)
{
	struct icc_node_data *nd = calloc(1, sizeof(*nd));
	nd->tag = spec->tag; nd->node = data; return nd;
}
static void qcom_icc_bcm_voter_add(struct bcm_voter *v, int id) { v->add++; }
static int qcom_icc_bcm_voter_commit(struct bcm_voter *v) { if (v->removed) return -ENODEV; v->commit++; return 0; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct qcom_icc_provider fabric = { .dev = &fabric, .voter = &hlos };
	struct qcom_icc_node late = { .late_voter = true, .voter_name = "cam_ife_1", .num_bcms = 1 }, boot = { .num_bcms = 1 };
	struct icc_node n = { &late, &fabric }, ufs = { &boot, &fabric };
	struct of_phandle_args spec = { .tag = 7 };
	supplier = ERR_PTR(-EPROBE_DEFER);
	assert(PTR_ERR(qcom_icc_rpmh_xlate(&spec, &n)) == -EPROBE_DEFER);
	qcom_icc_pre_aggregate(&n);
	assert(qcom_icc_set(NULL, &n) == -EPROBE_DEFER && !hlos.add && !hlos.commit);
	struct icc_node_data *nd = qcom_icc_rpmh_xlate(&spec, &ufs);
	assert(nd->node == &ufs && nd->tag == 7); free(nd);
	qcom_icc_pre_aggregate(&ufs);
	assert(!qcom_icc_set(&ufs, NULL) && hlos.add == 1 && hlos.commit == 1);
	supplier = &camera;
	nd = qcom_icc_rpmh_xlate(&spec, &n); assert(nd->node == &n && nd->tag == 7); free(nd);
	qcom_icc_pre_aggregate(&n);
	assert(!qcom_icc_set(&n, NULL) && camera.add == 1 && camera.commit == 1 && hlos.add == 1);
	assert(camera.refs == 1);
	camera.removed = true;
	supplier = ERR_PTR(-EPROBE_DEFER);
	assert(qcom_icc_set(&n, NULL) == -ENODEV);
	qcom_icc_pre_aggregate(&n);
	assert(!camera.refs && qcom_icc_set(&n, NULL) == -EPROBE_DEFER);
	qcom_icc_pre_aggregate(&ufs);
	assert(!qcom_icc_set(&ufs, NULL) && hlos.commit == 2);
	puts("PASS absent/late IFE voter, HLOS usability, tag preservation and isolated retry");
}
