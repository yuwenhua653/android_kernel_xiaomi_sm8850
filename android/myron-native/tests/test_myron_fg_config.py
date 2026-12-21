#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the gauge DT options and whether the persisted-counter job is scheduled."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

STUBS = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#ifndef EPROBE_DEFER
#define EPROBE_DEFER 517
#endif
#define IS_ENABLED(x) (x)
#define STRATEGY_FG_TERMINATED_BY_CP 0
#define dev_warn(dev, ...) (++warns)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) (++errors)
#define queue_delayed_work(wq, w, d) (++queued)
static int warns, errors, queued, storage, missing;
static bool region;
enum { CountryCN, CountryGlobal, CountryIndia };
struct mca_hwid { int country_version; };
static struct mca_hwid hw;
static const struct mca_hwid *mca_get_hwid_info(void) { return &hw; }
#define platform_fg_ops_get_device_name(ic, ptr) ((void)0)
struct device_node { int cp, ota, india, select; };
struct strategy_fg {
    struct {
        unsigned int terminated_by_cp, support_nvt1000_ota;
        bool show_model_by_country, support_qbg;
        const char *model_name, *model_name_gl, *model_name_in;
    } cfg;
    bool eu_policy_valid, is_eu_model, boot_update_soc, fg_init_flag;
    int eu_policy_errno;
};
static int prop(struct device_node *n, const char *key) {
    if (!strcmp(key,"terminated_by_cp")) return n->cp;
    if (!strcmp(key,"support_nvt1000_ota")) return n->ota;
    if (!strcmp(key,"show-model-by-country-version")) return n->select;
    if (!strcmp(key,"model-name-in")) return n->india;
    if (!strcmp(key,"model-name-global")) return missing ? 0 : 1;
    if (!strcmp(key,"model-name")) return 1;
    return 0;
}
#define of_find_property(node, name, len) prop(node,name)
static int mca_parse_dts_u32(struct device_node *n, const char *s, unsigned *out, unsigned def) {
    int p=prop(n,s);
    *out=p<=0 ? def : (unsigned)(p-1);
    if (p<=0) { errors++; return -EINVAL; }
    return 0;
}
static int mca_parse_dts_string(struct device_node *n, const char *s, const char **out) {
    if (prop(n,s)<=0) { errors++; return -EINVAL; }
    *out=s; return 0;
}
static int charger_partition_get_eu_model(bool *out) {
    if (!storage) *out=region;
    return storage;
}
'''

CASES = r'''
int main(void) {
    struct strategy_fg f = {0};
    struct device_node d = {0};
    const char *model = NULL;
    int rc=parse(&f,&d);
    assert(!f.cfg.terminated_by_cp && !f.cfg.support_nvt1000_ota);
    if (CONFIG_TARGET_PRODUCT_MYRON) assert(!rc && !errors);
    else assert(rc && errors);
    f.fg_init_flag=true;
    assert(!strategy_fg_ops_get_model_name(&f,&model) && !strcmp(model,"model-name"));
    for(int cp=1;cp<=2;cp++) for(int ota=1;ota<=2;ota++) {
        d=(struct device_node){cp,ota,1,1}; errors=0;
        assert(!parse(&f,&d) && !errors);
        assert(f.cfg.terminated_by_cp==(unsigned)(cp-1) && f.cfg.support_nvt1000_ota==(unsigned)(ota-1));
        hw.country_version=CountryIndia;
        assert(!strategy_fg_ops_get_model_name(&f,&model) && !strcmp(model,"model-name-in"));
    }
    for(int field=0;field<3;field++) {
        d=(struct device_node){2,2,1,0}; errors=0;
        if (!field) d.cp=-1;
        if (field==1) d.ota=-1;
        if (field==2) d.india=-1;
        parse(&f,&d); assert(errors);
    }
    d=(struct device_node){1,1,0,1}; f=(struct strategy_fg){.fg_init_flag=true};
    assert(parse(&f,&d));
    if (CONFIG_TARGET_PRODUCT_MYRON)
        assert(!strategy_fg_ops_get_model_name(&f,&model) && model && !strcmp(model,"model-name"));
    missing=1; f=(struct strategy_fg){.fg_init_flag=true}; assert(parse(&f,&d));
    if (CONFIG_TARGET_PRODUCT_MYRON) assert(strategy_fg_ops_get_model_name(&f,&model)==-ENODATA);
    int results[]={0,-EPROBE_DEFER,-EIO,-ENODEV,-EPROTO,-EACCES,-EOPNOTSUPP};
    for (unsigned i=0;i<sizeof(results)/sizeof(results[0]);i++) for(int eu=0;eu<2;eu++) {
        f=(struct strategy_fg){0}; warns=queued=0; storage=results[i]; region=eu;
        probe(&f);
        bool disabled=CONFIG_TARGET_PRODUCT_MYRON && (storage==-EACCES || storage==-EOPNOTSUPP);
        assert(queued==!disabled && warns==(!disabled && storage!=0));
        assert(f.eu_policy_errno==storage && f.eu_policy_valid==!storage);
        assert(f.is_eu_model==(!storage && eu) && f.boot_update_soc==(!storage && eu));
    }
    return 0;
}
'''


def source(root):
    path = root/'drivers/power/supply/mca/mca_strategy/strategy_fg/mca_strategy_fg.c'
    text = path.read_text(encoding='utf8')
    def function(name):
        start = text.index('static '+name+'(')
        return text[start:text.index('\n}', start)+2] + '\n'
    block = function('int strategy_fg_parse_dt')
    model = function('int strategy_fg_ops_get_model_name')
    probe = function('int strategy_fg_probe')
    return (STUBS + model +
            'static int parse(struct strategy_fg *fg,struct device_node *node) { int ret=0;\n' +
            block[block.index('/* P11U'):block.index('mca_parse_dts_u32(node, "support_fl4p0"')] +
            'return ret; }\n' + function('bool strategy_fg_storage_disabled') +
            function('int strategy_fg_read_eu_policy') +
            'static void probe(struct strategy_fg *fg) { int ret; bool check_counters;\n' +
            probe[probe.index('ret = strategy_fg_read_eu_policy'):probe.index('fg->batt_psy =')] +
            probe[probe.index('if (check_counters)'):probe.index('mca_log_info("%s probe end')] +
            '}\n' + CASES)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--kernel-root', type=Path, required=True)
    p.add_argument('--cc', default='cc')
    args = p.parse_args()
    with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parent if os.name=='nt' else None) as td:
        c = Path(td)/'test.c'
        exe = Path(td)/('test.exe' if os.name=='nt' else 'test')
        c.write_bytes(source(args.kernel_root).encode())
        for product in (0,1):
            subprocess.run([args.cc,'-std=gnu11','-O2','-Wall','-Wextra','-Werror',
                            '-DCONFIG_TARGET_PRODUCT_MYRON='+str(product),str(c),'-o',str(exe)],
                           check=True, timeout=40, env=dict(os.environ, TMP=td,TEMP=td,TMPDIR=td))
            subprocess.run([str(exe)],check=True,timeout=10)
            print('PASS FG DT, model, EU policy and stats scheduling, Myron =',product)
