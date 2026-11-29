#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify the daily wireless report against complete and interrupted pad sessions."""
import runpy
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

module = runpy.run_path(str(Path(__file__).with_name("check-nezha-wireless-session.py")))
sample, net_charge = module["sample"], module["net_charge"]
reply = SimpleNamespace(stdout="0\n1\n1\n3500000\n85000\n4000000\n55\n304\n260000\n5000000\nNA\n")
with patch("subprocess.run", return_value=reply):
    first = sample(["adb"])
assert first["input_limit_uA"] is None and first["battery_uA"] == 85000
for delta in (12000, 0, -3000):
    last = dict(first, remaining_uAh=first["remaining_uAh"] + delta)
    assert net_charge([first, first, last]) == delta
for field, value in (("usb_online", 1), ("usb_online", None), ("pad_present", 0),
                     ("rx_online", 0), ("rx_online", None), ("remaining_uAh", None),
                     ("remaining_uAh", -1)):
    assert net_charge([first, dict(first, **{field: value}), first]) is None
assert net_charge([]) is None and net_charge([first]) is None
reply.stdout = "1\n"
with patch("subprocess.run", return_value=reply):
    try:
        sample(["adb"])
    except ValueError:
        pass
    else:
        raise AssertionError("incomplete snapshot accepted")
print("PASS signed battery delta, USB isolation, pad dropout and unavailable telemetry")
