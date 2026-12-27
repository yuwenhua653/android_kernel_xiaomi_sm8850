// SPDX-License-Identifier: GPL-2.0-only
/* Mock device registration only. No invocation or credentials are supplied. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

struct device { int dummy; };
struct platform_device { struct device dev; };
struct qcom_tzmem_pool_config { unsigned int policy, max_size; };
struct cdev { void *owner; };
static struct cdev smcinvoke_cdev;
static struct device node;
static const char *root;
static bool si_ready, scm, bridge;
static int published, mem_error, wq;
static void *msg_pool;
static unsigned long long cookie;

#define EPROBE_DEFER 517
#define of_machine_is_compatible(name) (!strcmp(root, name))
#define qcom_scm_is_available() scm
#define qcom_tzmem_shm_bridge_enabled() bridge
#define QCOM_TZMEM_POLICY_ON_DEMAND 1
#define SZ_32M (32U << 20)
#define smp_load_acquire(ptr) (*(ptr))
#define smp_store_release(ptr, val) (*(ptr) = (val))
#define dev_err_probe(dev, err, ...) (err)
#define devm_qcom_tzmem_pool_new(dev, config) (dev)
#define IS_ERR(p) (!(p))
#define PTR_ERR(p) (-ENOMEM)
#define dma_set_mask_and_coherent(dev, mask) 0
#define init_si_core_wq() (++wq, 0)
#define destroy_si_core_wq() (--wq)
#define mem_object_init(pdev) mem_error
#define get_random_u64() 1
#define SMCI_DEVICE_NAME "smcinvoke"
#define alloc_chrdev_region(p, base, count, name) (*(p) = 1, 0)
#define pr_err(...) ((void)0)
#define class_create(name) ((struct class *)&node)
#define cdev_init(...) ((void)0)
#define THIS_MODULE NULL
#define cdev_add(...) 0
#define device_create(cls, parent, id, data, name) (++published, &node)
#define cdev_del(dev) ((void)0)
#define class_destroy(cls) ((void)0)
#define unregister_chrdev_region(dev, count) ((void)0)

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

int main(void)
{
	struct platform_device dev = { 0 };
	const char *supported[] = { "qcom,canoe", "qcom,canoep" };

	root = "qcom,other";
	scm = bridge = true;
	assert(si_core_probe(&dev) == -ENODEV);
	assert(smcinvoke_probe(&dev) == -ENODEV);
	assert(!si_core_ready() && !wq && !published);
	for (unsigned int i = 0; i < 2; i++) {
		root = supported[i];
		scm = bridge = si_ready = false;
		published = wq = 0;
		assert(smcinvoke_probe(&dev) == -EPROBE_DEFER);
		assert(si_core_probe(&dev) == -EPROBE_DEFER);
		scm = true;
		assert(si_core_probe(&dev) == -EOPNOTSUPP);
		assert(smcinvoke_probe(&dev) == -EPROBE_DEFER);
		bridge = true;
		mem_error = -ENOMEM;
		assert(si_core_probe(&dev) == -ENOMEM);
		assert(!si_core_ready() && !wq && !published);
		assert(smcinvoke_probe(&dev) == -EPROBE_DEFER);
		mem_error = 0;
		assert(!si_core_probe(&dev));
		assert(si_core_ready() && wq == 1 && !published);
		assert(!smcinvoke_probe(&dev) && published == 1);
	}
	puts("PASS Canoe/CanoeP SMCInvoke probe, SCM deferral, SHM requirement and memory failure");
	return 0;
}
