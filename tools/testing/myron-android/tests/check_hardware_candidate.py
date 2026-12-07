#!/usr/bin/env python3
"""Check only a mixed, offline candidate graph against the rebuilt kernel.

The source v42 package remains untouched. Old signatures are not evidence of
loadability with a new kernel signing key; this is not a release image.
"""
import argparse
from pathlib import Path
import tempfile
from check_hardware_revisions import check
from test_vm import check_signed_module_crcs, value


def norm(name):
    return name.replace("-", "_")


def find_one(root, name):
    files = list(root.rglob(name + ".ko"))
    if len(files) != 1:
        raise ValueError(f"{name}: expected one rebuilt module, found {len(files)}")
    return files[0]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kernel_build", type=Path)
    p.add_argument("baseline", type=Path)
    p.add_argument("external", type=Path)
    a = p.parse_args()
    names = [norm(Path(x).stem) for x in (a.baseline / "modules.load").read_text().split()]
    modules = {n: a.baseline / (n + ".ko") for n in names}
    assert len(modules) == len(names)
    replacements = {
        "msm_gpi": find_one(a.kernel_build, "msm_gpi"),
        "i2c_msm_geni": find_one(a.kernel_build, "i2c-msm-geni"),
        "mhi": find_one(a.kernel_build, "mhi"),
        "qrtr_mhi": find_one(a.kernel_build, "qrtr-mhi"),
        "leds_qcom_flash": find_one(a.kernel_build, "leds-qcom-flash"),
        "cnss2": find_one(a.external / "wlan/platform", "cnss2"),
        "wcd_core_dlkm": find_one(a.external / "audio-kernel", "wcd_core_dlkm"),
        "wcd9xxx_dlkm": find_one(a.external / "audio-kernel", "wcd9xxx_dlkm"),
        "pinctrl_lpi_dlkm": find_one(a.external / "audio-kernel", "pinctrl_lpi_dlkm"),
        "btpower": find_one(a.external / "bt-kernel", "btpower"),
        "btfmcodec": find_one(a.external / "bt-kernel", "btfmcodec"),
        "bt_fm_swr": find_one(a.external / "bt-kernel", "bt_fm_swr"),
    }
    modules.update(replacements)
    magic = value(a.baseline / "socinfo.ko", "vermagic")
    graph = {}
    for n, f in modules.items():
        if value(f, "vermagic") != magic or norm(value(f, "name")) != n:
            raise ValueError(f"{f}: wrong module ABI or name")
        deps = {norm(x) for x in value(f, "depends").split(",") if x}
        if not deps <= modules.keys():
            raise ValueError(f"{n}: missing providers {deps - modules.keys()}")
        graph[n] = deps
    ordered = []
    remaining = list(modules)
    while remaining:
        ready = [n for n in remaining if graph[n] <= set(ordered)]
        if not ready:
            raise ValueError(f"module dependency cycle: {remaining}")
        ordered.extend(ready)
        remaining = [n for n in remaining if n not in ready]
    with tempfile.TemporaryDirectory(prefix="myron-v44-graph-") as tmp:
        stage = Path(tmp)
        for n, f in modules.items():
            (stage / (n + ".ko")).symlink_to(f.resolve())
        (stage / "modules.load").write_text("\n".join(ordered) + "\n")
        errors = check(stage)
        if errors:
            raise ValueError("\n".join(errors))
        check_signed_module_crcs(a.kernel_build / "Module.symvers", stage, ordered)
    print(f"PASS offline hardware graph: {len(modules)} providers; "
          f"{len(replacements)} freshly built replacements/additions. No module load or flash test.")


if __name__ == "__main__":
    main()
