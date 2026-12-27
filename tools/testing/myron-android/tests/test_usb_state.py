#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run MCA native USB and battery callbacks through Linux add_prop_uevent()."""
from pathlib import Path
import sys

from run import check, definitions
from test_icon_refresh import extract


def check_usb(kernel):
    power = kernel / "drivers/power/supply"
    mca = power / "mca"
    battery = mca / "mca_business/business_battery/mca_battery_psy.c"
    usb = mca / "mca_business/business_charger/mca_charger_usb_psy.c"
    protocol = mca / "include/mca/protocol/protocol_class.h"
    header = kernel / "include/linux/power_supply.h"
    types = extract(header, r"^enum \{\s+POWER_SUPPLY_STATUS_UNKNOWN.*?^enum power_supply_usb_type \{.*?^\};")
    types += extract(protocol, r"^enum xm_charger_type \{.*?^\};")
    types += extract(battery.parent / "inc/mca_battery_psy.h", r"^struct batt_psy_info \{.*?^\};")
    types += extract(usb.parent / "inc/mca_charger_usb_psy.h", r"^struct usb_psy_info \{.*?^\};")
    types += extract(battery, r"^static enum power_supply_property batt_psy_props\[\].*?^\};")
    types += extract(battery, r"^#define BATT_SOC_DEFAULT.*?^#define BATT_TEMP_DEFAULT [^\n]+")
    types += definitions(usb, ["usb_psy_limit_ua", "usb_psy_get_prop", "usb_psy_classify",
                               "business_usb_psy_event_process", "business_charger_update_usb_psy"])
    types += definitions(power / "power_supply_sysfs.c", ["add_prop_uevent"])
    check("usb_state", battery, ["battery_psy_read_supply", "battery_psy_input_suspended",
                                 "get_prop_batt_health", "get_prop_batt_capacity_level",
                                 "fake_batt_psy_get_prop", "batt_psy_get_prop"], types=types)


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
    check_usb(root)
