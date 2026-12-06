// SPDX-License-Identifier: GPL-2.0-only
/* Read the running Canoe driver's published topology on QEMU virt. */
#include <linux/interconnect-provider.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include "../../../../../drivers/interconnect/qcom/icc-rpmh.h"

struct route_node {
	const char *fabric;
	u16 id;
	u16 next;
	u8 channels;
	u8 width;
};

static const struct route_node pcie_nodes[] = {
	{ "qcom,canoe-pcie_anoc", 4003, 4515, 1, 16 },
	{ "qcom,canoe-pcie_anoc", 4515, 4002, 1, 16 },
	{ "qcom,canoe-gem_noc",   4002, 4514, 1, 16 },
	{ "qcom,canoe-gem_noc",   4514, 4001, 4, 16 },
	{ "qcom,canoe-mc_virt",   4001, 4512, 4,  4 },
	{ "qcom,canoe-mc_virt",   4512,    0, 4,  4 },
	{ "qcom,canoe-clk_virt",  4000, 4513, 1,  8 },
	{ "qcom,canoe-clk_virt",  4513,    0, 1,  8 },
};

static const struct of_device_id *matches;

static const struct qcom_icc_node *find_node(u16 id, const char *fabric,
					    const struct qcom_icc_desc **provider)
{
	const struct of_device_id *match;

	for (match = matches; match->compatible[0]; match++) {
		const struct qcom_icc_desc *desc = match->data;

		if (fabric && strcmp(match->compatible, fabric))
			continue;
		if (id < desc->num_nodes && desc->nodes[id]) {
			if (provider)
				*provider = desc;
			return desc->nodes[id];
		}
	}
	return NULL;
}

static bool has_bcm(const struct qcom_icc_desc *desc,
		    const struct qcom_icc_node *node, const char *name, u32 resource)
{
	size_t i;

	for (i = 0; i < desc->num_bcms; i++) {
		const struct qcom_icc_bcm *bcm = desc->bcms[i];

		if (!strcmp(bcm->name, name) && bcm->num_nodes == 1 &&
		    bcm->nodes[0] == node && bcm->crm_node == resource)
			return true;
	}
	return false;
}

/* Traverse links across fabric boundaries, including the ordinary HLOS paths. */
static bool reachable(u16 from, u16 to, const char *voter)
{
	u16 queue[256] = { from };
	size_t head = 0, tail = 1;

	while (head < tail) {
		const struct qcom_icc_node *node = find_node(queue[head++], NULL, NULL);
		size_t i, j;

		if (!node || (voter && (!node->voter_name || strcmp(node->voter_name, voter))))
			continue;
		if (node->id == to)
			return true;
		for (i = 0; i < node->num_links; i++) {
			for (j = 0; j < tail && queue[j] != node->links[i]; j++)
				;
			if (j == tail) {
				if (tail == ARRAY_SIZE(queue))
					return false;
				queue[tail++] = node->links[i];
			}
		}
	}
	return false;
}

static bool camera_bcm(const struct qcom_icc_desc *desc, const char *name, u16 base,
		       const u16 *ids, size_t count, bool mask, u32 enable_mask)
{
	size_t i, j;

	for (i = 0; i < desc->num_bcms; i++) {
		const struct qcom_icc_bcm *b = desc->bcms[i];

		if (strcmp(b->name, name) || b->num_nodes != count ||
		    b->is_mask != mask || b->enable_mask != enable_mask)
			continue;
		for (j = 0; j < count; j++)
			if (!b->nodes[j]->late_voter || b->nodes[j]->id != base + ids[j])
				break;
		if (j == count)
			return true;
	}
	return false;
}

