#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise every pump enable against a fresh Myron gauge sample."""
from pathlib import Path
import re
import sys
from run import check, definitions

root = Path(sys.argv[1])
folder = root / "drivers/power/supply/mca/mca_strategy/strategy_charger"
source = folder / "mca_strategy_quickchg.c"
header = (folder / "inc/mca_quick_charger.h").read_text()
types = "".join(re.search(r"struct mca_quick_charge_" + name + r" \{.*?\n\};\n", header, re.S)[0]
                for name in ("temp_para", "volt_para_info", "temp_para_info", "batt_para_info"))
text = source.read_text()
assert len(re.findall(r"platform_class_cp_set_charging_enable\(\s*[^,]+,\s*true\)", text)) == 1
assert text.count("mca_quick_charge_enable_cp(info,") == 5
monitor = definitions(source, ["mca_quick_charge_monitor_work"])
assert monitor.index("!mca_quick_charge_sample_ready()") < monitor.index("mca_quick_charge_select_volt_para(info)")
assert "mca_quick_charge_stop_charging(info)" in monitor
assert "mca_quick_charge_can_tbat_do_charge" in definitions(source, ["mca_quick_charge_select_volt_para"])
check("quick_cell", source, ["mca_quick_charge_sample_ready", "mca_quick_charge_cell_zone",
                            "mca_quick_charge_enable_cp", "mca_quick_charge_can_tbat_do_charge"], types=types)
