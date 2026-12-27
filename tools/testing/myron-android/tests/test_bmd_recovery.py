#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile Myron's BMD probe, sampling, replay and teardown with UBSan."""
from pathlib import Path
import re
import sys

from run import check


def main(kernel):
    mca = kernel / "drivers/power/supply/mca"
    source = mca / "mca_hardware_monitor/mca_bmd.c"
    text = source.read_text()
    events = (mca / "include/mca/common/mca_event.h").read_text()
    strategy = (mca / "include/mca/strategy/strategy_class.h").read_text()
    types = (source.parent / "inc/mca_bmd.h").read_text() + "\n"
    types += "\n".join(re.findall(r"^enum \w+ \{.*?^\};", events + "\n" + strategy, re.M | re.S))
    types += "\n" + text[text.index("#define BTB_OPEN_MAX_VOL"):text.index("static void mca_bmd_request_gpio")]
    for hook in ("remove", "shutdown"):
        assert re.search(rf"\.{hook}\s*=\s*mca_bmd_stop,", text)
    check("bmd_recovery", source, [
        "mca_bmd_request_gpio", "mca_bmd_get_btb_status", "mca_bmd_get_status",
        "mca_bmd_monitor_workfunc", "mca_bmd_process_event", "mca_bmd_parse_dt",
        "mca_bmd_probe", "mca_bmd_stop",
    ], types=types)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
