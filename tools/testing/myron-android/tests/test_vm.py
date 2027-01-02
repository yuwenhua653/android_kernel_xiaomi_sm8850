#!/usr/bin/env python3
"""Boot a freshly signed driver set under QEMU virt, checking actual dependencies."""
import argparse
import gzip
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from check_boards import nodes, strings, u32

def fp_overlay(tree):
    """Resolve only a real, enabled PL061 from the running QEMU version."""
    controllers = [props for props in tree.values()
                   if "arm,pl061" in strings(props.get("compatible", b""))
                   and props.get("status", b"okay\0") in (b"okay\0", b"ok\0")
                   and "gpio-controller" in props and props.get("#gpio-cells") == b"\0\0\0\2"]
    if len(controllers) != 1:
        raise ValueError("fingerprint fixture needs one PL061 controller")
    handle = controllers[0].get("phandle", b"")
    if len(handle) != 4 or u32(handle, 0) in (0, 0xffffffff):
        raise ValueError("PL061 missing a valid phandle")
    template = (Path(__file__).with_name("fixtures") / "fp-probe.dtsi").read_text()
    return template.replace("VM_PL061", hex(u32(handle, 0)))

def run(args, **kw):
    return subprocess.run(args, check=True, **kw)

def value(ko, key):
    return subprocess.check_output(["modinfo", "-F", key, ko], text=True).strip()

def module_crcs(module, option):
    result = subprocess.run(["modprobe", option, module], capture_output=True,
                            text=True, env={**os.environ, "LC_ALL": "C"})
    # kmod reports ENODATA for valid modules that export no symbols.
    if option == "--show-exports" and result.returncode == 1 and "No data available" in result.stderr:
        return {}
    result.check_returncode()
    return {symbol: crc for crc, symbol in
            (row.split() for row in result.stdout.splitlines())}

def check_signed_module_crcs(symvers, modules, ordered):
    """Resolve each import against vmlinux or an earlier ELF in the release image."""
    providers = {}
    for row in symvers.read_text().splitlines():
        crc, symbol, provider, *_ = row.split()
        if provider == "vmlinux":
            providers[symbol] = (crc, provider)

    checked = 0
    for name in ordered:
        module = modules / (name + ".ko")
        errors = []
        for symbol, expected in module_crcs(module, "--show-modversions").items():
            provider = providers.get(symbol)
            if provider is None:
                errors.append(f"{symbol}: missing provider")
            elif expected != provider[0]:
                errors.append(f"{symbol}: expects {expected}, {provider[1]} exports {provider[0]}")
            checked += 1
        if errors:
            raise ValueError(f"{module.name}: " + ", ".join(errors))
        for symbol, crc in module_crcs(module, "--show-exports").items():
            if symbol in providers:
                raise ValueError(f"{module.name}: duplicate export {symbol} from {providers[symbol][1]}")
            providers[symbol] = (crc, name)
    print(f"PASS {checked} symbol versions against vmlinux and the packaged module providers")

def check_ipa_dump_caller(module):
    # Check the arguments' caller as well as the code exercised by the fixture.
    # The old caller dereferenced its optional log handle before entering the helper.
    asm = subprocess.check_output(
        ["llvm-objdump", "-dr", "--disassemble-symbols=ipa3_post_init", module], text=True)
    calls = re.findall(r"R_AARCH64_CALL26\s+(\w+)", asm)
    if "ipa_ssr_driver_dump_register_region" in calls:
        raise ValueError("IPA post-init still registers dump regions directly")
    setup = "ipa_ssr_driver_dump_init"
    if calls.count(setup) != 1 or "complete_all" not in calls or calls.index(setup) > calls.index("complete_all"):
        raise ValueError("IPA dump contexts must be ready before post-init wakes its clients")

