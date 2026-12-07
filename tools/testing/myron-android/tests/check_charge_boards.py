#!/usr/bin/env python3
"""Check the charging topology in the actual v40/v41 shipped support images.

This is deliberately separate from known-boards.json (an earlier merge).
No source DTB or substitute overlay is accepted as proof of this package.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from check_boards import nodes, strings, u32

SUPPORT_HASHES = (
    "9b98a31c4165f52037f278afe92cc87acbb61d9585ff2d407048d5888fdd1512",
    "345e8bd1a8ff8ead3345126ada8a0e63a5cd095c61acf9c6dc18771bf1126876",
)
ADC = "/soc/arbiter@c400000/spmi@c426000/pmk8850@0/vadc@9000"
BUS = "/soc/qcom,qupv3_1_geni_se@ac0000/i2c@a94000"
PROTECTION = {"batt_therm": 0x2744, "conn_therm": 0x2747,
              "conn_therm2": 0x014b, "charger_therm": 0x274d}
CHARGERS = {0x55: ["ti,bq27z561_master"],
            0x6e: ["sc8585_master"], 0x77: ["hl7603"]}


def available(props):
    return strings(props.get("status", b"okay"))[0] in ("okay", "ok")


def children(tree, path):
    return {name: props for name, props in tree.items()
            if name.startswith(path + "/") and name.count("/") == path.count("/") + 1
            and available(props)}


def words(data):
    return list(struct.unpack(">" + "I" * (len(data) // 4), data))


def channel_table(kernel):
    source = kernel / "drivers/iio/adc/myron-adc5"
    header = (source / "qcom-spmi-vadc.h").read_text()
    driver = (source / "adc5.c").read_text()
    constants = {name: int(value, 16) for name, value in
                 re.findall(r"^#define\s+(ADC5_GEN4_\w+)\s+(0x[0-9a-fA-F]+)\b", header, re.M)}
    entries = driver.split("adc5_gen4_chans_pmic[ADC5_MAX_CHANNEL] = {", 1)[1].split("};", 1)[0]
    return {constants[name]: kind for name, kind in
            re.findall(r"\[(ADC5_GEN4_\w+)\]\s*=\s*ADC5_CHAN_(\w+)\(", entries)}


def check(blob, table):
    tree = nodes(blob)
    assert set(strings(tree["/"]["compatible"])) & {"qcom,canoe", "qcom,canoep"}
    assert [p for p, v in tree.items() if available(v) and "qcom,spmi-adc5-gen4"
            in strings(v.get("compatible", b""))] == [ADC]
    adc = tree[ADC]
    assert words(adc["reg"]) == [0x9000, 0x9100]
    assert strings(adc["interrupt-names"]) == ["adc-sdam0", "adc-sdam1"]
    assert len(words(adc["interrupts"])) == 8
    assert words(adc["#thermal-sensor-cells"]) == [1]
    chans = {}
    tm = []
    for p, v in children(tree, ADC).items():
        code, = words(v["reg"])
        assert code <= 0x7fff and (code & 0xff) in table, p
        assert code not in chans and "qcom,adc5-gen3" not in v
        chans[code] = p
        if words(v.get("qcom,adc-tm-type", b"")) == [1]:
            assert "qcom,ratiometric" in v and table[code & 0xff] == "TEMP", p
            tm.append(code)
    assert len(tm) == 15 == 8 * len(words(adc["reg"])) - 1
    handle, = words(adc["phandle"])
    zones = {}
    for p, v in children(tree, "/soc/thermal-zones").items():
        spec = words(v.get("thermal-sensors", b""))
        if len(spec) == 2 and spec[0] == handle:
            assert spec[1] in tm
            zones[p.rsplit("/", 1)[1]] = spec[1]
    assert set(zones.values()) == set(tm) and len(zones) == len(tm)
    assert all(zones.get(name) == code for name, code in PROTECTION.items())
    bus = tree[BUS]
    assert available(bus) and "qcom,shared" in bus
    assert strings(bus["compatible"]) == ["qcom,i2c-geni"]
    attached = {words(v["reg"])[0]: strings(v["compatible"])
                for v in children(tree, BUS).values()}
    assert attached == CHARGERS, attached
    return dict(model=strings(tree["/"]["model"])[0],
                merged_sha256=hashlib.sha256(blob).hexdigest(),
                adc_channels=len(chans), thermal_monitors=len(tm),
                protection_channels=PROTECTION, shared_bus=attached,
                wrapper_iommu="iommus" in tree[BUS.rsplit("/", 1)[0]])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kernel", type=Path)
    parser.add_argument("vendor_boot", type=Path)
    parser.add_argument("dtbo", type=Path)
    args = parser.parse_args()
    vb, dtbo = [p.read_bytes() for p in (args.vendor_boot, args.dtbo)]
    assert tuple(hashlib.sha256(x).hexdigest() for x in (vb, dtbo)) == SUPPORT_HASHES
    assert vb[:8] == b"VNDRBOOT" and u32(vb, 8, "<") == 4
    page = u32(vb, 12, "<")
    pad = lambda n: ((n + page - 1) // page) * page
    start = pad(u32(vb, 2096, "<")) + pad(u32(vb, 24, "<"))
    bases = vb[start:start + u32(vb, 2100, "<")]
    assert u32(dtbo, 0) == 0xd7b7ab1e and u32(dtbo, 16) == 1
    length, offset = struct.unpack_from(">II", dtbo, u32(dtbo, 20))
    result = []
    table = channel_table(args.kernel)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "overlay").write_bytes(dtbo[offset:offset + length])
        while bases:
            assert len(bases) >= 40 and u32(bases, 0) == 0xd00dfeed
            size = u32(bases, 4)
            assert 40 <= size <= len(bases)
            (tmp / "base").write_bytes(bases[:size])
            bases = bases[size:]
            subprocess.run(["fdtoverlay", "-i", tmp / "base", "-o",
                            tmp / "merged", tmp / "overlay"], check=True)
            result.append(check((tmp / "merged").read_bytes(), table))
    assert len(result) == 8
    print(json.dumps({"support_sha256": SUPPORT_HASHES, "boards": result}, indent=2))


if __name__ == "__main__":
    main()
