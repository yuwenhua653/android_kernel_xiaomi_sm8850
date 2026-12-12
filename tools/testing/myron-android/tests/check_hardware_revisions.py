#!/usr/bin/env python3
"""Reject a hardware candidate that accidentally reuses pre-v44 providers."""
import argparse
from pathlib import Path
import subprocess

REVISIONS = {
    "gpi": "myron-v45-touch",
    "spi_geni_qcom": "myron-v45-touch",
    "msm_gpi": "myron-v44-qup2",
    "i2c_msm_geni": "myron-v44-qup2",
    "mhi": "myron-v44-mhi",
    "cnss2": "myron-v44-mhi",
    "pinctrl_lpi_dlkm": "myron-v44-lpass",
    "wcd_core_dlkm": "myron-v44-lpass",
    "wcd9xxx_dlkm": "myron-v44-lpass",
    "machine_dlkm": "myron-v45-asoc",
    "snd_event_dlkm": "myron-v45-asoc",
    "lpass_bt_swr_dlkm": "myron-v45-asoc",
    "swr_haptics_dlkm": "myron-v45-asoc",
    "spf_core_dlkm": "myron-v45-asoc",
    "gpr_dlkm": "myron-v45-asoc",
    "camera": "myron-v45-camera",
}
REQUIRED = {"qrtr_mhi", "qca_cld3_peach_v2", "btpower", "btfmcodec",
            "bt_fm_swr", "camera", "leds_qcom_flash"}


def check(module_dir, config=()):
    revisions = REVISIONS.copy()
    if "CONFIG_I2C_MYRON_QUP4_NFC=y" in config:
        revisions["gpi"] = "myron-v62-qup4-nfc"
    loaded = {Path(x).stem.replace("-", "_") for x in
              (module_dir / "modules.load").read_text().split()}
    errors = []
    for name in sorted(REQUIRED | revisions.keys()):
        file = module_dir / (name + ".ko")
        if name not in loaded or not file.is_file():
            errors.append(f"missing required load-list provider {name}")
            continue
        if name in revisions:
            revision = subprocess.check_output(["modinfo", "-F", "version", file],
                                               text=True).strip()
            if revision != revisions[name]:
                errors.append(f"{name}: {revision or '(no version)'} != {revisions[name]}")
    return errors


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("module_dir", type=Path)
    p.add_argument("--config", type=Path)
    a = p.parse_args()
    errors = check(a.module_dir, a.config.read_text().splitlines() if a.config else ())
    if errors:
        for e in errors:
            print("FAIL", e)
        raise SystemExit(1)
    print("PASS matched hardware providers and Bluetooth/flash load-list prerequisites")
