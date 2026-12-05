#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the two-provider reporting group with modeled device resources."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1] / 'drivers/power/supply/mca'
header = (root / 'include/mca/common/mca_nezha_report.h').read_text()
header = header[header.index('static inline struct platform_device'):header.index('#if IS_ENABLED')]
driver = (root / 'mca_strategy/mca_strategy_class.c').read_text()
driver = driver[driver.index('static DEFINE_MUTEX(nezha_source_lock)'):driver.index('EXPORT_SYMBOL_GPL(devm_nezha_register_source)')]

model = r'''
#include <stdbool.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>

struct device_node { const char *name; bool available; };
struct action { void (*remove)(void *); void *arg; };
struct device {
    struct device *parent;
    struct device_node *of_node;
    struct action actions[2];
    int count;
};
struct platform_device { struct device dev; };
struct power_supply_desc { const char *name; void *set_property, *property_is_writeable; };
struct power_supply_config { int unused; };
struct power_supply { int unused; };
static struct device_node soc = {"soc"}, board = {"mca_business_charger"};
static struct device parent = {.of_node=&soc};
static struct power_supply fallback;
static bool missing;
static int groups, supplies, fail, step;

#define IS_ERR(x) ((unsigned long)(x) >= (unsigned long)-4095)
#define IS_ERR_OR_NULL(x) (!(x) || IS_ERR(x))
#define ERR_PTR(e) ((void *)(long)(e))
#define ERR_CAST(p) ((void *)(p))
#define PLATFORM_DEVID_NONE -1
#define DEFINE_MUTEX(x) int x
#define mutex_lock(p) ((void)(p))
#define mutex_unlock(p) ((void)(p))
#define guard(x) mutex_lock
#define dev_info(...) ((void)0)
#define of_node_put(x) ((void)(x))
#define of_node_name_eq(n,x) (!strcmp((n)->name,(x)))
#define of_device_is_available(n) ((n)->available)
#define of_device_is_compatible(n,x) ((n)==&board && !strcmp(x,"mca,business_charger"))
static struct device_node *of_get_child_by_name(struct device_node *n, const char *name)
{
    assert(n==&soc);
    return missing || strcmp(name,board.name) ? NULL : &board;
}
static struct platform_device *platform_device_register_data(struct device *p,
        const char *name, int id, void *data, size_t size)
{
    assert(p==&parent && !strcmp(name,"soc:mca_business_charger"));
    if (++step==fail) return ERR_PTR(-ENOMEM);
    assert(!groups++);
    return calloc(1,sizeof(struct platform_device));
}
static void platform_device_unregister(struct platform_device *p)
{
    assert(groups==1 && !supplies);
    --groups;
    free(p);
}
static struct power_supply *power_supply_register(struct device *d,
        const struct power_supply_desc *desc, const struct power_supply_config *cfg)
{
    assert(groups==1);
    if (++step==fail) return ERR_PTR(-ENOMEM);
    ++supplies;
    return calloc(1,sizeof(struct power_supply));
}
#define devm_power_supply_register(d,desc,cfg) (&fallback)
static void power_supply_unregister(void *p)
{
    assert(groups==1 && supplies>0);
    --supplies;
    free(p);
}
static int devm_add_action_or_reset(struct device *d, void (*f)(void *), void *arg)
{
    if (++step==fail) {
        f(arg);
        return -ENOMEM;
    }
    assert(d->count<2);
    d->actions[d->count++]=(struct action){f,arg};
    return 0;
}
static void unbind(struct device *d)
{
    while (d->count) {
        struct action a=d->actions[--d->count];
        a.remove(a.arg);
    }
}
'''
test = r'''
int main(void)
{
    struct device p[2]={{.parent=&parent},{.parent=&parent}};
    struct power_supply_desc desc[2]={{.name="usb"},{.name="wireless"}};
    struct power_supply_config cfg={0};

    for (int remove_first=0; remove_first<2; ++remove_first) {
        for (fail=0; fail<=7; ++fail) {
            int errors=0;
            step=0;
            for (int i=0;i<2;i++) {
                if (IS_ERR(devm_nezha_register_source(&p[i],&desc[i],&cfg))) {
                    errors++;
                    unbind(&p[i]);
                }
            }
            assert(errors==!!fail && supplies==2-errors && groups==1);
            unbind(&p[remove_first]);
            unbind(&p[1-remove_first]);
            assert(!supplies && !groups && !nezha_sources && !nezha_source_users);
        }
    }
    board.available=true;
    assert(devm_nezha_register_source(p,desc,&cfg)==&fallback);
    board.available=false;
    missing=true;
    assert(devm_nezha_register_source(p,desc,&cfg)==&fallback);
    desc->set_property=p;
    assert(IS_ERR(devm_nezha_register_source(p,desc,&cfg)));
    assert(!groups && !supplies);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp) / 'test.c'
    binary = Path(tmp) / 'test'
    src.write_text(model + header + driver + test)
    subprocess.run([os.getenv('CC', 'cc'), '-std=c11', '-fsanitize=address,undefined',
                    str(src), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('PASS read-only source ownership, both detach orders and seven probe failures')
