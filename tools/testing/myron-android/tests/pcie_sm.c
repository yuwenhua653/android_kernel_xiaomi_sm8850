// SPDX-License-Identifier: GPL-2.0-only
/* Run the Canoe probe and resume ordering against a register write recorder. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;
enum { PCIE_SM_BASE, PCIE_SM_PWR_CTRL_OFFSET, PCIE_SM_PWR_MASK_OFFSET,
       PCIE_SM_PWR_INSTANCE_OFFSET, PCIE_SM_NUM_INSTANCES, MAX_PCIE_SM_REGS };
enum { MAX_RC_NUM = 8, MSM_PCIE_RES_SM = 0, EPROBE_DEFER = 517 };
#define __init
#define U32_MAX UINT32_MAX
#define BIT(n) (1UL << (n))
#define IS_ALIGNED(n, a) (((n) & ((a) - 1)) == 0)
#define IS_ERR(v) ((intptr_t)(v) < 0)
#define PTR_ERR(v) ((intptr_t)(v))
#define test_bit(n, p) ((*(p) & BIT(n)) != 0)
#define set_bit(n, p) (*(p) |= BIT(n))
#define for_each_set_bit(i, p, n) for ((i) = 0; (i) < (n); (i)++) if (test_bit(i, p))
#define resource_size(r) ((r)->end - (r)->start + 1)
#define dev_err_probe(dev, ret, msg) (ret)
#define PCIE_ERR(dev, ...) ((void)0)
#define PCIE_DBG(dev, ...) ((void)0)
#define INIT_WORK(work, fn) ((void)0)

struct device_node { bool enabled; };
struct resource { u64 start, end; };
struct msm_pcie_sm_info {
	u32 branch_offset, start_offset, *sm_seq, *branch_seq;
	int sm_seq_len, sm_branch_len;
};
struct msm_pcie_dev_t {
	struct { struct resource *resource; } res[1];
	struct msm_pcie_sm_info *sm_info;
	void *pcie_sm, *crm_dev;
	u32 rc_idx, clkreq_gpio, bw_gen_max;
};

static const char *machine = "linux,dummy-virt";
static bool host_present, pdc_ready, crm_ready, sequence_ready, map_fails;
static struct device_node host;
#define for_each_compatible_node(np, type, compat) \
	for ((np) = host_present ? &host : NULL; (np); (np) = NULL)
#define of_device_is_available(np) ((np)->enabled)
#define of_node_put(np) ((void)(np))
static bool of_machine_is_compatible(const char *compat)
{
	return !strcmp(machine, compat);
}
static bool pcie_pdc_ready(void) { return pdc_ready; }
static int of_property_read_u32(struct device_node *np, const char *key, u32 *value)
{
	assert(np == &host && !strcmp(key, "qcom,pcie-clkreq-pin"));
	*value = 103;
	return 0;
}
static void *crm_get_device(const char *name)
{
	assert(pdc_ready && !strcmp(name, "pcie_crm"));
	return crm_ready ? (void *)&host : (void *)(intptr_t)-ENODEV;
}
static int msm_pcie_cesta_get_sm_seq(struct msm_pcie_dev_t *dev)
{
	assert(dev->crm_dev == &host);
	return sequence_ready ? 0 : -EINVAL;
}
#define msm_pcie_cesta_map_init(dev) ((void)0)
#define msm_pcie_cesta_map_save(dev, level) ((void)0)

static int count = MAX_PCIE_SM_REGS;
static int pcie_sm_regs[] = {0x1d07000, 0x1040, 0x1048, 0x3000, 1};
static bool pcie_sm_bind_first;
static unsigned long pcie_sm_active;
static int mapping;
static void *pcie_sm_base;
static size_t maps, writes;
static struct { u32 offset, value; } recorded[32];

static int msm_pcie_map_sm_override(u64 base, size_t size)
{
	assert(base == 0x1d07000 && size == 0x104c);
	if (pcie_sm_bind_first)
		assert(pdc_ready && crm_ready && sequence_ready);
	maps++;
	if (map_fails)
		return -ENOMEM;
	pcie_sm_base = &mapping;
	return 0;
}
static void msm_pcie_write_reg(void *base, u32 offset, u32 value)
{
	assert(base == &mapping && offset < 0x7000 && !(offset & 3));
	assert(writes < sizeof(recorded) / sizeof(recorded[0]));
	recorded[writes++] = (typeof(recorded[0])){offset, value};
}
static void msm_pcie_write_reg_field(void *base, u32 offset, u32 mask, u32 value)
{
	assert(mask == 1);
	msm_pcie_write_reg(base, offset, value);
}

/* DRIVER FUNCTIONS */

