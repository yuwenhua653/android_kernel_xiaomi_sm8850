#!/usr/bin/env python3
"""Verify the Android ADSP sensor path using files from the accompanying vendor and modem images."""
import argparse
import json
import struct
from pathlib import Path


def elf(path, required=()):
    data = path.read_bytes()
    assert data[:6] == b"\x7fELF\x02\x01" and struct.unpack_from("<H", data, 18)[0] == 183, path
    for symbol in required:
        assert symbol.encode() in data, (path, symbol)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="Extracted Android root with vendor, odm and vendor/firmware_mnt")
    root = parser.parse_args().root
    vendor = root / "vendor"
    init = vendor / "etc/init"
    hal = (vendor / "etc/sensors/hals.conf").read_text().splitlines()
    assert {"sensors.qsh.so", "sensors.touch.detect.so", "sensors.dynamic_sensor_hal.so"} <= set(hal)
    assert "start vendor.sensors" in (init / "init.vendor.sensors.rc").read_text()
    assert "service vendor.sensors /vendor/bin/sscrpcd sensorspd adsp" in (init / "vendor.sensors.sscrpcd.rc").read_text()
    elf(vendor / "bin/sscrpcd", ["libadsp_default_listener.so", "adsp_default_listener_start"])
    elf(vendor / "lib64/libadsp_default_listener.so", ["libadsprpc.so", "adsp_default_listener_start"])
    elf(vendor / "lib64/libadsprpc.so")
    elf(vendor / "lib64/sensors.qsh.so")
    elf(vendor / "lib64/hw/sensors.dynamic_sensor_hal.so")
    elf(root / "odm/lib64/sensors.touch.detect.so")
    print("PASS vendor early service, sscrpcd sensorspd adsp, listener, FastRPC and three ARM64 sub-HALs")
    assert "service vendor.pd_mapper /vendor/bin/pd-mapper" in (init / "hw/init.target.rc").read_text()
    elf(vendor / "bin/pd-mapper", ["/vendor/firmware_mnt/image", ".jsn"])
    assert any(row.split()[:2] == ["/dev/block/bootdevice/by-name/modem", "/vendor/firmware_mnt"]
               for row in (vendor / "etc/fstab.qcom").read_text().splitlines())
    for filename, pd in [("adspr.jsn", "root_pd"), ("adsps.jsn", "sensor_pd")]:
        data = json.loads((vendor / "firmware_mnt/image" / filename).read_bytes())
        domain = data["sr_domain"]
        assert (domain["soc"], domain["domain"], domain["subdomain"], domain["qmi_instance_id"]) == (
            "msm", "adsp", pd, 74)
        assert any((entry["provider"], entry["service"]) == ("tms", "servreg") for entry in data["sr_service"])
    print("PASS modem partition mount, PD mapper paths, ADSP root and sensor PD at QMI instance 74")
    configs = root / "odm/etc/sensors/config"
    for name in ("lsm6dsv_0", "qmc6309_0", "stk6b9x", "gls6151"):
        record = json.loads((configs / ("sm8850_" + name + ".json")).read_bytes())
        assert "660" in record["config"]["soc_id"] and len(record) > 1
    print("PASS original SoC 660 LSM6DSV, QMC6309, STK6B9X and GLS6151 registry files")


if __name__ == "__main__":
    main()
