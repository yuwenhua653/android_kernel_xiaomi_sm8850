/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define EPROBE_DEFER 517
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR_OR_ZERO(p) ((intptr_t)(p) < 0 ? (int)(intptr_t)(p) : 0)
struct device { const char *name; };
struct platform_device { struct device dev; };
struct device_node { bool available,compatible; };
struct power_supply { int unused; };
struct power_supply_config { void *fwnode,*drv_data; char **supplied_to; unsigned num_supplicants; };
struct mr_device { struct device *dev; struct power_supply *psy; int supply_desc; };
static struct device_node node={true,true};
static struct platform_device business={.dev={"soc:mca_business_charger"}};
static struct device owner={"soc:pmic-glink:mca,adsp_glink"};
static struct power_supply supply;
static struct device_node *found_node;
static struct platform_device *found_device;
static int node_puts,device_puts,register_calls,register_error;
static struct mr_device *expected_context;
static char *mr_supplied_to[]={"battery"};
static struct device_node *of_find_node_by_path(const char *path) {
    assert(!strcmp(path,"/soc/mca_business_charger"));return found_node;
}
static bool of_device_is_available(struct device_node *n){return n->available;}
static bool of_device_is_compatible(struct device_node *n,const char *name){assert(!strcmp(name,"mca,business_charger"));return n->compatible;}
static void of_node_put(struct device_node *n){if(n)node_puts++;}
static struct platform_device *of_find_device_by_node(struct device_node *n){assert(n==&node);return found_device;}
static void *dev_fwnode(struct device *d){return d;}
static void put_device(struct device *d){assert(d==&business.dev);device_puts++;}
static const char *dev_name(struct device *d){return d->name;}
#define dev_info(d,fmt,...) do { assert((d)==&owner); if (0) printf(fmt, ##__VA_ARGS__); } while(0)
static struct power_supply *power_supply_register(struct device *parent,void *desc,struct power_supply_config *cfg) {
    register_calls++;
    assert(parent==&business.dev && parent!=&owner);
    assert(desc==&expected_context->supply_desc && cfg->fwnode==&business.dev);
    assert(cfg->drv_data==expected_context && cfg->supplied_to==mr_supplied_to && cfg->num_supplicants==1);
    return register_error ? ERR_PTR(register_error) : &supply;
}
/* DRIVER FUNCTIONS */
int main(void) {
    for(int mode=0;mode<6;mode++) {
        struct mr_device m={.dev=&owner};expected_context=&m;
        node.available=mode!=1;node.compatible=mode!=2;
        found_node=mode==0?NULL:&node;found_device=mode==3?NULL:&business;
        node_puts=device_puts=register_calls=0;register_error=mode==4?-ENOMEM:0;
        int rc=mr_register_supply(&m);
        assert(node_puts==(mode!=0));
        assert(device_puts==(mode>=4));assert(register_calls==(mode>=4));
        assert(rc==(mode<3?-ENODEV:mode==3?-EPROBE_DEFER:mode==4?-ENOMEM:0));
        if(mode==5) assert(m.psy==&supply);
    }
    puts("PASS USB native parent: missing/disabled/wrong node, deferred parent, registration failure, correct parent/fwnode/context and balanced references");
}
