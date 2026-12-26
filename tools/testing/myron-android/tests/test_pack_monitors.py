#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the Myron VBAT monitor and inactive parallel-pack IBAT monitor."""
from pathlib import Path
import re
import sys

from run import check


def test_monitors(kernel):
    mon = kernel / "drivers/power/supply/mca/mca_hardware_monitor"
    for name, kind, flag in (("vbat_ovp", "vbat", "-DVBAT"), ("ibat_ocp", "ibat", "-DIBAT")):
        source = mon / f"mca_{name}_monitor.c"
        header = mon / "inc" / f"mca_{name}_monitor.h"
        text = source.read_text()
        assert "fake_" not in text and "_sysfs_" not in text
        assert f".remove = mca_{name}_mon_stop," in text
        assert f".shutdown = mca_{name}_mon_stop," in text
        macros = "\n".join(re.findall(r"^#define (?:FAST|NORMAL)_HEARTBEAT_TIMER_MS\s+\d+", text, re.M))
        names = ["mca_ibat_mon_get_ibat_ocp_flag"] if kind == "ibat" else []
        names.extend([f"mca_{kind}_mon_get_{name}_status",
                      f"mca_{name}_monitor_workfunc", f"mca_{name}_mon_stop"])
        check("pack_monitors", source, names, [flag], header.read_text() + "\n" + macros)


if __name__ == "__main__":
    test_monitors(Path(sys.argv[1]))
