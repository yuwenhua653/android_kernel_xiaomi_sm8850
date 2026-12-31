#!/usr/bin/env python3
"""Compile the wired policy's voter and cycle paths with mocked providers."""
import os
from pathlib import Path
from subprocess import run
import sys
from tempfile import TemporaryDirectory

source = Path("drivers/power/supply/mca/mca_strategy/strategy_charger/mca_strategy_quickchg.c")
root = Path(sys.argv[1]) if len(sys.argv) == 2 else Path.cwd()
s = (root / source).read_text()

def section(start, end, pos=0):
    i = s.index(start, pos)
    return s[i:s.index(end, i)]

voters = section('info->input_suspend_voter = mca_find_votable(', 'info->dev = &pdev->dev;',
                 s.index('static int mca_quick_charge_probe('))
stop = section('memset(&(info->proc_data.secure_info)', 'if (info->proc_data.charge_flag !=')
cycle = section('static const int batt_para_cc_thr_list[]', 'static void\nmca_quick_charge_parse_vstep_para')
sample = section('static bool mca_quick_charge_sample_ready(void)', 'static int mca_quick_charge_cell_zone')
code = r"""
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s\n", #x); return 1; } } while (0)
#define EPROBE_DEFER 517
#define ARRAY_SIZE(a) ((int)(sizeof(a) / sizeof(a[0])))
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define mca_quick_charge_diag_finish(stage,ret,dep) (ret)
#define of_property_read_bool(node,key) ((node) && strcmp((key),"support-base-flip")==0)
#define mca_get_client_vote(voter,client) 0
#define platform_class_buckchg_ops_set_term_volt(role,v) (term_writes++, (v))
#define MCA_QUICK_CHG_BASE_CLOSE_VTERM_OFFSET 0
#define mca_vote(voter,name,on,value) ((voter) ? votes++ : invalid++)
#define mca_rerun_election(voter) ((voter) ? reruns++ : invalid++)
#define mca_strategy_jeita_ready() jeita
#define mca_strategy_func_get_status(type,prop,out) (*(out)=fg,0)
enum { FG_IC_MASTER, FG_IC_SLAVE, FG_SITE_MAX };
struct platform_device { struct { bool of_node; } dev; };
struct mca_quick_charge_info {
    bool support_base_flip, master_batt_close;
    void *flip_charge_curr_voter, *input_suspend_voter, *buck_input_voter;
    void *buck_charge_curr_voter, *term_volt_voter;
    int batt_type, batt_para_cc_thr[FG_SITE_MAX];
    struct { int secure_info; } proc_data;
};
static int term_writes, votes, reruns, invalid, cycles, tables, jeita, fg, flip_lookups;
static const char *missing;
static void *mca_find_votable(const char *name)
{
    if (!strcmp(name, "flip_charge_curr")) flip_lookups++;
    return strcmp(name,missing) ? &votes : NULL;
}
static int platform_fg_ops_get_cyclecount(int role, int *out)
{
    cycles++;
    *out = 51 + role;
    return 0;
}
static int mca_quick_charge_parse_batt_info(struct mca_quick_charge_info *info, int mode)
{
    if (!info->support_base_flip || !mode) invalid++;
    tables++;
    return 0;
}
""" + sample + cycle + """
static int probe_voters(struct mca_quick_charge_info *info, struct platform_device *pdev)
{
    (void)pdev;
""" + voters + """
    return 0;
}
static void stop_part(struct mca_quick_charge_info *info)
{
""" + stop + """
}
""" + r"""
int main(void)
{
    const char *mandatory[] = {"input_suspend","buck_input","buck_charge_curr","term_volt"};
    struct platform_device dev = {0};
    struct mca_quick_charge_info info = {0};
    for (int i=0; i < ARRAY_SIZE(mandatory); i++) {
        missing = mandatory[i];
        CHECK(probe_voters(&info,&dev) == -EPROBE_DEFER);
    }
    missing = "flip_charge_curr";
    CHECK(probe_voters(&info,&dev) == 0);
    CHECK(!flip_lookups && !info.support_base_flip);
    info.master_batt_close = true;
    stop_part(&info);
    update_batt_para(&info);
    CHECK(!term_writes && !votes && !reruns && !cycles && !tables && !invalid);
    missing = "";
    CHECK(probe_voters(&info,&dev) == 0 && !flip_lookups);
    dev.dev.of_node = true;
    info = (struct mca_quick_charge_info){.batt_type=1};
    missing = "flip_charge_curr";
    CHECK(probe_voters(&info,&dev) == -EPROBE_DEFER);
    missing = "";
    CHECK(probe_voters(&info,&dev) == 0 && info.support_base_flip);
    info.master_batt_close = true;
    stop_part(&info);
    update_batt_para(&info);
    CHECK(term_writes == 1 && votes == 1 && reruns == 1);
    CHECK(cycles == 2 && tables == 1 && !invalid);
    for (jeita=0; jeita<=1; jeita++)
        for (fg=0; fg<=1; fg++)
            CHECK(mca_quick_charge_sample_ready() == (jeita && fg));
    puts("PASS mandatory voters, flat/foldable probe, stop, cycle tables, JEITA + FG");
    return 0;
}
"""
with TemporaryDirectory() as tmp:
    out = str(Path(tmp) / "test")
    run([os.getenv("HOSTCC","cc"),"-std=gnu11","-Wall","-Wextra","-Werror",
         "-fsanitize=undefined","-fno-sanitize-recover=all","-x","c","-","-o",out],
        input=code, text=True, check=True)
    sys.exit(run([out]).returncode)
