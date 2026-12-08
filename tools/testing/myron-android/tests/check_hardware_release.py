#!/usr/bin/env python3
"""Check the full Myron hardware profile against the files intended for release."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys

from test_vm import check_signed_module_crcs, value as modinfo_field


# Firmware transports, codec components and clock suppliers can be required
# without generating an ELF dependency on the eventual consumer.
REQUIRED = {
    "Wi-Fi": ("cnss2", "mhi", "qrtr_mhi", "qca_cld3_peach_v2"),
    "Sensors": ("qcom_q6v5_pas", "frpc_adsprpc", "pdr_interface", "qcom_pdr_msg"),
    "Bluetooth": ("msm_geni_serial", "btpower", "btfmcodec", "bt_fm_swr"),
    "Modem": ("qcom_q6v5_pas", "rmnet_core", "ipam", "smem_mailbox"),
    "Audio": ("qcom_q6v5_pas", "gpr_dlkm", "machine_dlkm", "tfa98xx_dlkm", "btfmcodec", "bt_fm_swr", "swr_ctrl_dlkm", "lpass_bt_swr_dlkm"),
    "Camera": ("leds_qcom_flash", "camera", "camcc_canoe", "frpc_adsprpc", "qcom_q6v5_pas", "synx_driver",
               "msm_hw_fence", "msm_mmrm", "smmu_proxy_dlkm"),
}
ALIASES = {
    "Wi-Fi": ("platform:cnss-peach-hdd", "mhi:IPCR", "of:N*T*Cqcom,cnss-peach"),
    "Sensors": ("of:N*T*Cqcom,canoe-adsp-pas", "of:N*T*Cqcom,fastrpc"),
    "Bluetooth": ("of:N*T*Cqcom,wcn786x", "of:N*T*Cqcom,pmh0104-gpio",
                  "of:N*T*Cqcom,msm-geni-serial-hs", "of:N*T*Cqcom,btfmswr_slave"),
    "Modem": ("of:N*T*Cqcom,canoe-modem-pas", "of:N*T*Cqcom,rmnet-ipa3"),
    "Audio": ("of:N*T*Cqcom,canoe-adsp-pas", "of:N*T*Cqcom,canoe-asoc-snd", "i2c:tfa98xx"),
    "Camera": ("of:N*T*Cqcom,spmi-flash-led", "of:N*T*Cqcom,canoe-cdsp-pas", "of:N*T*Cqcom,canoe-cambistmclkcc",
               "of:N*T*Cqcom,canoe-camcc", "of:N*T*Cqcom,canoe-llcc",
               "of:N*T*Cqcom,msm-hw-fence", "platform:ipclite-synx", "of:N*T*Csmmu-proxy-sender"),
}


# The stock CPAS and MMRM objects call these provider APIs directly. A copy of
# the function name in diagnostics or an undefined ELF symbol is insufficient.
CAMERA_EXPORTS = {
    "qcom_flash_led_get_max_avail_current",
    "qcom_qtee_camera_client_env", "rpmh_get_device", "rpmh_drv_start",
    "rpmh_drv_stop", "rpmh_write_sleep_and_wake_no_child", "qcom_clk_crm_set_rate",
    "qcom_clk_get_voltage", "smmu_proxy_get_csf_version", "smmu_proxy_switch_sid",
    "synx_hwfence_init_ops", "mmrm_client_register", "qcom_camcc_set_bw",
    "qcom_camera_display_usage", "qcom_camera_alloc_legacy", "qcom_camera_prepare_import", "qcom_camera_heap_transaction",
    "qcom_camera_alloc_protected", "qcom_camera_can_proxy", "gunyah_rm_lend_range",
    "gunyah_rm_reclaim_range", "gunyah_rm_get_msgq_pair", "qcom_iommu_get_fault_ids",
}


def camera_exports(out, modules, loaded):
    exports = set()
    def collect(lines):
        for line in lines:
            fields = line.split()
            if fields and fields[-1].startswith("__ksymtab_"):
                exports.add(fields[-1].removeprefix("__ksymtab_"))
    with (out / "System.map").open() as symbols:
        collect(symbols)
    # A board provider may be built in, or exported by any module in the
    # selected boot order. Scan ELF symbol tables from those exact modules.
    missing = CAMERA_EXPORTS - exports
    for name in loaded:
        if not missing:
            break
        elf = modules[name]
        binary = elf.read_bytes()
        if not any(("__ksymtab_" + symbol + "\0").encode() in binary for symbol in missing):
            continue
        result = subprocess.check_output(["nm", "--defined-only", str(elf)], text=True)
        collect(result.splitlines())
        missing = CAMERA_EXPORTS - exports
    return missing


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").digest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("out", "image", "signed-dir", "properties"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--audio-profile", choices=("native", "desktop", "bluetooth", "vendor"), default="native",
                        help="Use vendor for ROM-built properties and unmodified vendor HAL configurations")
    parser.add_argument("--additional-module-root", action="append", type=Path, default=[],
                        help="Extracted vendor ramdisk or system_dlkm directory used by this boot")
    parser.add_argument("--on-demand", action="append", default=[], choices=("rmnet_shs", "rmnet_perf", "rmnet_offload"),
                        help="Module installed for Android init to request outside modules.load")
    args = parser.parse_args()
    out, modules = args.out, args.signed_dir
    errors = []
    if digest(args.image) != digest(out / "arch/arm64/boot/Image"):
        errors.append("Image does not match the build supplying the kernel metadata")
    image = args.image.read_bytes()
    release = (out / "include/config/kernel.release").read_text().strip()
    for root in args.additional_module_root:
        if not root.is_dir():
            errors.append(f"missing module root {root}")
            continue
        for module in sorted(root.rglob("*.ko*")):
            if not module.is_file() or not module.name.endswith((".ko", ".ko.gz", ".ko.xz", ".ko.zst")):
                continue
            try:
                magic = modinfo_field(module, "vermagic")
            except (OSError, subprocess.CalledProcessError) as err:
                errors.append(f"{module}: {err}")
                continue
            if magic.split()[:1] != [release]:
                errors.append(f"{module}: expected {release}, found {magic or 'no vermagic'}")
    order = (modules / "modules.load").read_text().split()
    paths = {f.stem: f for f in modules.glob("*.ko")}
    inventory = order + args.on_demand
    if len(inventory) != len(set(inventory)) or set(inventory) != paths.keys():
        errors.append("modules.load and on-demand modules differ from the module inventory")
    if args.on_demand:
        depfile = modules / "modules.dep"
        rows = depfile.read_text().splitlines() if depfile.is_file() else []
        indexed = {Path(row.split(":", 1)[0]).stem for row in rows if ":" in row}
        for name in sorted(set(args.on_demand) - indexed):
            errors.append(f"{name}: missing on-demand modprobe index in modules.dep")
    # Each built-in record has a module name prefix, e.g. pinctrl_spmi_gpio.alias=...
    records = (out / "modules.builtin.modinfo").read_bytes().decode().split("\0")
    aliases = {record.split(".alias=", 1)[1] for record in records if ".alias=" in record}
    expected_pre = {"lpass_bt_swr_dlkm": "bt_fm_swr", "machine_dlkm": "btfmcodec"}
    loaded = set()
    for name in inventory:
        if name not in paths:
            continue
        lines = subprocess.check_output(["modinfo", str(paths[name])], text=True).splitlines()
        fields = {}
        for line in lines:
            key, _, value = line.partition(":")
            fields.setdefault(key, []).append(value.strip())
        aliases.update(fields.get("alias", []))
        if fields.get("name") != [name]:
            errors.append(f"{name}: internal module name differs from load-list entry")
        if not fields.get("signer", [""])[0] or fields.get("vermagic", [""])[0].split()[:1] != [release]:
            errors.append(f"{name}: missing signature or wrong kernel release")
        deps = fields.get("depends", [""])[0].replace("-", "_").split(",")
        missing = sorted(set(filter(None, deps)) - loaded)
        if missing:
            errors.append(f"{name}: unavailable earlier in modules.load: {', '.join(missing)}")
        pre = set()
        for record in fields.get("softdep", []):
            mode = None
            for token in record.split():
                if token in ("pre:", "post:"):
                    mode = token
                elif mode == "pre:":
                    pre.add(token.replace("-", "_"))
        if name in expected_pre and expected_pre[name] not in pre:
            errors.append(f"{name}: missing declared prerequisite {expected_pre[name]}")
        for supplier in sorted((pre & paths.keys()) - loaded):
            errors.append(f"{name}: soft dependency {supplier} must load earlier")
        loaded.add(name)

    baseline = Path(__file__).resolve().parents[1] / "profiles/v30/vendor_dlkm/lib/modules/modules.load"
    missing = set(baseline.read_text().split()) - loaded
    if missing:
        errors.append("desktop baseline: " + ", ".join(sorted(missing)))
    if not errors:
        try:
            check_signed_module_crcs(out / "Module.symvers", modules, inventory)
        except (ValueError, OSError, subprocess.CalledProcessError) as err:
            errors.append(str(err))
    props = dict(line.split("=", 1) for line in args.properties.read_text().splitlines()
                 if "=" in line and not line.lstrip().startswith("#"))
    opts = modules / "modules.options"
    links = [line.split("#", 1)[0].split() for line in opts.read_text().splitlines()] if opts.exists() else []

    missing_exports = camera_exports(out, paths, loaded)
    for group, required in REQUIRED.items():
        gaps = sorted(set(required) - loaded) + sorted(set(ALIASES[group]) - aliases)
        if group == "Sensors":
            if args.audio_profile == "vendor":
                if b"MYRON25 readonly binds audio=" in image:
                    gaps.append("vendor profile requires the kernel built without MYRON_DESKTOP_TEST")
            else:
                variant = {"native": "hardware", "desktop": "desktop-audio", "bluetooth": "bluetooth-audio"}[args.audio_profile]
                profile = baseline.parents[4] / variant / "vendor_dlkm/etc/build.prop"
                if digest(args.properties) != digest(profile) or digest(profile).hex().encode() not in image:
                    gaps.append("Image and EROFS do not select the expected sensor profile")
        if group == "Audio":
            stubmode = props.get("vendor.audio.hal.stubmode")
            expect = {"native": ("0",), "vendor": (None, "0", "false")}.get(args.audio_profile, ("1",))
            if stubmode not in expect:
                gaps.append("unexpected audio profile")
            if {"machine_dlkm", "btfmcodec", "bt_fm_swr"} <= loaded:
                if order.index("bt_fm_swr") > order.index("machine_dlkm"):
                    gaps.append("SoundWire endpoint loads after machine driver")
                for name in ("btaudio_fm_tx", "btaudio_tx", "btaudio_rx", "btaudio_tx2"):
                    dai = name.encode() + b"\0"
                    if any(dai not in paths[key].read_bytes() for key in ("machine_dlkm", "bt_fm_swr")):
                        gaps.append("unmatched WCN audio DAI " + name)
            if args.audio_profile in ("desktop", "bluetooth"):
                audio_xml = args.properties.with_name("myron25_audio.xml")
                if not audio_xml.is_file() or digest(audio_xml).hex().encode() not in image:
                    gaps.append("desktop audio policy absent or unmatched")
            if not any(o[:2] == ["options", "machine_dlkm"] and "myron_tfa_links=1" in o[2:] for o in links):
                gaps.append("missing TFA links option")
        if group == "Bluetooth" and args.audio_profile == "bluetooth":
            profile = Path(__file__).resolve().parents[1] / "profiles/bluetooth-audio/vendor_dlkm/etc"
            for name in ("build.prop", "myron_audio_services.prop", "myron_audio_interfaces.xml"):
                actual = args.properties.with_name(name)
                if not actual.is_file() or digest(actual) != digest(profile / name) or digest(actual).hex().encode() not in image:
                    gaps.append("unmatched Bluetooth audio config " + name)
        if group == "Camera":
            gaps.extend("export " + symbol for symbol in sorted(missing_exports))
        if group == "Camera" and "camera" in loaded:
            undefined = subprocess.check_output(["nm", "-u", paths["camera"]], text=True).split()
            if "qcom_flash_led_get_max_avail_current" not in undefined:
                gaps.append("camera.ko does not use the PMIC current limit")
            if b"qcom,cam-req-mgr\0" not in paths["camera"].read_bytes():
                gaps.append("no request-manager driver in camera.ko")
        if gaps:
            errors.append(group + ": " + ", ".join(gaps))
        else:
            print(f"PASS {group} module, supplier and profile checks")
    for error in errors:
        print("BLOCKED " + error, file=sys.stderr)
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(main())
