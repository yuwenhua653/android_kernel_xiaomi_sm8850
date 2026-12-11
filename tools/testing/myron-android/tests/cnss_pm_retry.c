// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <errno.h>
#include <stdio.h>
#define cnss_pr_err(...) ((void)0)
#define cnss_fatal_err(...) ((void)0)
#define PCI_LINK_UP 1
#define PCI_LINK_DOWN 0
#define SAVE_PCI_CONFIG_SPACE 1
#define RESTORE_PCI_CONFIG_SPACE 0
#define PCI_D3hot 3
#define CNSS_MHI_SUSPEND 1
#define CNSS_MHI_RESUME 2
#define CNSS_DRIVER_RECOVERY 3
#define test_bit(n, p) (!!(*(p) & (1ul << (n))))
typedef int pci_power_t;
struct device { int dummy; };
struct pci_saved_state { int value; };
struct pci_dev { struct device dev; int refs; bool master; };
struct cnss_plat_data { unsigned long driver_state; };
struct cnss_pci_data {
	struct pci_dev *pci_dev;
	struct cnss_plat_data *plat_priv;
	struct pci_saved_state *saved_state, *default_state;
	bool pci_link_down_ind, pci_link_state, drv_connected_last;
	unsigned long mhi_state;
};
static int save_error, load_error, alloc_fail, power_error, link_error;
static int enable_error, suspend_error, resume_error;
static int live, enables, resumes, linkups, restores;
static void kfree(void *p) { if (p) { live--; free(p); } }
static int pci_save_state(struct pci_dev *p) { return save_error; }
static struct pci_saved_state *pci_store_saved_state(struct pci_dev *p)
{
	struct pci_saved_state *s;

