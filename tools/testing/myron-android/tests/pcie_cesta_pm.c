// SPDX-License-Identifier: GPL-2.0-only
/* Run both host callbacks with the CESTA topology (no software DRV). */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
enum { MSM_PCIE_LINK_ENABLED, MSM_PCIE_LINK_DRV };
enum { VREG = 1, DOMAIN, CORE, ICC_ACTIVE, CLOCK1, CLOCK2, D0, PIPE1, PIPE2,
       ARM, ICC_SLEEP };
struct msm_pcie_drv_info {
	bool ep_connected;
	int drv_enable, drv_disable, drv_enable_l1ss_sleep, drv_disable_l1ss_sleep;
};
struct msm_pcie_clk_info_t { int *hdl; bool suppressible; };
struct msm_pcie_dev_t {
	struct msm_pcie_drv_info *drv_info;
	int recovery_lock, setup_lock, aspm_lock, link_status;
	int num_clk, num_pipe_clk, current_link_speed, current_link_width;
	bool gdsc_clk_drv_ss_nonvotable, lpi_enable, user_suspend, cfg_access;
	bool l1ss_sleep_disable, drv_l1ss_armed;
	void *pcie_sm, *gdsc_pd_core, *gdsc_core;
	void *pipe_clk_mux, *ref_clk_src, *pipe_clk_ext_src, *phy_aux_clk_mux, *phy_aux_clk_ext_src;
	struct msm_pcie_clk_info_t clk[4], pipe_clk[4];
};
static struct { unsigned long rc_drv_enabled; } pcie_drv;
static bool held[PIPE2 + 1], drv, timer, msi, sleep_vote;
static int failure;
#define PCIE_RC_DRV_ENABLED(idx) (pcie_drv.rc_drv_enabled)
#define set_bit(idx, word) (*(word) = 1)
#define clear_bit(idx, word) (*(word) = 0)
#define PCIE_DBG(...) ((void)0)
#define PCIE_ERR(...) ((void)0)
#define mutex_lock(p) do { assert(!*(p)); *(p) = 1; } while (0)
#define mutex_unlock(p) do { assert(*(p)); *(p) = 0; } while (0)
#define spin_lock_irqsave(p, f) ((void)0)
#define spin_unlock_irqrestore(p, f) ((void)0)
#define spin_lock_irq(p) ((void)0)
#define spin_unlock_irq(p) ((void)0)
#define enable_irq(n) assert(0)
#define disable_irq(n) assert(0)
#define readl_relaxed(ptr) (2U << 16)
#define PCIE20_PARF_CLKREQ_IN_ENABLE 1
#define PCI_EXP_LNKSTA_CLS 15
#define MSM_PCIE_CONFIG_NO_L1SS_TO 1
#define msm_pcie_write_reg_field(...) ((void)0)
#define clk_set_parent(...) ((void)0)
#define msm_pcie_scale_link_bandwidth(d, n) assert((n) == 2)
#define msm_msi_config_access(d, on) (msi = (on))
static int msm_pcie_drv_send_rpmsg(struct msm_pcie_dev_t *d, int *msg)
{
	assert(0 && "CESTA has no RPMsg transport");
	return -EINVAL;
}
static int acquire(int resource)
{
	assert(!held[resource]);
	if (failure == resource)
		return -EAGAIN;
	held[resource] = true;
	return 0;
}
static void release(int resource)
{
	assert(held[resource]);
	held[resource] = false;
}
#define msm_pcie_vreg_init(d) acquire(VREG)
#define msm_pcie_vreg_deinit(d) release(VREG)
#define msm_pcie_genpd_gdsc_enable(d, pd) acquire(DOMAIN)
#define msm_pcie_genpd_gdsc_disable(d, pd) release(DOMAIN)
#define regulator_enable(r) acquire(CORE)
#define regulator_disable(r) release(CORE)
#define clk_prepare_enable(h) acquire(*(h))
#define clk_disable_unprepare(h) release(*(h))
static int msm_pcie_cesta_enable_drv(struct msm_pcie_dev_t *d, bool timeout)
{
	assert(!drv && held[CLOCK1] && held[CLOCK2]);
	if (failure == ARM)
		return -EINVAL;
	drv = true;
	timer = timeout;
	return 0;
}
static int msm_pcie_cesta_disable_drv(struct msm_pcie_dev_t *d)
{
	assert(drv && held[CLOCK1] && held[CLOCK2]);
	if (failure == D0)
		return -EIO;
	drv = timer = false;
	return 0;
}
static int msm_pcie_icc_vote(struct msm_pcie_dev_t *d, int speed, int width, bool idle)
{
	assert(speed == 2 && width == 1);
	/* The tag is updated even when committing the vote fails. */
	sleep_vote = idle;
	if (failure == (idle ? ICC_SLEEP : ICC_ACTIVE))
		return -EBUSY;
	return 0;
}
/* DRIVER FUNCTIONS */

