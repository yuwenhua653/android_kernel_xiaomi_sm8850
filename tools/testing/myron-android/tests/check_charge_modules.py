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
    a = p.parse_args()
    omitted = {"myron_bq27z561", "myron_mca_readonly", "i2c_msm_geni", "msm_gpi"}
    order = (a.v41_modules / "modules.load").read_text().split()
    assert len(order) == 95 and omitted <= set(order)
    mca = list(a.native_mca.rglob("*.ko"))
    assert len(mca) == 49
    modules = {name: a.v41_modules / (name + ".ko")
               for name in order if name not in omitted}
    for f in [*mca, *a.adc.glob("*.ko"), *a.native_i2c.glob("*.ko"), *a.miev.glob("*.ko")]:
        name = normalize(info("modinfo", "-F", "name", f))
        assert name not in modules, name
        modules[name] = f
    replaced = set()
    for f in a.replace:
        name = normalize(info("modinfo", "-F", "name", f))
        assert name in modules and name not in replaced, name
        modules[name] = f
        replaced.add(name)
    assert len(modules) == 144
    assert not {"myron_bq27z561", "myron_mca_readonly"} & modules.keys()
    assert {"i2c_msm_geni", "msm_gpi", "bq27z561", "myron_adc5_gen4",
            "sc8581", "hl7603"} <= modules.keys()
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
    visited = set()
    while len(visited) != len(graph):
        ready = {n for n, deps in graph.items() if deps <= visited} - visited
        assert ready, "dependency cycle: " + repr(set(graph) - visited)
        visited.update(ready)
    print(f"PASS native qualification: {len(modules)} modules, {imports} import CRCs, "
          f"49 MCA modules, no duplicate exports or dependency cycle; "
          "independent gauge/readonly clients omitted. "
          f"Rebuilt providers: {', '.join(sorted(replaced)) or 'none'}. "
          "No load or charging test.")


if __name__ == "__main__":
    main()
