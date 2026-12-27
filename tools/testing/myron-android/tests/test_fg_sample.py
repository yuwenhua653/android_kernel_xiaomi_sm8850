#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the native FG sample lifetime without a gauge or charger."""
from pathlib import Path
import re
import sys

from run import check


def test_sample(kernel):
    mca = kernel / "drivers/power/supply/mca"
    source = mca / "mca_strategy/strategy_fg/mca_strategy_fg.c"
    source_text = source.read_text()
    header = (mca / "include/mca/strategy/strategy_class.h").read_text()
    types = re.search(r"enum strategy_status_type \{.*?\n\};", header, re.S)[0]
    types += "\n" + re.search(r"struct strategy_fg_device \{.*?"
                             r"enum strategy_fg_sample_event \{.*?\n\};",
                             source_text, re.S)[0]
    types += "\n" + "\n".join(re.findall(
        r"^#define (?:STRATEGY_FG_(?:WORK_INTERVAL_\w+|RESUME_UPDATE_TIME_MS|"
        r"ERROR_FAKE_\w+)|EU_MODEL_RECHARGE_SOC) .+$", source_text, re.M))
    check("fg_sample", source, [
        "strategy_fg_sample_reset", "strategy_fg_sample_begin",
        "strategy_fg_sample_commit", "strategy_fg_poll_delay",
        "strategy_fg_sample_ready", "strategy_fg_get_error_state",
        "strategy_fg_get_batt_info", "mca_strategy_update_fg_info",
        "strategy_fg_ops_is_chip_ok", "strategy_fg_get_status",
        "strategy_fg_process_event", "strategy_fg_suspend", "strategy_fg_resume",
    ], types=types)


if __name__ == "__main__":
    test_sample(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
