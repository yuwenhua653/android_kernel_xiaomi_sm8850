# SPDX-License-Identifier: GPL-2.0-only
"""Check cached CP identity and SC8585 protection ordering with a mock bus."""
from pathlib import Path
import re
import sys

from run import check


def test_driver(kernel):
    cp = kernel / "drivers/power/supply/mca/mca_hardware_ic/charge_pump_ic/sc8581"
    source = cp / "sc8581.c"
    text = source.read_text()
    inc = (cp / "inc/sc8581.h").read_text()
    types = "\n".join(((cp / "inc/sc8581_reg.h").read_text(),
                       re.search(r"#define ERROR_RECOVERY_COUNT .*?struct sc8581_cfg \{.*?\n\};",
                                 inc, re.S)[0],
                       re.search(r"^#define RANGE_MIN_MAX [^\n]+", text, re.M)[0]))
    probe = text.split("static int sc8581_probe(", 1)[1].split("\n}", 1)[0]
    steps = ["cp_charge_detect_device(bq)", "sc8581_cached_device_id(bq)",
             "sc8581_validate_limits(bq)", "sc8581_init_device(bq)",
             "bq->chip_ok = true", "platform_class_cp_register_ops_v2(",
             "devm_device_add_group(dev, &sc8581_identity_group)", "return 0;"]
    offsets = [probe.index(x) for x in steps]
    assert offsets == sorted(offsets)
    assert "return ret;" in probe[offsets[-3]:offsets[-2]]
    assert "return ret;" not in probe[offsets[-2]:]
    assert "static DEVICE_ATTR_RO(cp_device_id);" in text
    assert "&dev_attr_cp_device_id.attr," in text
    check("cp_identity", source, [
        "cp_charge_detect_device", "sc8581_cached_device_id", "cp_device_id_show",
        "sc8581_enable_batovp", "sc8581_enable_batocp", "sc8581_enable_busocp",
        "sc8581_enable_busucp", "sc8581_enable_pmid2outovp", "sc8581_enable_pmid2outuvp",
        "sc8581_enable_batovp_alarm", "sc8581_enable_busocp_alarm", "sc8581_set_batovp_th",
        "sc8581_set_batocp_th", "sc8581_set_batovp_alarm_th", "sc8581_set_busovp_th",
        "sc8581_set_usbovp_th", "sc8581_set_busocp_th", "sc8581_set_wpcovp_th",
        "sc8581_set_outovp_th", "sc8581_set_pmid2outuvp_th", "sc8581_set_pmid2outovp_th",
        "sc8581_init_protection", "sc8581_set_operation_mode",
    ], types=types)


if __name__ == "__main__":
    test_driver(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