static void verify(struct msm_pcie_dev_t *d, bool idle, bool arm_timer)
{
	assert(!d->recovery_lock && !d->setup_lock && !d->aspm_lock);
	assert(d->link_status == (idle ? MSM_PCIE_LINK_DRV : MSM_PCIE_LINK_ENABLED));
	assert(d->user_suspend == idle && d->cfg_access != idle);
	assert(drv == idle && sleep_vote == idle && msi == (d->lpi_enable || !idle));
	assert(timer == (idle && arm_timer) && pcie_drv.rc_drv_enabled == idle);
	for (int i = VREG; i <= PIPE2; i++) {
		if (i == D0 || i == ICC_ACTIVE)
			continue;
		if (d->gdsc_clk_drv_ss_nonvotable && (i == DOMAIN || i == CORE))
			assert(held[i]);
		else
			assert(held[i] != idle);
	}
}

int main(void)
{
	int c1 = CLOCK1, c2 = CLOCK2, p1 = PIPE1, p2 = PIPE2, unused = 0;
	struct msm_pcie_dev_t d = {
		.pcie_sm = &d, .cfg_access = true, .gdsc_pd_core = &d, .gdsc_core = &d,
		.num_clk = 4, .num_pipe_clk = 4,
		.clk = { {&c1}, {&unused, true}, {0}, {&c2} },
		.pipe_clk = { {&p1}, {0}, {&unused, true}, {&p2} },
		.current_link_speed = 2, .current_link_width = 1,
	};
	msi = true;
	for (int i = VREG; i <= PIPE2; i++)
		if (i != D0 && i != ICC_ACTIVE)
			held[i] = true;
	verify(&d, false, false);
	d.pcie_sm = NULL;
	assert(msm_pcie_drv_suspend(&d, 0) == -EINVAL);
	verify(&d, false, false);
	d.pcie_sm = &d;
	for (failure = ARM; failure <= ICC_SLEEP; failure++) {
		assert(msm_pcie_drv_suspend(&d, 0) == (failure == ARM ? -EINVAL : -EBUSY));
		verify(&d, false, false);
	}
	for (int i = 0; i < 100; i++) {
		bool arm_timer = !(i & 3);
		d.l1ss_sleep_disable = i & 2;
		d.lpi_enable = i & 4;
		d.gdsc_clk_drv_ss_nonvotable = i & 8;
		failure = 0;
		assert(!msm_pcie_drv_suspend(&d, i & 1));
		verify(&d, true, arm_timer);
		for (failure = VREG; failure <= PIPE2; failure++) {
			int expected = failure == ICC_ACTIVE ? -EBUSY : failure == D0 ? -EIO : -EAGAIN;
			if (d.gdsc_clk_drv_ss_nonvotable && (failure == DOMAIN || failure == CORE))
				continue;
			assert(msm_pcie_drv_resume(&d) == expected);
			verify(&d, true, arm_timer);
		}
		failure = 0;
		assert(!msm_pcie_drv_resume(&d));
		verify(&d, false, false);
	}
	puts("PASS PCIe CESTA: no RPMsg, failed suspend, power/ICC/clock retry, balanced L1SS and MSI over 100 cycles");
}
