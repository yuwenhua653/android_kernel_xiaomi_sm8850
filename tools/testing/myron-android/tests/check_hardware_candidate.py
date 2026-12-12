#!/usr/bin/env python3
"""Check an offline candidate graph against the rebuilt kernel.

The source v42 package remains untouched. Old signatures are not evidence of
loadability with a new kernel signing key; this is not a release image.
"""
import argparse
from pathlib import Path
import shutil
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
    p.add_argument("--stage", type=Path, help="Create a new offline symlink inventory (not a release image)")
    p.add_argument("--all-rebuilt", action="store_true", help="Require every provider from a fresh kernel/external build")
    p.add_argument("--charge-qual", type=Path, help="Matching charging qualification build for the readonly profile")
    a = p.parse_args()
    config = set((a.kernel_build / ".config").read_text().splitlines())
    if any(line in config for key in ("MYRON_MCA_BASE", "MYRON_MCA_NATIVE_I2C",
            "MYRON_MCA_WIRELESS_I2C", "MYRON_IC_FIRMWARE_PROGRAMMING", "I2C_CHARDEV")
            for line in (f"CONFIG_{key}=y", f"CONFIG_{key}=m")):
        raise ValueError("desktop candidate must not use native charge or raw I2C config")
    names = [norm(Path(x).stem) for x in (a.baseline / "modules.load").read_text().split()]
    modules = {n: a.baseline / (n + ".ko") for n in names}
    assert len(modules) == len(names)
    replacements = {
        "gpi": find_one(a.kernel_build, "gpi"),
        "spi_geni_qcom": find_one(a.kernel_build, "spi-geni-qcom"),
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
        "msm_hw_fence": find_one(a.external / "mm-drivers/hw_fence", "msm_hw_fence"),
        "synx_driver": find_one(a.external / "synx-kernel", "synx-driver"),
        "msm_mmrm": find_one(a.external / "mmrm-driver", "msm-mmrm"),
        "smmu_proxy_dlkm": find_one(a.external / "securemsm-kernel", "smmu_proxy_dlkm"),
        "camera": find_one(a.external / "camera-kernel", "camera"),
    }
    for name in ("machine_dlkm", "snd_event_dlkm", "lpass_bt_swr_dlkm",
                 "swr_haptics_dlkm", "spf_core_dlkm", "gpr_dlkm"):
        replacements[name] = find_one(a.external / "audio-kernel", name)
    modules.update(replacements)
    if a.all_rebuilt:
        if not a.charge_qual:
            p.error("--all-rebuilt needs --charge-qual for the four readonly providers")
        rebuilt = {}
        for root in (a.kernel_build, a.external):
            for f in root.rglob("*.ko"):
                rebuilt.setdefault(norm(f.stem), []).append(f)
        # Do not pick up the native alternative GPI or MCA from charge-qual.
        for name, subdir in (("qti_pmic_glink", "transport"), ("ucsi_qti_glink", "ucsi"),
                             ("myron_mca_readonly", "readonly"), ("myron_adc5_gen4", "adc")):
            rebuilt[name] = [find_one(a.charge_qual / subdir, name)]
        for name in modules:
            matches = rebuilt.get(name, [])
            if len(matches) != 1:
                raise ValueError(f"{name}: fresh graph requires one built object, got {len(matches)}")
            modules[name] = matches[0]
    magic = value(a.baseline / "socinfo.ko", "vermagic")
    graph = {}
    for n, f in modules.items():
        if value(f, "vermagic") != magic or norm(value(f, "name")) != n:
            raise ValueError(f"{f}: wrong module ABI or name")
        deps = {norm(x) for x in value(f, "depends").split(",") if x}
        if not deps <= modules.keys():
            raise ValueError(f"{n}: missing providers {deps - modules.keys()}")
        pre = set()
        mode = None
        for token in value(f, "softdep").split():
            if token in ("pre:", "post:"):
                mode = token
            elif mode == "pre:":
                pre.add(norm(token))
        required = {"machine_dlkm": {"btfmcodec", "bt_fm_swr"},
                    "lpass_bt_swr_dlkm": {"bt_fm_swr"}}.get(n, set())
        if not required <= pre & modules.keys():
            raise ValueError(f"{n}: missing required audio pre-dependencies {required}")
        graph[n] = deps | (pre & modules.keys())
    # Keep as much of the known working desktop order as possible. Move a
    # provider earlier only when a hard or present soft dependency needs it.
    ordered, visiting = [], set()
    def visit(n):
        if n in ordered:
            return
        if n in visiting:
            raise ValueError(f"module dependency cycle at {n}")
        visiting.add(n)
        for dep in sorted(graph[n], key=list(modules).index):
            visit(dep)
        visiting.remove(n)
        ordered.append(n)
    for n in modules:
        visit(n)
    with tempfile.TemporaryDirectory(prefix="myron-v44-graph-") as tmp:
        stage = Path(tmp)
        for n, f in modules.items():
            (stage / (n + ".ko")).symlink_to(f.resolve())
        (stage / "modules.load").write_text("\n".join(ordered) + "\n")
        errors = check(stage, config)
        if errors:
            raise ValueError("\n".join(errors))
        check_signed_module_crcs(a.kernel_build / "Module.symvers", stage, ordered)
        if a.stage:
            a.stage.mkdir(parents=True, exist_ok=False)
            for n, f in modules.items():
                (a.stage / (n + ".ko")).symlink_to(f.resolve())
            shutil.copyfile(stage / "modules.load", a.stage / "modules.load")
            if (a.baseline / "modules.options").is_file():
                shutil.copyfile(a.baseline / "modules.options", a.stage / "modules.options")
    count = len(modules) if a.all_rebuilt else len(replacements)
    print(f"PASS offline hardware graph: {len(modules)} providers; "
          f"{count} freshly built replacements/additions. No module load or flash test.")


if __name__ == "__main__":
    main()
