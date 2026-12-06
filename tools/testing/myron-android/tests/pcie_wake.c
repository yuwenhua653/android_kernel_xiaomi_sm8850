// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
struct msm_pcie_dev_t { unsigned int clkreq_gpio; };
enum { DRV_STATE = 1, D0_STATE, IRQ_TYPE_EDGE_FALLING };
#define PCIE_ERR(dev, ...) ((void)0)
static int fail, level = D0_STATE;
static bool pad, pdc, timer;
static int msm_pcie_clkreq_wake(struct msm_pcie_dev_t *dev, bool enable)
{
	if (fail == 1 && enable) return -ENOENT;
	pad = enable;
	return 0;
}
static int pcie_pdc_cfg_irq(unsigned int line, unsigned int type, bool enable)
{
	assert(line == 103 && type == IRQ_TYPE_EDGE_FALLING);
	if (fail == 2 && enable) return -ENODEV;
	pdc = enable;
	return 0;
}
static int msm_pcie_cesta_map_apply(struct msm_pcie_dev_t *dev, int state)
{
	if ((fail == 3 && state == DRV_STATE) || (fail == 4 && state == D0_STATE)) return -EIO;
	if (state == DRV_STATE) assert(pad && pdc);
	level = state;
	return 0;
}
static void msm_pcie_cesta_enable_l1ss_to(struct msm_pcie_dev_t *dev) { timer = true; }
static void msm_pcie_cesta_disable_l1ss_to(struct msm_pcie_dev_t *dev) { timer = false; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct msm_pcie_dev_t dev = {103};
	for (fail = 1; fail <= 3; fail++) {
		assert(msm_pcie_cesta_enable_drv(&dev, true) < 0);
		assert(!timer && !pad && !pdc && level == D0_STATE);
	}
	fail = 0;
	assert(!msm_pcie_cesta_enable_drv(&dev, true));
	assert(pad && pdc && timer && level == DRV_STATE);
	fail = 4;
	assert(msm_pcie_cesta_disable_drv(&dev) == -EIO);
	assert(pad && pdc && timer && level == DRV_STATE);
	fail = 0;
	assert(!msm_pcie_cesta_disable_drv(&dev));
	assert(!pad && !pdc && !timer && level == D0_STATE);
	assert(!msm_pcie_cesta_enable_drv(&dev, false) && !timer);
	assert(!msm_pcie_cesta_disable_drv(&dev));
	puts("PASS PCI CLKREQ/PDC handoff, rejected wake and CRM votes, resume retry");
}
