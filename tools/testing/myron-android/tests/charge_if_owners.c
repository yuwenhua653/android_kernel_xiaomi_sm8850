/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
struct mca_charge_if_ops { const char *type_name; void *data; };
static struct mca_charge_if_ops *g_mca_charge_if_ops[1];
static int charge_if_lock, charge_if_srcu, drains;
#define mca_log_err(...) ((void)0)
#define rcu_access_pointer(p) (p)
#define rcu_assign_pointer(p, v) do { assert(charge_if_lock); (p) = (v); } while (0)
#define RCU_INIT_POINTER(p, v) rcu_assign_pointer(p, v)
static void mutex_lock(int *lock) { assert(!(*lock)++); }
static void mutex_unlock(int *lock) { assert(--(*lock) == 0); }
static int mca_charge_if_get_op_type(const char *name)
{ return strcmp(name, "quick") ? -1 : 0; }
static void synchronize_srcu(int *s)
{
    assert(!charge_if_lock && !g_mca_charge_if_ops[0]);
    drains++;
}
/* DRIVER FUNCTIONS */
int main(void)
{
    int old_data = 1, new_data = 2;
    struct mca_charge_if_ops old = {"quick", &old_data};
    struct mca_charge_if_ops next = {"quick", &new_data};
    assert(mca_charge_if_ops_register(NULL) < 0);
    assert(mca_charge_if_ops_unregister(NULL) == -EINVAL);
    assert(!mca_charge_if_ops_register(&old));
    assert(mca_charge_if_ops_register(&next) == -EBUSY);
    assert(g_mca_charge_if_ops[0]->data == &old_data);
    assert(mca_charge_if_ops_unregister(&next) == -ENOENT);
    assert(!drains && g_mca_charge_if_ops[0] == &old);
    assert(!mca_charge_if_ops_unregister(&old));
    assert(drains == 1 && !g_mca_charge_if_ops[0]);
    assert(!mca_charge_if_ops_register(&next));
    assert(mca_charge_if_ops_unregister(&old) == -ENOENT);
    assert(g_mca_charge_if_ops[0]->data == &new_data);
    assert(!mca_charge_if_ops_unregister(&next) && drains == 2);
    puts("PASS charge interface duplicate owner, stale unregister and withdrawal before reader drain");
}
