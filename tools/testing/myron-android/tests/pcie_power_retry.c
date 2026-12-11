// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#define PCIE_ERR(...) ((void)0)
#define PCIE_DBG(...) ((void)0)
#define GENPD_FLAG_ALWAYS_ON 1
struct generic_pm_domain { unsigned int flags; };
struct device { struct generic_pm_domain *pm_domain; int refs, get_error, put_error; };
struct regulator { int refs, get_error, put_error; };
struct msm_pcie_dev_t {
	struct device *gdsc_pd_core, *gdsc_pd_phy;
	struct regulator *gdsc_core, *gdsc_phy;
};
#define pd_to_genpd(p) (p)
static int __attribute__((unused)) pm_runtime_get_sync(struct device *d)
{
	d->refs++;
	return d->get_error;
}
static int __attribute__((unused)) pm_runtime_resume_and_get(struct device *d)
{
	if (d->get_error)
		return d->get_error;
	d->refs++;
	return 0;
}
static int pm_runtime_put_sync(struct device *d)
{
	assert(d->refs > 0);
	d->refs--;
	return d->put_error;
}
static int regulator_enable(struct regulator *r)
{
	if (r->get_error)
		return r->get_error;
	r->refs++;
	return 0;
}
static int regulator_disable(struct regulator *r)
{
	assert(r->refs > 0);
	if (r->put_error)
		return r->put_error;
	r->refs--;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct generic_pm_domain core_pd = {}, phy_pd = {};
	struct device core = { .pm_domain = &core_pd }, phy = { .pm_domain = &phy_pd };
	struct regulator core_reg = {}, phy_reg = {};
	struct msm_pcie_dev_t dev = {
		.gdsc_pd_core = &core, .gdsc_pd_phy = &phy,
		.gdsc_core = &core_reg, .gdsc_phy = &phy_reg,
	};

	core.get_error = -ETIMEDOUT;
	assert(msm_pcie_genpd_gdsc_init(&dev) == -ETIMEDOUT);
	assert(!core.refs && !phy.refs && !core_pd.flags && !phy_pd.flags);
	core.get_error = 0;
	phy.get_error = -EIO;
	assert(msm_pcie_genpd_gdsc_init(&dev) == -EIO);
	assert(!core.refs && !phy.refs && !core_pd.flags && !phy_pd.flags);
	core.put_error = -EBUSY;
	assert(msm_pcie_genpd_gdsc_init(&dev) == -EIO);
	assert(!core.refs && !phy.refs);
	core.put_error = phy.get_error = 0;
	assert(!msm_pcie_genpd_gdsc_init(&dev));
	assert(core.refs == 1 && phy.refs == 1 && core_pd.flags && phy_pd.flags);
	assert(!msm_pcie_genpd_gdsc_disable(&dev, &phy));
	assert(!msm_pcie_genpd_gdsc_disable(&dev, &core));
	core_reg.get_error = -EAGAIN;
	assert(msm_pcie_reg_gdsc_init(&dev) == -EAGAIN);
	assert(!core_reg.refs && !phy_reg.refs);
	core_reg.get_error = 0;
	phy_reg.get_error = -EIO;
	assert(msm_pcie_reg_gdsc_init(&dev) == -EIO);
	assert(!core_reg.refs && !phy_reg.refs);
	core_reg.put_error = -EBUSY;
	assert(msm_pcie_reg_gdsc_init(&dev) == -EIO);
	assert(core_reg.refs == 1 && !phy_reg.refs);
	core_reg.put_error = 0;
	assert(!regulator_disable(&core_reg));
	phy_reg.get_error = 0;
	assert(!msm_pcie_reg_gdsc_init(&dev));
	assert(!regulator_disable(&phy_reg) && !regulator_disable(&core_reg));
	puts("PASS PCIe power: failed gets balanced; both PHY rollback paths preserve original error; cleanup failure visible and retry succeeds");
}