	if (alloc_fail)
		return NULL;
	s = calloc(1, sizeof(*s));
	assert(s);
	live++;
	return s;
}
static int pci_load_saved_state(struct pci_dev *p, struct pci_saved_state *s)
{
	assert(s);
	return load_error;
}
static int __attribute__((unused)) pci_load_and_free_saved_state(struct pci_dev *p, struct pci_saved_state **s)
{
	int ret = pci_load_saved_state(p, *s);

	kfree(*s);
	*s = NULL;
	return ret;
}
static void pci_restore_state(struct pci_dev *p) { restores++; }
static bool pci_is_enabled(struct pci_dev *p) { return p->refs > 0; }
static int pci_enable_device(struct pci_dev *p)
{
	enables++;
	if (enable_error)
		return enable_error;
	p->refs++;
	return 0;
}
static void pci_disable_device(struct pci_dev *p) { assert(p->refs > 0); p->refs--; }
static void pci_clear_master(struct pci_dev *p) { p->master = false; }
static void pci_set_master(struct pci_dev *p) { assert(p->refs); p->master = true; }
static int pci_set_power_state(struct pci_dev *p, pci_power_t state) { return power_error; }
static void cnss_pci_link_down(struct device *d) { }
static int cnss_set_pci_link(struct cnss_pci_data *p, bool up)
{
	if (up)
		linkups++;
	return link_error;
}
static int cnss_pci_set_mhi_state(struct cnss_pci_data *p, int state)
{
	assert(p->pci_link_state == PCI_LINK_UP);
	if (state == CNSS_MHI_SUSPEND) {
		assert(!test_bit(CNSS_MHI_SUSPEND, &p->mhi_state));
		if (suspend_error)
			return suspend_error;
		p->mhi_state |= 1ul << CNSS_MHI_SUSPEND;
	} else {
		assert(test_bit(CNSS_MHI_SUSPEND, &p->mhi_state));
		assert(p->pci_dev->refs && p->pci_dev->master);
		resumes++;
		if (resume_error)
			return resume_error;
		p->mhi_state &= ~(1ul << CNSS_MHI_SUSPEND);
	}
	return 0;
}
int cnss_pci_resume_bus(struct cnss_pci_data *p);
/* DRIVER FUNCTIONS */
static struct pci_dev dev;
static struct cnss_plat_data plat;
static struct cnss_pci_data priv;
static void fresh(void)
{
	assert(!live);
	dev = (struct pci_dev) { .refs = 1, .master = true };
	plat = (struct cnss_plat_data) {};
	priv = (struct cnss_pci_data) { .pci_dev = &dev, .plat_priv = &plat, .pci_link_state = PCI_LINK_UP };
	save_error = load_error = alloc_fail = power_error = link_error = 0;
	enable_error = suspend_error = resume_error = 0;
	enables = resumes = linkups = restores = 0;
}
static void active(void)
{
	assert(priv.pci_link_state == PCI_LINK_UP && dev.refs == 1 && dev.master);
	assert(!test_bit(CNSS_MHI_SUSPEND, &priv.mhi_state) && !live);
}
int main(void)
{
	/* Successful repeated calls must not duplicate enable or MHI resume. */
	fresh();
	for (int i = 0; i < 100; i++) {
		assert(!cnss_pci_suspend_bus(&priv));
		assert(!dev.refs && !priv.pci_link_state && live == 1);
		assert(!cnss_pci_resume_bus(&priv));
		assert(!cnss_pci_resume_bus(&priv));
		active();
	}
	assert(enables == 100 && resumes == 100);
	fresh();
	assert(!cnss_pci_suspend_bus(&priv));
	enable_error = -ENXIO;
	assert(cnss_pci_resume_bus(&priv) == -ENXIO && !resumes);
	assert(priv.pci_link_state == PCI_LINK_UP);
	enable_error = 0;
	assert(!cnss_pci_resume_bus(&priv));
	assert(linkups == 1 && enables == 2 && resumes == 1);
	active();
	fresh();
	assert(!cnss_pci_suspend_bus(&priv));
	resume_error = -EBUSY;
	assert(cnss_pci_resume_bus(&priv) == -EBUSY);
	assert(cnss_pci_suspend_bus(&priv) == -EBUSY);
	resume_error = 0;
	assert(!cnss_pci_resume_bus(&priv));
	assert(enables == 1 && resumes == 2);
	active();
	fresh();
	assert(!cnss_pci_suspend_bus(&priv));
	load_error = -EINVAL;
	assert(cnss_pci_resume_bus(&priv) == -EINVAL && !resumes);
	assert(priv.saved_state && live == 1);
	load_error = 0;
	assert(!cnss_pci_resume_bus(&priv));
	assert(enables == 1);
	active();
	fresh();
	link_error = -ENOLINK;
	assert(cnss_pci_suspend_bus(&priv) == -ENOLINK);
	active();
	fresh();
	link_error = -ENOLINK;
	enable_error = -ENXIO;
	assert(cnss_pci_suspend_bus(&priv) == -ENOLINK);
	assert(test_bit(CNSS_MHI_SUSPEND, &priv.mhi_state) && !dev.refs);
	link_error = enable_error = 0;
	assert(!cnss_pci_resume_bus(&priv));
	active();
	fresh();
	alloc_fail = 1;
	assert(cnss_pci_suspend_bus(&priv) == -ENOMEM);
	active();
	fresh();
	save_error = -EIO;
	assert(cnss_pci_suspend_bus(&priv) == -EIO);
	active();
	fresh();
	power_error = -EIO;
	assert(cnss_pci_suspend_bus(&priv) == -EIO);
	active();
	fresh();
	suspend_error = -EAGAIN;
	assert(cnss_pci_suspend_bus(&priv) == -EAGAIN);
	active();
	fresh();
	priv.drv_connected_last = true;
	assert(!cnss_pci_suspend_bus(&priv));
	assert(!cnss_pci_resume_bus(&priv));
	assert(!enables);
	active();
	puts("PASS CNSS PM: 100 cycles; partial enable/config/MHI resumes retry; no duplicate references; failed save/power/link and rollback errors preserved");
}
