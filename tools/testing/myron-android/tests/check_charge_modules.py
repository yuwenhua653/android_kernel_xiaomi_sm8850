#!/usr/bin/env python3
"""Verify, but do not load, the complete native MCA alternative module graph."""
import argparse
from pathlib import Path
import subprocess


def info(*args):
    return subprocess.check_output(args, text=True).strip()


def normalize(name):
    return name.replace("-", "_")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kernel_build", type=Path)
    p.add_argument("v41_modules", type=Path)
    p.add_argument("adc", type=Path)
    p.add_argument("native_i2c", type=Path)
    p.add_argument("miev", type=Path)
    p.add_argument("native_mca", type=Path)
    p.add_argument("--replace", type=Path, action="append", default=[],
                   help="Verify a rebuilt existing provider in the alternative graph")
    p.add_argument("--qup4-i2c", type=Path,
                   help="Add the separate native QUP4 receiver controller")
    p.add_argument("--combined", action="store_true",
                   help="Use the complete desktop hardware candidate as the base")
    a = p.parse_args()
    omitted = {"myron_bq27z561", "myron_mca_readonly", "i2c_msm_geni", "msm_gpi"}
    order = (a.v41_modules / "modules.load").read_text().split()
    assert omitted <= set(order) and len(order) == len(set(order))
    if a.combined:
        assert {"btfmcodec", "bt_fm_swr", "camera", "leds_qcom_flash",
                "myron_adc5_gen4"} <= set(order)
        omitted.add("myron_adc5_gen4")
        assert a.qup4_i2c, "combined native candidate must include its QUP4 bus"
    else:
        assert len(order) == 95
    mca = list(a.native_mca.rglob("*.ko"))
    assert len(mca) == 49
    modules = {name: a.v41_modules / (name + ".ko")
               for name in order if name not in omitted}
    for f in [*mca, *a.adc.glob("*.ko"), *a.native_i2c.glob("*.ko"), *a.miev.glob("*.ko")]:
        name = normalize(info("modinfo", "-F", "name", f))
        assert name not in modules, name
        modules[name] = f
    if a.qup4_i2c:
        assert normalize(info("modinfo", "-F", "name", a.qup4_i2c)) == "i2c_qcom_geni"
        assert "i2c_qcom_geni" not in modules
        modules["i2c_qcom_geni"] = a.qup4_i2c
    replaced = set()
    for f in a.replace:
        name = normalize(info("modinfo", "-F", "name", f))
        assert name in modules and name not in replaced, name
        modules[name] = f
        replaced.add(name)
    expected_count = 144 + (len(order) - len(omitted) - (95 - 4)) + bool(a.qup4_i2c)
    assert len(modules) == expected_count
    assert not {"myron_bq27z561", "myron_mca_readonly"} & modules.keys()
    assert {"i2c_msm_geni", "msm_gpi", "bq27z561", "myron_adc5_gen4",
            "sc8581", "hl7603"} <= modules.keys()
    if a.qup4_i2c:
        config = (a.kernel_build / ".config").read_text().splitlines()
        for name in ("i2c_qcom_geni", "gpi", "sc96281_charger"):
            version = "myron-v45-qup4-native"
            if name != "sc96281_charger" and "CONFIG_I2C_MYRON_QUP4_NFC=y" in config:
                version = "myron-v62-qup4-nfc"
            assert info("modinfo", "-F", "version", modules[name]) == version, name
        assert "gpi" in replaced
    provided = {}
    for line in (a.kernel_build / "Module.symvers").read_text().splitlines():
        crc, symbol, provider, *_ = line.split()
        if provider == "vmlinux":
            provided[symbol] = (crc, provider)
    magic = info("modinfo", "-F", "vermagic", a.v41_modules / "socinfo.ko")
    graph = {}
    for name, f in modules.items():
        assert info("modinfo", "-F", "vermagic", f) == magic, f
        graph[name] = {normalize(x) for x in info("modinfo", "-F", "depends", f).split(",") if x}
        assert graph[name] <= modules.keys(), (name, graph[name] - modules.keys())
        result = subprocess.run(["modprobe", "--show-exports", f], text=True, capture_output=True)
        if result.returncode:
            assert result.returncode == 1 and "No data available" in result.stderr, f
            continue
        for line in result.stdout.splitlines():
            crc, symbol = line.split()
            assert symbol not in provided, (name, symbol)
            provided[symbol] = (crc, name)
    imports = 0
    for name, f in modules.items():
        for line in info("modprobe", "--show-modversions", f).splitlines():
            crc, symbol = line.split()
            expected, supplier = provided[symbol]
            assert expected == crc, (name, symbol, crc, expected)
            assert supplier in {"vmlinux", name} or supplier in graph[name], (name, symbol, supplier)
            imports += 1
    # Present soft dependencies are relevant to the real load order too.
    for name, f in modules.items():
        mode = None
        for token in info("modinfo", "-F", "softdep", f).split():
            if token in ("pre:", "post:"):
                mode = token
            elif mode == "pre:" and normalize(token) in modules:
                graph[name].add(normalize(token))
    visited = set()
    while len(visited) != len(graph):
        ready = {n for n, deps in graph.items() if deps <= visited} - visited
        assert ready, "dependency cycle: " + repr(set(graph) - visited)
        visited.update(ready)
    print(f"PASS {'combined ' if a.combined else ''}native qualification: {len(modules)} modules, {imports} import CRCs, "
          f"49 MCA modules, no duplicate exports or dependency cycle; "
          "independent gauge/readonly clients omitted. "
          f"Rebuilt providers: {', '.join(sorted(replaced)) or 'none'}. "
          "No load or charging test.")


if __name__ == "__main__":
    main()
