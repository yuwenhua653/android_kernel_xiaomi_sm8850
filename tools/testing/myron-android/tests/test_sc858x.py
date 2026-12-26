#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the CP probe and protection checks with no access to real hardware."""
from pathlib import Path
import re
import sys

from run import check


def test_driver(kernel):
    native = kernel / "drivers/power/supply/mca"
    cp = native / "mca_hardware_ic/charge_pump_ic/sc8581"
    inc = (cp / "inc/sc8581.h").read_text()
    platform = (native / "include/mca/platform/platform_cp_class.h").read_text()
    types = "\n".join((
        (cp / "inc/sc8581_reg.h").read_text(),
        re.search(r"enum mca_cp_status_type \{.*?\n\};", platform, re.S)[0],
        re.search(r"#define ERROR_RECOVERY_COUNT .*?struct sc8581_cfg \{.*?\n\};", inc, re.S)[0]))
    source = cp / "sc8581.c"
    probe = source.read_text().split("static int sc8581_probe(", 1)[1].split("\n}", 1)[0]
    steps = [
        "mca_charge_require_thermal()", "sc8581_parse_dt(bq)", "sc8581_init_gpio(bq)",
        "cp_charge_detect_device(bq)", "sc8581_validate_limits(bq)",
        "devm_add_action_or_reset(dev, sc8581_quiesce_device, bq)",
        "sc8581_init_device(bq)", "sc8581_register_irq(bq)",
        "platform_class_cp_register_ops_v2("]
    order = [probe.index(step) for step in steps]
    assert order == sorted(order), "unsafe CP probe order"
    check("sc858x", source, [
        "sc8581_parse_pmid2out_uvp", "sc8581_read_limits", "sc8581_parse_dt",
        "sc8581_input_ovp_valid", "sc8581_validate_limits", "cp_charge_detect_device",
        "sc8581_get_int_stat", "sc8581_check_enable", "sc8581_quiesce_device"],
        types=types)


if __name__ == "__main__":
    test_driver(Path(sys.argv[1]))
