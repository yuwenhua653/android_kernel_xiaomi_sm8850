#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the actual IOVA iterator, v4 stats iterator and UFS clock helper."""
from pathlib import Path
import re, subprocess, tempfile
K = Path(__file__).resolve().parents[4]

def extract(code, expr):
    m = re.search(expr, code, re.M | re.S)
    if not m:
        raise RuntimeError(expr)
    return m.group(0) + '\n'

def source():
    cc = K / "drivers/clk/qcom"
    gcc = (cc/"gcc-canoe.c").read_text()
    for f in ("gcc", "dispcc", "camcc", "gpucc", "evacc", "cambistmclkcc"):
        s = (cc/(f+"-canoe.c")).read_text()
        assert (".sync_gdscs = true" in s) == (f in ("gcc","dispcc")), f
    assert re.search(r"gcc_ufs_phy_axi_clk = \{\s*\.halt_reg = 0x77018,", gcc)
    assert gcc.count("qcom_branch_set_force_mem_core(regmap, gcc_ufs_phy_axi_clk, true);") == 1
    assert "gcc_ufs_phy_ice_core_clk.halt_reg" in gcc
    branches = (cc/"clk-branch.h").read_text()
    io = (K/"drivers/iommu/of_iommu.c").read_text()
    st = (K/"drivers/soc/qcom/qcom_stats.c").read_text()
    assert '"qcom,rpmh-stats-v4", .data = &rpmh_v4_sleep' in st
    assert 'config->ddr_stats_offset ? qmp_get' in st
    return pre + extract(branches,r'^#define CBCR_FORCE_MEM_CORE_ON[^\n]+') + \
        extract(branches,r'^static inline void qcom_branch_set_force_mem_core\(.*?^\}') + \
        extract(io,r'^void of_iommu_get_resv_regions\(.*?^\}') + \
        ''.join(extract(st, r'^struct '+n+r' \{.*?^\};') for n in
                ('stats_config','stats_data','sleep_stats','appended_stats')) + \
        extract(st,r'^static const struct stats_config rpmh_v4_sleep = \{.*?^\};') + \
        stub + extract(st,r'^static void qcom_create_soc_sleep_stat_files\(.*?^\}') + cases

pre = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef unsigned int u32, __be32;
typedef unsigned long long u64, phys_addr_t;
#define BIT(n) (1u << (n))
struct regmap { u32 bits; };
struct clk_branch { u32 halt_reg; };
static void regmap_update_bits(struct regmap *m, u32 addr, u32 mask, u32 val)
{
    assert(addr == 0x77018 && mask == BIT(14));
    m->bits = (m->bits & ~mask) | (val & mask);
}
#define IS_ENABLED(x) 1
#define IOMMU_READ 1
#define IOMMU_WRITE 2
#define IOMMU_CACHE 4
#define GFP_KERNEL 0
#define __iomem
struct device_node { int id; };
struct device { struct device_node *of_node; };
struct of_phandle_iterator { struct device_node *node; };
struct list_head { int n; };
struct resource { int x; };
struct iommu_resv_region { int list; };
enum iommu_resv_type { RESV };
static struct device_node nodes[] = {{0},{1},{2},{3}};
static int refs, errors, warns, calls;
static struct iommu_resv_region region;
static const u32 data[][6] = {{0},{1,0,0,1,44,2},{1,42,0,1,64,4},{1,72,8,0,0,0}};
#define of_for_each_phandle(it,err,src,n,a,b) for ((it)->node=nodes+1; (it)->node<nodes+4; (it)->node++)
#define of_property_present(a,b) false
#define of_address_to_resource(a,b,c) 0
#define dev_err(d,...) errors++
#define dev_warn(d,...) warns++
#define of_get_property(np,k,s) (*(s)=((np)->id==3?12:24),data[(np)->id])
#define be32_to_cpup(p) (*(p))
#define of_dma_is_coherent(np) false
#define iommu_resv_region_get_type(a,b,c,d) RESV
#define list_add_tail(a,b) ((b)->n++)
#define __free(x) __attribute__((cleanup(drop)))
static struct device_node *of_find_node_by_phandle(u32 id)
{
    assert(id==1); refs++; return nodes;
}
static void drop(struct device_node **n) { assert(*n==nodes && refs==1); refs--; }
static const u32 *of_translate_dma_region(struct device_node *np,const u32 *p, u64 *a,size_t *l)
{
    calls++;
    if (!*p) return NULL;
    *a = p[0]; *l = p[1]; return p+2;
}
static struct iommu_resv_region *iommu_alloc_resv_region(u64 a,size_t l,int prot,
                                                        enum iommu_resv_type t,int gfp)
{
    assert((a==64 && l==4) || (a==72 && l==8));
    assert(t==RESV && prot==3);
    return &region;
}
"""
stub = r"""
struct dentry { int n; };
#define RPM_DYNAMIC_ADDR 0x14
#define RPM_DYNAMIC_ADDR_MASK 0xffff
static unsigned char ram[0x400];
static int idx;
static const u32 tags[] = { 0x64736f61,0x64737863,0x20726464 };
static u32 readl(void *p)
{
    assert(idx<3 && p == ram+0x48+idx*32);
    return tags[idx++];
}
static void strim(char *s) { if(s[3]==' ')s[3]=0; }
static int qcom_soc_sleep_stats_fops;
static void debugfs_create_file(const char *name, int mode, struct dentry *root,
                                struct stats_data *d,int *ops)
{
    assert(mode==0400 && root->n<3);
    assert(d->base==ram+0x48+root->n*32);
    assert(!memcmp(name, &tags[root->n], root->n==2?3:4));
    root->n++;
}
"""
cases = r"""
int main(void)
{
    struct regmap m = { .bits=0x12340801 };
    struct clk_branch axi = { .halt_reg=0x77018 };
    struct device dev = { nodes };
    struct list_head l = {0};
    struct stats_data stats[3] = {0};
    struct dentry root = {0};
    qcom_branch_set_force_mem_core(&m,axi,true);
    assert(m.bits == 0x12344801);
    of_iommu_get_resv_regions(&dev,&l);
    assert(calls==4 && errors==1 && warns==1 && l.n==2 && !refs);
    assert(!rpmh_v4_sleep.ddr_stats_offset && !rpmh_v4_sleep.dynamic_offset);
    assert(rpmh_v4_sleep.num_records == 3 && sizeof(struct sleep_stats)==32);
    qcom_create_soc_sleep_stat_files(&root,ram,stats,&rpmh_v4_sleep);
    assert(root.n==3 && idx==3);
    puts("PASS v64 UFS AXI mask, invalid and zero-length IOVAs, node refs, three fixed RPMh counters");
}
"""
if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp)/'v64.c'
        c.write_text(source())
        exe = c.with_suffix('')
        subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-Wno-unused-but-set-variable',
                        '-Wno-sign-compare','-fsanitize=undefined','-fno-sanitize-recover=all',
                        str(c),'-o',str(exe)],check=True)
        subprocess.run([str(exe)], check=True)
