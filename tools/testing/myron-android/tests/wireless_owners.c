// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#define WIRELESS_ROLE_MAX 2
#define GFP_KERNEL 0
struct platform_class_wireless_ops { int unused; };
struct platform_wireless_class_ops_data {
	struct platform_class_wireless_ops *ops;
	void *data;
};
static struct platform_wireless_class_ops_data *platform_wireless_data[WIRELESS_ROLE_MAX];
static int wireless_ops_lock, wireless_ops_srcu, drains;
static bool alloc_fail;
static void mutex_lock(int *lock) { assert(!(*lock)++); }
static void mutex_unlock(int *lock) { assert(--(*lock) == 0); }
#define lockdep_is_held(x) (*(x))
#define rcu_access_pointer(p) (p)
#define srcu_dereference(p, s) (p)
#define rcu_assign_pointer(p, v) do { assert(wireless_ops_lock); (p)=(v); } while (0)
#define rcu_dereference_protected(p, held) ((void)(held), (p))
#define RCU_INIT_POINTER(p, v) rcu_assign_pointer(p, v)
static void *kzalloc(size_t n, int flags) { return alloc_fail ? NULL : calloc(1,n); }
static void kfree(void *p) { free(p); }
static void synchronize_srcu(int *s) { assert(!wireless_ops_lock); drains++; }
/* DRIVER FUNCTIONS */
int main(void)
{
	int a, b;
	struct platform_class_wireless_ops oa = {0}, ob = {0};
	assert(platform_class_wireless_register_ops(0,NULL,&oa) == -EOPNOTSUPP);
	assert(platform_class_wireless_register_ops(2,&a,&oa) == -EOPNOTSUPP);
	alloc_fail = true;
	assert(platform_class_wireless_register_ops(0,&a,&oa) == -ENOMEM);
	alloc_fail = false;
	assert(!platform_class_wireless_register_ops(0,&a,&oa));
	assert(platform_wireless_class_get_ic_ops(0)->data == &a);
	assert(platform_class_wireless_register_ops(0,&b,&ob) == -EBUSY);
	assert(platform_class_wireless_unregister_ops(0,&b,&ob) == -ENOENT);
	assert(!drains && platform_wireless_class_get_ic_ops(0)->ops == &oa);
	assert(!platform_class_wireless_unregister_ops(0,&a,&oa));
	assert(drains == 1 && !platform_wireless_class_get_ic_ops(0));
	assert(!platform_class_wireless_register_ops(0,&b,&ob));
	assert(platform_wireless_class_get_ic_ops(0)->data == &b);
	assert(!platform_class_wireless_unregister_ops(0,&b,&ob));
	assert(drains == 2);
	puts("PASS wireless ops provider ownership, allocation failure, duplicate registration and synchronized detach");
	return 0;
}
