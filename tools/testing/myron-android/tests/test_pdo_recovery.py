#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the buck monitor's PDO recovery and input-limit callbacks with fake I/O."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from run import definitions


def test_pdo_recovery(kernel):
    mca = Path(kernel) / "drivers/power/supply/mca"
    strategy = mca / "mca_strategy/strategy_charger"
    buck = strategy / "mca_strategy_buckchg.c"
    header = strategy / "inc/mca_strategy_buckchg.h"
    proto = mca / "include/mca/protocol/protocol_class.h"
    events = mca / "include/mca/common/mca_event.h"
    sub = mca / "mca_qcom_subpmic_proxy/mca_qcom_subpmic_proxy.c"

    def decl(path, pattern):
        return re.search("^" + pattern, path.read_text(), re.M | re.S)[0] + "\n"

    types = "".join(decl(proto, name + r" \{.*?^\};") for name in (
        "enum xm_charger_type", "enum typec_port_index", "enum adapter_protocol_type",
        "struct adapter_power_cap"))
    types += decl(proto, r"#define ADAPTER_CAP_MAX_NR[^\n]+")
    types += decl(proto, r"struct adapter_power_cap_info \{.*?^\};")
    types += decl(events, r"enum mca_event_type \{.*?^\};")
    types += decl(events, r"enum mca_event_code \{.*?^\};")
    types += decl(header, r"struct strategy_buckchg_proc_data \{.*?^\};")
    types += decl(header, r"enum mca_buck_usbpd_dpm_port_pps_ptf_type \{.*?^\};")
    types += decl(header, r"struct mca_smartchg_data \{.*?^\};")
    for name in ("CHARGE_MONITOR_WORK_NORMAL_INTERVAL", "CHARGE_MONITOR_WORK_FAST_INTERVAL",
                 "STATEGY_INPUT_DEFAULT_VALUE", "STATEGY_CHARGE_VBUS_5V",
                 "STATEGY_CHARGE_VBUS_9V", "CHARGE_SDP_INPUT_DEFAULT", "CHARGE_SDP_CHARGE_DEFAULT",
                 "CHARGE_DCP_INPUT_BOOST", "CHARGE_DCP_CHARGE_BOOST",
                 "CHARGE_PPS_PTF_INPUT_DEFAULT", "CHARGE_PPS_PTF_CHARGE_DEFAULT"):
        types += decl(header, "#define " + name + r"[^\n]+")
    for name in ("BUCK_PDO_RETRIES", "PDO_9V_VOLATGE", "CHECK_VBUS_9V_HIGH_TH",
                 "VBUS_9V_OVP_VOLTAGE", "PPS_FFC_BOOST_TEMP_THR", "PPS_FFC_BOOST_TEMP_OFFSET_THR",
                 "PPS_FFC_BOOST_VBAT_THR", "PPS_FFC_IBUS_BOOST", "SOC_LIMIT_ICL_BATT_TYPE",
                 "SOC_LIMIT_ICL_DEFAULT", "CP_BUSOVP_FLOAT_MV"):
        types += decl(buck, "#define " + name + r"[^\n]+")
    types += "enum { " + decl(sub, r"\s*SUBPMIC_PROP_INPUT_CURR_LIMIT = [^\n]+") + "};\n"
    code = definitions(sub, ["qcom_subpmic_set_input_current_limit"])
    code += definitions(buck, [
        "buck_pd_type", "buck_valid_pdos", "buck_refresh_pdos", "buck_needs_pdos",
        "buck_retry_missing_pdos", "stategy_buckchg_is_pdo_9v",
        "strategy_buck_update_req_volt", "strategy_buckchg_start_charging",
        "strategy_buckchg_input_limit", "buck_fixed_pd_ceiling"])
    code += decl(buck, r"static void\s+strategy_buckchg_process_type_change\(.*?^\}")
    code += decl(buck, r"static void\s+strategy_buckchg_select_charg_para\(.*?^\}")
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "pdo.c", Path(tmp) / "pdo"
        src.write_text(HARNESS.replace("/* TYPES */", types).replace("/* CODE */", code))
        subprocess.run([os.getenv("TEST_CC", "cc"), "-std=gnu11", "-Wall", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", src, "-o", exe],
                       check=True)
        subprocess.run([exe], check=True)


HARNESS = r"""
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
typedef long ktime_t;
typedef unsigned long long u64;
struct timespec64 { long tv_sec; };
struct mca_votable;
/* TYPES */
struct strategy_buckchg_dev {
    struct strategy_buckchg_proc_data proc_data;
    struct adapter_power_cap_info pwr_cap;
    int pdo_nums, wls_revchg_en, verify_process_end;
    bool stopping, is_eu_model, support_multi_buck;
    struct mca_smartchg_data smartchg_data;
    unsigned int in_pd, in_pps, in_sdp, in_cdp, in_float, in_dcp, in_hvdcp, in_hvdcp3, in_hvdcp3p5;
    int chg_pd, chg_pps, chg_sdp, chg_cdp, chg_float, chg_dcp, chg_hvdcp, chg_hvdcp3, chg_hvdcp3p5;
    int base_flip_same, pps_ptf, soc_limit_more_enable, batt_type;
    int input_voltage_voter, input_limit_voter, charge_limit_voter;
    int buck_5v_in_voter, buck_9v_in_voter, buck_5v_ich_voter, buck_9v_ich_voter;
};
static struct strategy_buckchg_dev b;
static struct adapter_power_cap_info offer;
static unsigned long jiffies;
static int reads, event, programmed, want9, fault, verifying, ready, actual, online, race;
static int vbus_uv, voltage_reads, voltage_rc, detach;
#define READ_ONCE(x) (x)
#define time_before(a,b) ((long)((a)-(b)) < 0)
#define msecs_to_jiffies(x) ((unsigned long)(x))
#define MAIN_BUCK_CHARGER 0
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define strategy_buckchg_queue(...) ((void)0)
#define strategy_buckchg_check_charger_change(...) ((void)0)
#define strategy_class_buckchg_ops_adc_enable(...) ((void)0)
#define cancel_delayed_work_sync(...) ((void)0)
#define ktime_get_boottime() 29
#define ktime_get_boottime_ts64(p) ((p)->tv_sec = 29)
#define mca_qcom_smem_is_zero_speed() 1
#define mca_vote(voter, name, val, result) do { \
    if (!strcmp(name,"real_type")) want9 = result; \
    else if (!strcmp(name, "wire_chg_type")) (voter) = (result); \
} while (0)
#define mca_get_client_vote(voter, name) (voter)
#define min(a,b) ((a) < (b) ? (a) : (b))
#define min_t(t,a,b) min((t)(a),(t)(b))
#define CP_ROLE_MASTER 0
#define platform_class_cp_set_busovp(role, mv) (0)
#define platform_class_cp_get_charging_enabled(role, p) ((void)(p))
#define strategy_class_fg_get_fastcharge() 0
#define strategy_class_fg_ops_get_temperature(p) ((void)(p))
#define strategy_class_fg_get_temp_offset_flag(p) ((void)(p))
#define strategy_class_fg_ops_get_voltage(p) ((void)(p))
#define strategy_buckchg_process_multi_input_limit(...) (-ENODEV)
#define platform_class_buckchg_ops_set_input_curr_lmt(role,n) qcom_subpmic_set_input_current_limit(NULL,n)
static int mca_adsp_glink_write_prop(int prop, int *v, size_t size)
{
    assert(prop == 0x2008 && size == sizeof(*v));
    programmed = *v;
    return 0;
}
static int platform_class_buckchg_ops_is_init_ok(int role) { return ready; }
static int platform_class_buckchg_ops_get_online(int role, int *p) { *p = online; return 0; }
static int platform_class_buckchg_ops_get_bus_volt(int role, int *p)
{
    voltage_reads++;
    *p = vbus_uv;
    if (detach) b.pwr_cap.nums = 0;
    return voltage_rc;
}
static int protocol_class_pd_get_verify_process(int port, int *p) { *p = verifying; return 0; }
static int protocol_class_pd_get_suspend_support_status(int port, bool *p) { *p = true; return 0; }
static int protocol_class_get_adapter_type(int protocol, unsigned int *p)
{
    assert(protocol == ADAPTER_PROTOCOL_PD);
    *p = actual;
    return 0;
}
static int protocol_class_get_adapter_power_cap(int protocol, struct adapter_power_cap_info *p)
{
    assert(protocol == ADAPTER_PROTOCOL_PD);
    reads++;
    *p = offer;
    switch (race) {
    case 1: ready = -ENOTCONN; break;
    case 2: b.proc_data.online = 0; break;
    case 3: b.proc_data.real_type = XM_CHARGER_TYPE_PPS; break;
    case 4: b.stopping = true; break;
    case 5: b.pwr_cap.nums = 1; break;
    }
    return fault;
}
static void mca_event_block_notify(int domain, int code, int *payload)
{
    assert(domain == MCA_EVENT_TYPE_CHARGE_TYPE && code == MCA_EVENT_CHARGE_TYPE_CHANGE);
    assert(payload && !event);
    event = *payload;
}
/* CODE */

static void attach(int type)
{
    b = (struct strategy_buckchg_dev){ .proc_data.online = 1 };
    ready = online = 1;
    event = race = reads = verifying = 0;
    actual = type;
    offer = (struct adapter_power_cap_info){ .nums = 2,
        .cap = { {0, 500, 5000, 5000, 2500}, {0, 900, 9000, 9000, 8100} } };
    fault = -EAGAIN;
    strategy_buckchg_start_charging(&b);
    strategy_buckchg_process_type_change(type, &b);
    assert(!b.pwr_cap.nums && !want9 && !event);
    fault = reads = 0;
}
static void tick(void)
{
    jiffies = b.proc_data.pdo_retry_after;
    buck_retry_missing_pdos(&b);
}
static void expect_limits(int five, int nine)
{
    strategy_buckchg_select_charg_para(&b);
    assert(b.buck_5v_in_voter == five && b.buck_9v_in_voter == nine);
}
static void voltage_limits(void)
{
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    strategy_buckchg_process_type_change(actual, &b);
    b.in_pd = 3000;
    b.chg_pd = 2200;
    b.proc_data.voltage = 5000;
    b.proc_data.vbus = 9000000;  /* Stale cached sample. */
    vbus_uv = 5000000;
    expect_limits(500, 500);
    assert(!voltage_reads);
    b.proc_data.voltage = 9000;
    expect_limits(500, 500);
    vbus_uv = 9000000;
    expect_limits(500, 900);
    b.pwr_cap.cap[0].max_current = 400;
    expect_limits(400, 900);
    b.pps_ptf = USBPD_BUCK_DPM_PORT_PPS_PTF_NOT_OVERTEMP;
    expect_limits(400, 900);
    b.pwr_cap.cap[1].max_current = 2000;
    expect_limits(400, 1000);
    b.soc_limit_more_enable = 1;
    expect_limits(400, 500);
    b.soc_limit_more_enable = b.pps_ptf = 0;
    voltage_rc = -EIO;
    expect_limits(400, 400);
    voltage_rc = 0;
    vbus_uv = 10000000;
    expect_limits(400, 400);
    vbus_uv = 9000000;
    b.pwr_cap.cap[0].max_current = 3000;
    voltage_reads = 0;
    expect_limits(2000, 2000);
    b.pwr_cap.nums = 1;
    b.proc_data.curr_pd_pos = 0;
    b.proc_data.voltage = 5000;
    expect_limits(3000, 3000);
    b.in_pd = 350;
    expect_limits(350, 350);
    b.pwr_cap.cap[0].max_current = 0;
    expect_limits(100, 100);
    assert(!voltage_reads);
    b.pwr_cap = offer;
    b.proc_data.curr_pd_pos = 1;
    b.proc_data.voltage = 9000;
    b.in_pd = 2000;
    detach = 1;
    expect_limits(100, 100);
    detach = 0;
    b.proc_data.real_type = XM_CHARGER_TYPE_DCP;
    b.in_dcp = 1500;
    expect_limits(1500, 1500);
}
int main(void)
{
    jiffies = ULONG_MAX - 100;
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    buck_retry_missing_pdos(&b);
    assert(!reads);
    fault = -ETIMEDOUT;
    tick();
    buck_retry_missing_pdos(&b);
    assert(reads == 1 && !event);
    fault = 0;
    offer.cap[1].min_voltage = 3300;
    tick();
    assert(!event);
    offer.cap[1].min_voltage = 9000;
    tick();
    assert(reads == 3 && event == actual && !b.pwr_cap.nums && !want9);
    /* The callback must consume a fresh offer, never the probe's 9 V entry. */
    offer.nums = 1;
    strategy_buckchg_process_type_change(event, &b);
    assert(reads == 4 && b.pwr_cap.nums == 1 && !want9);
    attach(XM_CHARGER_TYPE_PD);
    tick();
    assert(event == actual && !b.pwr_cap.nums);
    strategy_buckchg_process_type_change(event, &b);
    assert(reads == 2 && b.pwr_cap.nums == 2 && b.proc_data.curr_pd_pos == 1 && want9);
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    offer.nums = 1;
    strategy_buckchg_process_type_change(actual, &b);
    for (int i = 0; i < 8; i++) tick();
    assert(reads == 1 && !event);
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    online = 0;
    for (int i = 0; i < 8; i++) tick();
    assert(reads == 3 && !event);
    for (int i = 1; i <= 5; i++) {
        attach(XM_CHARGER_TYPE_PD_VERIFY);
        race = i;
        tick();
        assert(!event && !want9 && !b.proc_data.is_pd_9v);
    }
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    actual = XM_CHARGER_TYPE_PPS;
    tick();
    assert(!event);
    attach(XM_CHARGER_TYPE_PD_VERIFY);
    verifying = 1;
    tick();
    verifying = 0;
    b.wls_revchg_en = 1;
    tick();
    assert(!reads && !event);
    attach(XM_CHARGER_TYPE_PPS);
    tick();
    assert(!reads && !event);
    attach(XM_CHARGER_TYPE_SDP);
    tick();
    assert(!reads && !event);
    int limits[] = {0, 100, 500, 600, 900, 1500, 2000};
    for (int type = XM_CHARGER_TYPE_SDP; type <= XM_CHARGER_TYPE_PPS; type++) {
        b.proc_data.real_type = type;
        b.pwr_cap.nums = buck_pd_type(type);
        for (size_t i = 0; i < sizeof(limits) / sizeof(int); i++) {
            programmed = -1;
            assert(!strategy_buckchg_input_limit(NULL, &b, limits[i], "batt_miss"));
            assert(programmed == limits[i]);
        }
    }
    voltage_limits();
    puts("PASS delayed fixed-PD discovery, stale probes, retry budget, 5/9 V ceilings and input votes");
}
"""

if __name__ == "__main__":
    test_pdo_recovery(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