def build_ipa_dump_fixture(out, ext, signed_dir, tmp):
    ipa = ext / "dataipa"
    def build_id(module):
        notes = subprocess.check_output(["llvm-readelf", "-n", module], text=True)
        return re.search(r"Build ID: ([a-f0-9]+)", notes)[1]
    if signed_dir and build_id(ipa / "ipam.ko") != build_id(signed_dir / "ipam.ko"):
        raise ValueError("IPA dump test needs the object from the build of the signed module")
    check_ipa_dump_caller((signed_dir or ipa) / "ipam.ko")
    fixture = tmp / "ipa_dump"
    shutil.copytree(Path(__file__).with_name("fixtures") / "ipa_dump", fixture)
    compiled = ipa / "drivers/platform/msm/ipa/ipa_v3/ipa_elf_dump.o"
    shutil.copyfile(compiled, fixture / "ipa_elf_dump.o_shipped")
    run(["make", "-s", "-C", out, "ARCH=arm64", "LLVM=1", f"M={fixture}",
         f"KBUILD_EXTRA_SYMBOLS={ipa.resolve() / 'Module.symvers'}", "modules"])
    return fixture / "myron_ipa_dump_test.ko"

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--ext", type=Path, required=True)
    p.add_argument("--log", type=Path, required=True)
    p.add_argument("--modules", type=Path, required=True)
    p.add_argument("--fixtures", type=Path, help="Directory containing the built Myron guest test modules")
    p.add_argument("--signed-dir", type=Path, help="Extracted lib/modules from the candidate EROFS image")
    p.add_argument("--candidate-graph", type=Path, help="Exercise an offline inventory with temporary local signatures; not a release or physical peripheral test")
    p.add_argument("--allow-mixed-btf", action="store_true", help="Observe a retained-module graph despite BTF mismatch diagnostics (never for a release)")
    p.add_argument("--image", type=Path, help="Kernel extracted from the candidate Android boot image")
    p.add_argument("--boot-dtb", type=Path, help="Merged Myron DTB supplying the Android PCIe module option")
    p.add_argument("--fixture-soc", choices=("canoe", "canoep"), default="canoe")
    p.add_argument("--fp-probe", action="store_true",
                   help="Bind mi_fp on the virtual PL061 and exercise the HAL-facing devices")
    a = p.parse_args()
    if a.allow_mixed_btf and not a.candidate_graph:
        p.error("--allow-mixed-btf is only for the exploratory offline candidate")
    normalize = lambda name: name.replace("-", "_")
    wanted = a.modules.read_text().split()
    if a.fp_probe and (not a.candidate_graph or a.fixtures or "mi_fp" not in wanted):
        p.error("fingerprint probing requires the offline mi_fp graph only")
    if a.candidate_graph:
        if a.signed_dir or a.image:
            p.error("--candidate-graph is a separate test, not a signed-image qualification")
        objects = {normalize(k.stem): k for k in a.candidate_graph.glob("*.ko")}
        if wanted != (a.candidate_graph / "modules.load").read_text().split() or set(wanted) != set(objects) or len(wanted) != len(objects):
            raise ValueError("offline graph and its load order must match exactly")
    else:
        objects = {normalize(k.stem): k for directory in (a.out, a.ext) for k in directory.rglob("*.ko")}
    ordered, visiting = [], set()
    def visit(name):
        name = normalize(name)
        if name in ordered: return
        if name in visiting: raise ValueError(f"cycle at {name}")
        if name not in objects: raise ValueError(f"missing module {name}")
        visiting.add(name)
        for dep in filter(None, value(objects[name], "depends").split(",")):
            visit(dep)
        visiting.remove(name)
        ordered.append(name)
    for name in wanted: visit(name)
    if a.signed_dir:
        check_signed_module_crcs(a.out / "Module.symvers", a.signed_dir, ordered)
    if a.candidate_graph:
        if ordered != wanted:
            raise ValueError("offline graph must already be in dependency order")
        check_signed_module_crcs(a.out / "Module.symvers", a.candidate_graph, ordered)
        options = a.candidate_graph / "modules.options"
        expected = ["options", "machine_dlkm", "myron_tfa_links=1"] if "machine_dlkm" in ordered else []
        if "myron_mca_readonly" in ordered:
            expected += ["options", "myron_mca_readonly", "enable_readonly=1", "enable_power_supply=1"]
        if (options.read_text().split() if options.exists() else []) != expected:
            raise ValueError("offline graph module options are not represented in the guest")
    check_pcie = bool(a.fixtures and "pci_msm_drv" in ordered)
    check_camera_routes = "camera" in ordered or "cambistmclkcc_canoe" in ordered
    if "camera" in ordered and not a.fixtures and not a.candidate_graph:
        raise ValueError("a camera release requires the compiled Canoe routing fixture")
    check_ipa_dump = bool(a.fixtures and "ipam" in ordered)
    with tempfile.TemporaryDirectory() as scratch:
        t = Path(scratch)
        init = t / "init"
        defines = ["-DMYRON_QEMU_FIXTURES"] if a.fixtures else []
        if a.fp_probe:
            defines.append("-DMYRON_QEMU_FP_PROBE")
        run(["clang", "--target=aarch64-linux-gnu", *defines, "-Os", "-nostdlib", "-static", "-fno-builtin", "-fuse-ld=lld", "-Wl,-e,_start", Path(__file__).with_name("vm-init.c"), "-o", init])
        entries = [f"file /init {init} 0755 0 0", "dir /sys 0755 0 0", "dir /modules 0755 0 0", "dir /dev 0755 0 0",
                   "nod /dev/console 0600 0 0 c 5 1", "nod /dev/ttyAMA0 0600 0 0 c 204 64"]
        board_option = a.boot_dtb is not None and "pci_msm_drv" in ordered
        if board_option:
            bootargs, = strings(nodes(a.boot_dtb.read_bytes())["/chosen"]["bootargs"])
            key = "pci-msm-drv."
            option, = [arg[len(key):] for arg in bootargs.split() if arg.startswith(key + "pcie_sm_regs=")]
            path = t / "pcie.options"
            path.write_text(option)
            entries.append(f"file /pcie.options {path} 0400 0 0")
        for name in ordered:
            f = t / (name + ".ko")
            shutil.copyfile(objects[name], f)
            run(["llvm-strip","--strip-debug",f])
            if a.candidate_graph and value(f, "signer"):
                raise ValueError(f"strip did not remove the old signature from {name}")
            if name == ordered[0]:
                unsigned = t / "unsigned"
                shutil.copyfile(f, unsigned)
                entries.append(f"file /unsigned.ko {unsigned} 0400 0 0")
            if a.signed_dir:
                source = a.signed_dir / f.name
                if not value(source, "signer") or value(source, "vermagic") != value(objects[name],"vermagic"):
                    raise ValueError(f"unmatched signed module: {name}")
                shutil.copyfile(source, f)
            else:
                run([a.out / "scripts/sign-file", "sha1", a.out / "certs/signing_key.pem", a.out / "certs/signing_key.x509", f])
            entries.append(f"file /modules/{f.name} {f} 0400 0 0")
        if a.fixtures:
            fixtures = [("fixture.ko", "fixture.ko"), ("myron_bq_mock.ko", "gauge-test.ko")]
            if check_pcie:
                fixtures.append(("myron_pcie_mock.ko", "pcie-test.ko"))
            if check_pcie or check_camera_routes:
                fixtures.append(("myron_icc_mock.ko", "icc-test.ko"))
            if "bt_fm_swr" in ordered:
                fixture = t / "btfm"
                shutil.copytree(Path(__file__).with_name("fixtures") / "btfm", fixture)
                audio = (a.ext / "audio-kernel").resolve()
                run(["make", "-s", "-C", a.out, "ARCH=arm64", "LLVM=1", f"M={fixture}",
                     f"MYRON_AUDIO_INCLUDE={audio / 'source/include'}",
                     f"KBUILD_EXTRA_SYMBOLS={audio / 'Module.symvers'}", "modules"])
                fixtures.append((fixture / "myron_btfm_test.ko", "btfm-test.ko"))
            if check_ipa_dump:
                fixtures.append((build_ipa_dump_fixture(a.out, a.ext, a.signed_dir, t), "ipa-dump-test.ko"))
            for src, dst in fixtures:
                f = t / dst
                shutil.copyfile(a.fixtures / src, f)
                run(["llvm-strip","--strip-debug",f])
                run([a.out / "scripts/sign-file", "sha1", a.out / "certs/signing_key.pem", a.out / "certs/signing_key.x509", f])
                entries.append(f"file /{dst} {f} 0400 0 0")
        if a.signed_dir:
            if a.signed_dir.joinpath("modules.load").read_text().split() != ordered:
                raise ValueError("guest insertion order differs from the EROFS boot load list")
            if set(ordered) != {normalize(k.stem) for k in a.signed_dir.glob("*.ko")}:
                raise ValueError("guest inventory differs from the EROFS module set")
            options = a.signed_dir / "modules.options"
            expected = ["options", "machine_dlkm", "myron_tfa_links=1"] if "machine_dlkm" in ordered else []
            if (options.read_text().split() if options.exists() else []) != expected:
                raise ValueError("module options differ from the active hardware profile")
        listing = t / "order"
        listing.write_text("".join(n+".ko\n" for n in ordered))
        entries.append(f"file /modules.order {listing} 0400 0 0")
        spec = t / "spec"
        spec.write_text("\n".join(entries)+"\n")
        cpio = t / "initramfs.gz"
        archive = subprocess.check_output([a.out / "usr/gen_init_cpio", spec])
        cpio.write_bytes(gzip.compress(archive, compresslevel=1))
        guest_ram = "768"  # Includes the display CMA fixture at 0x58000000.
        command = ["qemu-system-aarch64", "-M", "virt,gic-version=3", "-cpu", "max", "-m", guest_ram, "-smp", "2",
                   "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "stdio", "-no-reboot",
                   "-kernel", a.image or a.out / "arch/arm64/boot/Image", "-initrd", cpio,
                   "-append", "console=ttyAMA0 earlycon=pl011,0x9000000 rdinit=/init module.sig_enforce=1 printk.devkmsg=on panic=-1 nokaslr"]
        pci_device = ["-device", "pcie-root-port,id=testport,bus=pcie.0,slot=1"] if check_pcie else []
        command += pci_device
        if a.fixtures or a.candidate_graph:
            run(["qemu-system-aarch64","-M",f"virt,gic-version=3,dumpdtb={t / 'base.dtb'}","-cpu","max",
                 "-m",guest_ram,"-smp","2","-nodefaults","-display","none", *pci_device])
            overlay = (Path(__file__).with_name("fixtures") / "touch.dtso").read_text()
            if a.fp_probe:
                overlay += "\n" + fp_overlay(nodes((t / "base.dtb").read_bytes()))
            (t / "test.dtso").write_text(overlay.replace('"qcom,canoe"', f'"qcom,{a.fixture_soc}"'))
            run(["dtc","-q","-@","-I","dts","-O","dtb","-o",t / "test.dtbo",t / "test.dtso"])
            run(["fdtoverlay","-i",t / "base.dtb","-o",t / "test.dtb",t / "test.dtbo"])
            command += ["-dtb", t / "test.dtb"]
        with a.log.open("wb") as log:
            run(command, stdout=log, stderr=subprocess.STDOUT, timeout=150)
        output = a.log.read_text(errors="replace")
        loaded = re.findall(r"PASS module ([\w-]+)\.ko", output)
        failure = re.search(r"MYRON_TEST_FAILED[^\r\n]*", output)
        if failure:
            raise RuntimeError(f"{failure[0]}; inspect {a.log}")
        if loaded != ordered or "MYRON_618_OFFLINE_PASS" not in output:
            raise RuntimeError(f"incomplete guest boot ({len(loaded)}/{len(ordered)} modules); inspect {a.log}")
        if a.fp_probe:
            if "MYRON_FP_PROBE_REOPEN_OK" not in output:
                raise RuntimeError(f"missing fingerprint device or session test; inspect {a.log}")
            print("PASS mi_fp PL061 probe, 3 devices, vendor ABI, netlink, HAL and IPC reopen", a.fixture_soc)
        if re.search(r"BUG:|Oops:|Kernel panic|WARNING: CPU:", output):
            raise RuntimeError("guest kernel reported a fault or warning")
        btf_errors = re.findall(r"BPF:[^\r\n]*Invalid name_offset", output)
        if btf_errors and not a.allow_mixed_btf:
            raise RuntimeError("module BTF disagrees with the kernel base BTF; rebuild the entire module set")
        if btf_errors:
            print(f"NOT RELEASE-READY: {len(btf_errors)} BTF mismatch diagnostics from the mixed candidate; rebuild all final modules")
        if board_option and "MYRON_VM_PCIE_BOOT_OPTION " + option not in output:
            raise RuntimeError("guest did not apply the board's PCIe module option")
        if check_ipa_dump:
            if "MYRON_VM_IPA_DUMP_OK" not in output:
                raise RuntimeError("missing post-firmware IPA dump setup with no IPC logger")
            print("PASS compiled IPA post-firmware dump setup and extraction with a missing IPC logger")
        if check_pcie:
            if "MYRON_VM_PCIE_CLIENT_OK" not in output:
                raise RuntimeError("missing PCIe supplier and generic Root Port checks")
            if "MYRON_VM_ICC_OK" not in output:
                raise RuntimeError("missing compiled Canoe ICC path checks")
            print("PASS Canoe ICC routing, PCIe client deferral and unrelated Root Port")
        if a.fixtures and check_camera_routes:
            paths = re.findall(r"MYRON_VM_CAM_IFE (\d+) mask=(0x[0-9a-f]+|0)\b", output)
            if len(paths) != 3 or {i for i, _ in paths} != {"0", "1", "2"}:
                raise RuntimeError("camera interconnect fixture returned incomplete results")
            missing = [i for i, mask in paths if int(mask, 0) != 0xf]
            if missing:
                raise RuntimeError("missing camera-to-DDR paths for IFE " + ", ".join(missing))
            print("PASS 12 isolated camera-to-DDR routes and 18 BCM vote groups")
        if "msm_geni_serial" in ordered:
            uart = a.signed_dir / "msm_geni_serial.ko" if a.signed_dir else objects["msm_geni_serial"]
            if "MYRON_HSUART_DRIVER_OK" not in output or "Cqcom,msm-geni-serial-hs" not in value(uart, "alias"):
                raise RuntimeError("missing GENI high-speed UART driver or board alias")
        if "synx_driver" in ordered:
            if "MYRON_FENCE_DRIVERS_OK" not in output:
                raise RuntimeError("hardware fence or IPCLite SYNX supplier gating failed")
            print("PASS SOCCP and SYNX platform registration, with character device withheld on a board without IPCLite")
        if "cambistmclkcc_canoe" in ordered:
            mclk = a.signed_dir / "cambistmclkcc_canoe.ko" if a.signed_dir else objects["cambistmclkcc_canoe"]
            if "MYRON_SENSOR_MCLK_DRIVER_OK" not in output or "Cqcom,canoe-cambistmclkcc" not in value(mclk, "alias"):
                raise RuntimeError("missing Canoe sensor clock platform driver or alias")
            print("PASS Canoe camera sensor clock platform driver registration and board alias")
        if "camera" in ordered:
            if "MYRON_CAMERA_DRIVERS_OK" not in output:
                raise RuntimeError("CAMCC, MMRM, trusted camera sender or request manager missing")
            print("PASS CAMCC, MMRM, trusted camera sender and request manager driver registration")
            if a.fixtures:
                if any("MYRON_CAM_HEAP_UAPI_OK /testdev/dma_heap/qcom," + heap not in output
                       for heap in ("system", "display")):
                    raise RuntimeError("missing secure heap userspace regression")
                print("PASS gralloc allocation/mmap, VM fd validation, ownership and failed loan isolation")
        if "msm_eva" in ordered:
            if "MYRON_EVA_DRIVER_OK" not in output or "MYRON_EVACC_DRIVER_OK" not in output:
                raise RuntimeError("EVA/EVACC platform registration or unbind lifetime gate missing")
            print("PASS signed EVA module load, platform registration and unbind lifetime gate")
        if "msm_video" in ordered:
            if "MYRON_VIDC_DRIVERS_OK" not in output:
                raise RuntimeError("VIDC/VIDEOCC platform registration missing")
            print("PASS signed VIDC and VIDEOCC platform registration")
        if a.fixtures and "bt_fm_swr" in ordered:
            if "MYRON_VM_WCN_CARD_OK" not in output:
                raise RuntimeError("WCN SoundWire codec and ASoC card did not bind twice")
            print("PASS WCN SoundWire probe, four ASoC DAIs, synthetic card, removal and rebind")
        if "btpower" in ordered:
            driver = a.signed_dir / "btpower.ko" if a.signed_dir else objects["btpower"]
            if "MYRON_BTPOWER_DRIVER_OK" not in output or "Cqcom,wcn786x" not in value(driver, "alias"):
                raise RuntimeError("WCN786x power driver registration, char device or board alias missing")
            print("PASS Bluetooth power platform driver and character device registration")
        if "qca_cld3_peach_v2" in ordered and "MYRON_PEACH_NO_ENDPOINT_OK" not in output:
            raise RuntimeError("missing no-endpoint control")
        if "qca_cld3_peach_v2" in ordered:
            if "MYRON_PEACH_IPCR_DRIVER_OK" not in output:
                raise RuntimeError("Peach IPCR transport driver did not register on the MHI bus")
            transport = a.signed_dir / "qrtr_mhi.ko" if a.signed_dir else objects["qrtr_mhi"]
            if "mhi:IPCR" not in value(transport, "alias").splitlines():
                raise RuntimeError("Peach IPCR channel has no matching QRTR module alias")
            print("PASS registered MHI driver and module alias for the Peach IPCR firmware channel")
        if a.fixtures:
            if "MYRON29_MOCK_GAUGE_OK" not in output or "MYRON27_VM_EVDEV_OK" not in output:
                raise RuntimeError("missing fixture confirmation")
            print("PASS virtual SPI touch input and I2C fuel gauge with loss and recovery")
        print(f"PASS QEMU virt: signed module insertion for {len(loaded)} modules, unsigned negative control, QRTR and Android shared memory")
        if a.candidate_graph:
            print("PASS offline candidate load/registration only; release images and physical peripherals are unqualified")
if __name__ == "__main__":
    main()