static int check_camera_routes(void)
{
	static const char * const voters[] = { "cam_ife_0", "cam_ife_1", "cam_ife_2" };
	static const u16 ddr_nodes[] = { 512 }, llcc_nodes[] = { 513 }, hf[] = { 514 };
	static const u16 sf[] = { 1, 2, 3, 4, 515 }, mnoc[] = { 5, 6 };
	unsigned int i, j, input;

	for (i = 0; i < ARRAY_SIZE(voters); i++) {
		u16 base = (i + 1) * 1000;
		const struct qcom_icc_desc *mc, *mmss, *gem;
		unsigned int mask = 0;

		if (!find_node(base + 512, "qcom,canoe-mc_virt", &mc) ||
		    !find_node(base + 1, "qcom,canoe-mmss_noc", &mmss) ||
		    !find_node(base + 513, "qcom,canoe-gem_noc", &gem))
			return -ENODEV;
		if (!camera_bcm(mc, "ACV", base, ddr_nodes, 1, true, 0) ||
		    !camera_bcm(mc, "MC0", base, ddr_nodes, 1, false, 0) ||
		    !camera_bcm(mmss, "MM0", base, hf, 1, false, 0) ||
		    !camera_bcm(mmss, "MM1", base, sf, ARRAY_SIZE(sf), false, 1) ||
		    !camera_bcm(gem, "SH0", base, llcc_nodes, 1, false, 0) ||
		    !camera_bcm(gem, "SH1", base, mnoc, ARRAY_SIZE(mnoc), false, 1))
			return -EINVAL;
		for (input = 1; input <= 4; input++) {
			if (reachable(base + input, base + 512, voters[i]))
				mask |= BIT(input - 1);
			/* A broken link must not silently send a camera vote to HLOS or another IFE. */
			for (j = 0; j <= ARRAY_SIZE(voters); j++)
				if (j != i + 1 && reachable(base + input, 1000 * j + 512, NULL))
					return -EXDEV;
		}
		pr_info("MYRON_VM_CAM_IFE %u mask=%#x\n", i, mask);
		if (mask != 0xf)
			return -ENETUNREACH;
	}
	return 0;
}

static int __init myron_icc_mock_init(void)
{
	const struct device_driver *drv;
	static const struct { u16 id; char name[4]; } bcms[] = {
		{ 4512, "MC0" }, { 4514, "SH0" }, { 4002, "SH1" },
		{ 4515, "SN4" }, { 4513, "IP0" }, { 4512, "ACV" },
	};
	static const u16 routes[][2] = {
		{ 4003, 4512 }, { 4000, 4513 }, { 53, 562 }, { 30, 512 },
		{ 48, 554 }, { 3, 512 }, { 2, 526 }, { 22, 512 },
		{ 47, 512 }, { 6001, 6512 },
	};
	size_t i;

	if (!of_machine_is_compatible("linux,dummy-virt"))
		return -ENODEV;
	drv = driver_find("qnoc-canoe", &platform_bus_type);
	if (!drv || !drv->of_match_table)
		return -ENODEV;
	matches = drv->of_match_table;
	for (i = 0; i < ARRAY_SIZE(pcie_nodes); i++) {
		const struct route_node *r = &pcie_nodes[i];
		const struct qcom_icc_node *n = find_node(r->id, r->fabric, NULL);

		if (!n || n->id != r->id || !n->voter_name ||
		    strcmp(n->voter_name, "pcie_crm_hw_0") ||
		    n->channels != r->channels || n->buswidth != r->width ||
		    n->num_links != !!r->next || (r->next && n->links[0] != r->next)) {
			pr_err("myron-icc: invalid or missing node %u on %s\n", r->id, r->fabric);
			return -EINVAL;
		}
	}
	for (i = 0; i < ARRAY_SIZE(bcms); i++) {
		const struct qcom_icc_desc *desc;
		const struct qcom_icc_node *n = find_node(bcms[i].id, NULL, &desc);

		if (!n || !has_bcm(desc, n, bcms[i].name, i))
			return -EINVAL;
	}
	for (i = 0; i < ARRAY_SIZE(routes); i++) {
		if (!reachable(routes[i][0], routes[i][1], NULL)) {
			pr_err("myron-icc: missing path %u to %u\n", routes[i][0], routes[i][1]);
			return -ENETUNREACH;
		}
	}
	if (check_camera_routes())
		return -EINVAL;
	pr_info("MYRON_VM_ICC_OK 4003 to 4512, IPA clock, six CRM resources, CNSS/IPA/DSP/display paths\n");
	return 0;
}
module_init(myron_icc_mock_init);
MODULE_DESCRIPTION("Verify compiled Canoe ICC paths and CRM resource ownership on QEMU virt");
MODULE_LICENSE("GPL");
