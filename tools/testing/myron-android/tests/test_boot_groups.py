#!/usr/bin/env python3
"""Boot each K90PM hardware group with the baseline modules and the same kernel."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

from test_vm import value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "ext", "image", "boot-dtb", "fixtures", "signed-dir", "log-dir"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    tests = Path(__file__).resolve().parent
    signed = args.signed_dir.resolve()
    order = (signed / "modules.load").read_text().split()
    if len(order) != len(set(order)) or set(order) != {p.stem for p in signed.glob("*.ko")}:
        raise ValueError("source module tree differs from its boot load list")
    baseline = (tests.parent / "profiles/v30/vendor_dlkm/lib/modules/modules.load").read_text().split()
    dependencies = {
        name: [dep.replace("-", "_") for dep in value(signed / f"{name}.ko", "depends").split(",") if dep]
        for name in order
    }
    for index, name in enumerate(order):
        if not set(dependencies[name]).issubset(order[:index]):
            raise ValueError(f"{name} has a missing or late dependency in the source image")

    def closure(roots):
        result = set()
        pending = list(roots)
        while pending:
            name = pending.pop()
            if name not in result:
                result.add(name)
                pending.extend(dependencies[name])
        return result

    audio_modules = {p.stem.replace("-", "_") for p in (args.ext / "audio-kernel").rglob("*.ko")}
    groups = {
        "desktop": [],
        # The WLAN firmware advertises its QMI service over the MHI IPCR channel.
        # This is a runtime dependency even though qcacld imports no QRTR-MHI symbols.
        "wlan": ["qrtr_mhi", "qca_cld3_peach_v2"],
        "bluetooth": ["msm_geni_serial", "btpower", "btfmcodec", "bt_fm_swr"],
        "camera": ["camera", "camcc_canoe", "msm_mmrm", "smmu_proxy_dlkm", "msm_hw_fence", "synx_driver", "llcc_qcom", "cambistmclkcc_canoe", "qcom_q6v5_pas", "frpc_adsprpc"],
        "sensors": ["qcom_q6v5_pas", "frpc_adsprpc", "pdr_interface", "qcom_pdr_msg"],
        "modem": ["qcom_q6v5_pas", "rmnet_core", "smem_mailbox"],
        "audio": ["qcom_q6v5_pas", "bt_fm_swr", "tfa98xx_dlkm", *(name for name in order if name in audio_modules)],
    }
    sets = {group: closure(baseline + roots) for group, roots in groups.items()}
    if set().union(*sets.values()) != set(order):
        raise ValueError("hardware groups do not cover the signed image")
    wlan_order = (tests.parent / "profiles/wlan/vendor_dlkm/lib/modules/modules.load").read_text().split()
    if wlan_order != [name for name in order if name in sets["wlan"]]:
        raise ValueError("WLAN boot profile differs from the desktop and Peach dependency closure")
    args.log_dir.mkdir(parents=True, exist_ok=True)
    for group, names in sets.items():
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            load_file = root / "modules.load"
            load_file.write_text("".join(f"{name}\n" for name in order if name in names))
            for name in names:
                (root / f"{name}.ko").symlink_to(signed / f"{name}.ko")
            if "machine_dlkm" in names:
                (root / "modules.options").symlink_to(signed / "modules.options")
            print(f"{group}: {len(names)} signed modules", flush=True)
            subprocess.run([
                sys.executable, tests / "test_vm.py", "--out", args.out, "--ext", args.ext,
                "--image", args.image, "--fixtures", args.fixtures, "--boot-dtb", args.boot_dtb,
                "--fixture-soc", "canoep" if group == "camera" else "canoe",
                "--signed-dir", root, "--modules", load_file, "--log", args.log_dir / f"{group}.log",
            ], check=True)


if __name__ == "__main__":
    main()
