#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the JEITA worker against fake sensors, votes and a latched pump."""
from pathlib import Path
import re
import sys

from run import check, definitions


def test_jeita_stop(kernel):
    native = kernel / "drivers/power/supply/mca"
    driver = native / "mca_strategy/strategy_charger/mca_buckchg_jeita.c"
    defines = ("MCA_DTPT_MOLECULE_SCALE", "MCA_DTPT_DENOM_SCALE",
               "JEITA_COLD_ZONE_INDEX", "ABNORMAL_BATT_FV_MAX",
               "JEITA_HOT_RECHARGE_VBAT_HYS")
    constants = "\n".join(re.search(r"^#define " + name + r" .*", driver.read_text(),
                                    re.M)[0] for name in defines)
    probe = definitions(driver, ["mca_buckchg_jeita_probe"])
    assert "schedule_delayed_work(&info->monitor_work, 0)" in probe
    check("jeita_stop", driver, [
        "mca_buckchg_jeita_get_curr", "mca_buckchg_jeita_inhibit",
        "mca_buckchg_jeita_update", "mca_buckchg_jeita_monitor_work",
        "mca_buckchg_jeita_process_event", "mca_buckchg_jeita_stop",
    ], types=constants)


if __name__ == "__main__":
    test_jeita_stop(Path(sys.argv[1]))