static void check_write(size_t index, u32 offset, u32 value)
{
	assert(index < writes && recorded[index].offset == offset && recorded[index].value == value);
}

/* The host runner supplies the full program when a board DTB is available. */
#ifndef SM_PROGRAM
#define SM_PROGRAM 0x12345678, 0xabcdef00
#define SM_BRANCHES 4, 8
#define SM_BRANCH_OFFSET 0x1000
#define SM_START_OFFSET 0x1090
#endif

int main(void)
{
	struct resource resource = {0x1d07000, 0x1d0dfff};
	u32 program[] = {SM_PROGRAM}, branches[] = {SM_BRANCHES};
	struct msm_pcie_sm_info seq = {
		.branch_offset = SM_BRANCH_OFFSET, .start_offset = SM_START_OFFSET,
		.sm_seq = program, .sm_seq_len = sizeof(program) / sizeof(program[0]),
		.branch_seq = branches, .sm_branch_len = sizeof(branches) / sizeof(branches[0]),
	};
	struct msm_pcie_dev_t dev = {.res = {{&resource}}, .pcie_sm = &mapping, .sm_info = &seq};
	int bad[] = {0x1d07000, 0x1040, 0x1048, 0x7ffffffc, 4};
	size_t index;
	u64 size;

	assert(!msm_pcie_sm_extent(pcie_sm_regs, count, &size) && size == 0x104c);
	assert(msm_pcie_sm_extent(bad, count - 1, &size) == -EINVAL);
	assert(msm_pcie_sm_extent(bad, count, &size) == -ERANGE);
	bad[PCIE_SM_PWR_MASK_OFFSET] = 0x1041;
	assert(msm_pcie_sm_extent(bad, count, &size) == -EINVAL);

	/* A different machine has no Qualcomm root controller. */
	msm_pcie_sm_override_init();
	msm_pcie_syscore_resume();
	assert(!writes && !maps);

	host_present = host.enabled = true;
	machine = "qcom,canoep";
	msm_pcie_sm_override_init();
	assert(pcie_sm_bind_first && !writes && !maps);
	machine = "qcom,canoe";
	msm_pcie_sm_override_init();
	assert(pcie_sm_bind_first && !writes && !maps);
	assert(msm_pcie_cesta_init(&dev, &host) == -EPROBE_DEFER);
	pdc_ready = true;
	assert(msm_pcie_cesta_init(&dev, &host) == -EPROBE_DEFER);
	crm_ready = true;
	assert(msm_pcie_cesta_init(&dev, &host) == -EINVAL);
	sequence_ready = true;
	dev.res[0].resource = NULL;
	assert(msm_pcie_cesta_init(&dev, &host) == -EINVAL);
	dev.res[0].resource = &resource;
	resource.start += 4;
	assert(msm_pcie_cesta_init(&dev, &host) == -EINVAL);
	resource.start -= 4;
	resource.end = resource.start + 0x1047;
	assert(msm_pcie_cesta_init(&dev, &host) == -EINVAL);
	resource.end = resource.start + 0x6fff;
	dev.rc_idx = 1;
	assert(msm_pcie_cesta_init(&dev, &host) == -EINVAL);
	assert(!maps && !writes);
	dev.rc_idx = 0;
	map_fails = true;
	assert(msm_pcie_cesta_init(&dev, &host) == -ENOMEM);
	msm_pcie_syscore_resume();
	assert(maps == 1 && !writes && !pcie_sm_active);

	map_fails = false;
	assert(!msm_pcie_cesta_init(&dev, &host));
	assert(maps == 2 && pcie_sm_active == 1);
	check_write(0, 0x1040, 1);
	check_write(1, 0x1048, 1);
	check_write(2, 0x1040, 0);
	check_write(3, 0x1048, 0);
	index = 4;
	for (int i = 0; i < seq.sm_seq_len; i++)
		check_write(index++, i * 4, program[i]);
	for (int i = 0; i < seq.sm_branch_len; i++)
		check_write(index++, seq.branch_offset + i * 4, branches[i]);
	check_write(index++, seq.start_offset, 1);
	assert(writes == index);
	msm_pcie_syscore_resume();
	check_write(index++, 0x1040, 1);
	check_write(index++, 0x1048, 1);
	assert(writes == index);

	/* Without an option only the sequencer, branch table and start are written. */
	count = 0;
	pcie_sm_active = maps = writes = 0;
	assert(!msm_pcie_cesta_init(&dev, &host));
	msm_pcie_syscore_resume();
	assert(!maps && writes == (size_t)(seq.sm_seq_len + seq.sm_branch_len + 1));
	check_write(0, 0, program[0]);
	check_write(writes - 1, seq.start_offset, 1);
	puts("PASS Canoe PCIe SM supplier deferral, board bounds, register sequence and resume");
}
