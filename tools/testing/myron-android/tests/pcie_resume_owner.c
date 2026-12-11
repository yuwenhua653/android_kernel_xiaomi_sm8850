// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
typedef uint32_t u32;
#define PCIE_ERR(...) ((void)0)
#define PCIE_DBG(...) ((void)0)
struct list_head { struct list_head *next, *prev; };
struct pci_dev { int unused; };
struct msm_pcie_device_info { struct pci_dev *dev; struct list_head pcidev_node; };
struct msm_pcie_dev_t {
	struct pci_dev *dev;
	struct list_head susp_ep_list, enum_ep_list;
	int recovery_lock, enumerate_lock;
	bool power_on, user_suspend;
};
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define list_for_each_entry_safe(it, tmp, head, member) \
	for (struct list_head *pos = (head)->next, *next = pos->next; \
	     pos != (head) && ((it) = container_of(pos, struct msm_pcie_device_info, member), \
		(tmp) = NULL, 1); pos = next, next = pos->next)
static void init_list(struct list_head *h) { h->next = h->prev = h; }
static void list_del(struct list_head *n) { n->prev->next = n->next; n->next->prev = n->prev; }
static void list_add_tail(struct list_head *n, struct list_head *h)
{
	n->next = h;
	n->prev = h->prev;
	h->prev->next = n;
	h->prev = n;
}
static void mutex_lock(int *l) { assert(!*l); *l = 1; }
static void mutex_unlock(int *l) { assert(*l); *l = 0; }
static struct msm_pcie_dev_t *active_dev;
static int resume_error, calls;
static int msm_pcie_pm_resume(struct pci_dev *d, void *u, void *data, u32 options)
{
	calls++;
	if (resume_error)
		return resume_error;
	active_dev->power_on = true;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct pci_dev root = {}, ep = {};
	struct msm_pcie_device_info info = { .dev = &ep };
	struct msm_pcie_dev_t dev = { .dev = &root, .user_suspend = true };

	active_dev = &dev;
	init_list(&dev.susp_ep_list);
	init_list(&dev.enum_ep_list);
	list_add_tail(&info.pcidev_node, &dev.susp_ep_list);
	resume_error = -ETIMEDOUT;
	assert(msm_pcie_handle_pm_resume(&dev, NULL, &ep, 0) == -ETIMEDOUT);
	assert(dev.user_suspend && !dev.power_on && dev.susp_ep_list.next == &info.pcidev_node);
	assert(!dev.recovery_lock && !dev.enumerate_lock);
	resume_error = 0;
	assert(!msm_pcie_handle_pm_resume(&dev, NULL, &ep, 0));
	assert(!dev.user_suspend && dev.power_on && dev.enum_ep_list.next == &info.pcidev_node);
	assert(calls == 2 && !dev.recovery_lock && !dev.enumerate_lock);
	dev.user_suspend = true;
	assert(!msm_pcie_handle_pm_resume(&dev, NULL, &ep, 0));
	assert(!dev.user_suspend && calls == 2);
	puts("PASS PCIe resume ownership: failed resume stays suspended; endpoint list and locks recover; success and already-on clear ownership");
}
