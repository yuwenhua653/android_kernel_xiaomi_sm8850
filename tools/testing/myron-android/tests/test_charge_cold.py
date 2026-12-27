#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise Myron's buck probe gates and the PPS selector after a capability change."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from run import definitions


def extract(path, pattern):
    text = path.read_text()
    m = re.search("^" + pattern, text, re.M | re.S)
    if not m:
        raise RuntimeError(f"Missing {pattern} in {path}")
    line = text.count("\n", 0, m.start()) + 1
    return f'#line {line} "{path}"\n{m[0]}\n'


def driver_code(root):
    mca = root / "drivers/power/supply/mca"
    strategy = mca / "mca_strategy/strategy_charger"
    buck = strategy / "mca_strategy_buckchg.c"
    quick = strategy / "mca_strategy_quickchg.c"
    qh = strategy / "inc/mca_quick_charger.h"
    bh = strategy / "inc/mca_strategy_buckchg.h"
    proto = mca / "include/mca/protocol/protocol_class.h"
    sch = mca / "include/mca/strategy/strategy_class.h"
    probe = definitions(buck, ["strategy_buckchg_class_probe"])
    assert probe.index("strategy_buckchg_wait_for_pmic()") < probe.index("devm_kzalloc")
    assert probe.index("strategy_buckchg_init_auth_limits(info)") < probe.index("mca_strategy_ops_register")
    assert probe.index("WRITE_ONCE(info->strategy_init_done, 1)") < probe.index("MCA_EVENT_USB_CONNECT")
    assert 'MODULE_SOFTDEP("pre: mca_qcom_subpmic_proxy")' in buck.read_text()
    qc = definitions(quick, ["mca_quick_charge_probe"])
    assert qc.index("mca_quick_charge_wait_for_buck()") < qc.index("devm_kzalloc")
    types = extract(proto, r"#define ADAPTER_CAP_MAX_NR[^\n]*")
    for header, items in (
        (proto, ["enum xm_charger_type", "enum adapter_protocol_type", "enum typec_port_index",
                 "struct adapter_power_cap", "struct adapter_power_cap_info"]),
        (sch, ["enum mca_strategy_func_type", "enum strategy_status_type"]),
        (qh, ["enum mca_quick_charge_battery_type", "enum mca_quick_charge_chg_mode",
              "enum mca_quick_charge_support_mode", "struct mca_quick_charge_adp_info"]),
    ):
        for item in items:
            types += extract(header, item + r" \{.*?^\};")
    for name in ("STATEGY_CHARGE_VBUS_5V", "STATEGY_CHARGE_VBUS_9V"):
        types += extract(bh, "#define " + name + r"[^\n]+")
    for name in ("ALLOW_ENABLE_CP_BATT_SOC_THR", "MCA_ZIMI_CYPRESS_HYS_MV", "MCA_PPS_MAX_VOLT", "MCA_THIRD_PARTY_PPS_HYS_MV"):
        types += extract(qh, "#define " + name + r"[^\n]+")
    types += extract(qh, r"#define MCA_QUICK_CHG_DIV4_VOLT_TH_HIGH.*?^#define MCA_QUICK_CHG_DIV1_MAX_VOLT[^\n]+")
    types += extract(quick, r"#define PDO_9V_VOLATGE[^\n]+")
    funcs = definitions(buck, ["strategy_buckchg_input_voltage", "strategy_buckchg_wait_for_pmic",
                               "strategy_buckchg_init_auth_limits", "strategy_buckchg_quick_allowed"])
    funcs += extract(quick, r"static void\s+mca_quick_charge_update_system_soc\([^;]+?\)\s*\{.*?^\}")
    funcs += definitions(quick, ["mca_quick_charge_wait_for_buck", "mca_quick_charge_valid_caps",
                                 "stategy_quickchg_is_pdo_9v", "mca_quick_charge_source_ready",
                                 "mca_quick_charge_judge_soc"])
    for fn in ("mca_quick_charge_adjust_adapter_mode", "mca_quick_charge_select_cur_work_mode"):
        funcs += extract(quick, r"static int\s+" + fn + r"\([^;]+?\)\s*\{.*?^\}")
    source = Path(__file__).with_name("charge_cold.c").read_text()
    return source.replace("/* DRIVER TYPES */", types).replace("/* DRIVER FUNCTIONS */", funcs)


if __name__ == "__main__":
    kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp, "cold")
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11", "-Wall", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", "-x", "c", "-", "-o", exe],
                       input=driver_code(kernel), text=True, check=True)
        subprocess.run([exe, "timeout"], check=True)
        subprocess.run([exe], check=True)
