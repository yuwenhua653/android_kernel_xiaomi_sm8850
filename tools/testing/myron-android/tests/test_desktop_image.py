#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the PID 1 desktop audio bind and the modules on a release EROFS."""
import argparse
import gzip
import graphlib
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

FIRST = """#!/bin/busybox sh
set -eu
/bin/busybox mount -t devtmpfs devtmpfs /dev
/bin/busybox mount -o ro,loop -t erofs /dlkm.img /vendor_dlkm
/bin/busybox mount -o ro,loop -t erofs /stock.img /vendor
/bin/busybox cmp /vendor/etc/audio/sku_canoe/audio_policy_configuration.xml /original.xml
exec /system/bin/init
"""

SECOND = """#!/bin/busybox sh
set -eu
/bin/busybox cmp /vendor/etc/sensors/hals.conf /sensors.conf
echo MYRON_STOCK_SENSORS_UNCHANGED
audio=/vendor/etc/audio/sku_canoe/audio_policy_configuration.xml
if [ -f /bluetooth ]; then
    if [ -f /fallback ]; then
        /bin/busybox grep -qx 'vendor.audio.hal.stubmode=1' /vendor_dlkm/etc/build.prop
        echo MYRON_BLUETOOTH_FALLBACK
    else
        /bin/busybox cmp /vendor_dlkm/etc/build.prop /vendor_dlkm/etc/myron_audio_services.prop
        /bin/busybox grep -qx 'vendor.audio.hal.stubmode=0' /vendor_dlkm/etc/build.prop
        /bin/busybox cmp /vendor/etc/vendor_audio_interfaces.xml /vendor_dlkm/etc/myron_audio_interfaces.xml
        /bin/busybox cmp /vendor/etc/audio/sku_canoe/audio_effects_config.xml /vendor/etc/audio/sku_canoe/audio_effects_config_stub.xml
        echo MYRON_BLUETOOTH_PROFILE_BOUND
    fi
fi
if [ -f /negative ]; then
    /bin/busybox cmp "$audio" /original.xml
    echo MYRON_ALTERED_POLICY_REJECTED
    /bin/busybox poweroff -f
    exit 1
fi
/bin/busybox cmp "$audio" /vendor_dlkm/etc/myron25_audio.xml
echo MYRON_DESKTOP_POLICY_BOUND
if [ -f /fallback ]; then
    /bin/busybox poweroff -f
    exit 1
fi
if [ -f /parallel ]; then
    exec /bin/busybox sh /parallel
fi
/bin/busybox ln -s /vendor_dlkm/lib/modules /modules
/bin/busybox sed 's/$/.ko/' /modules/modules.load > /modules.order
exec /vm-init
"""

AUDIO = Path("etc/audio/sku_canoe/audio_policy_configuration.xml")
SENSORS = Path("etc/sensors/hals.conf")
INTERFACES = Path("etc/vendor_audio_interfaces.xml")
EFFECTS = AUDIO.with_name("audio_effects_config.xml")
STUB_EFFECTS = AUDIO.with_name("audio_effects_config_stub.xml")
QEMU = ["qemu-system-aarch64", "-cpu", "max", "-m", "1024", "-smp", "2",
        "-nographic", "-nic", "none", "-no-reboot"]


def boot_kernel(path):
    boot = path.read_bytes()
    if boot[:8] != b"ANDROID!" or struct.unpack_from("<I", boot, 40)[0] != 4:
        raise ValueError("Expected an Android v4 boot image")
    size = struct.unpack_from("<I", boot, 8)[0]
    kernel = boot[4096:4096 + size]
    if len(kernel) != size or kernel[56:60] != b"ARM\x64":
        raise ValueError("Missing uncompressed arm64 Image")
    return kernel


def check_baseline(original_image, tree, tmp):
    baseline = tmp / "baseline"
    subprocess.run(["fsck.erofs", "--extract=" + str(baseline), original_image], check=True)

    def inventory(root):
        return {p.relative_to(root): (None if p.is_dir() else hashlib.sha256(p.read_bytes()).digest())
                for p in root.rglob("*")}

    before, after = inventory(baseline), inventory(tree)
    if before.keys() != after.keys():
        raise ValueError("Release paths differ from the specified startup baseline")
    changed = {path for path in before if before[path] != after[path]}
    if changed != {Path("etc/build.prop")}:
        raise ValueError(f"Unexpected changes from the specified startup baseline: {sorted(changed)}")
    print("PASS baseline paths and file contents match except the selected desktop build.prop")


def parallel_plan(modules, order, pcie_option):
    # Android probes independent modules concurrently. Exercise one valid ordering
    # with independent starts in groups of at most six. The physical probe order
    # also depends on the DT and supplier arrival and cannot be reproduced here.
    if any(not re.fullmatch(r"[A-Za-z0-9_]+", name) for name in order):
        raise ValueError("Invalid module name in release image")
    graph = {}
    for line in (modules / "modules.dep").read_text().splitlines():
        module, sep, dependencies = line.partition(":")
        name = Path(module).stem
        if not sep or name in graph:
            raise ValueError("Malformed modules.dep")
        graph[name] = {Path(path).stem for path in dependencies.split()}
    if set(order) != set(graph) or any(deps - set(order) for deps in graph.values()):
        raise ValueError("Incomplete hard dependencies")
    for line in (modules / "modules.softdep").read_text().splitlines():
        parts = line.split("#", 1)[0].split()
        if not parts:
            continue
        if len(parts) < 4 or parts[0] != "softdep" or parts[1] not in graph:
            raise ValueError("Unexpected soft dependency")
        target = parts[1]
        direction = None
        for part in parts[2:]:
            if part in ("pre:", "post:"):
                direction = part
                continue
            if direction is None:
                raise ValueError("Malformed soft dependency")
            dep = part.replace("-", "_")
            if dep in graph:  # Built-ins and optional drivers can be absent from this image.
                if direction == "pre:":
                    graph[target].add(dep)
                else:
                    graph[dep].add(target)
    sort = graphlib.TopologicalSorter(graph)
    sort.prepare()
    lines = ["set -eu", "/bin/busybox mount -t sysfs sysfs /sys"]
    options = {"pci_msm_drv": pcie_option, "machine_dlkm": "myron_tfa_links=1",
               "myron_mca_readonly": "enable_readonly=1 enable_power_supply=1"}
    while sort.is_active():
        ready = sorted(sort.get_ready(), key=order.index)
        for i in range(0, len(ready), 6):
            chunk = ready[i:i + 6]
            lines.append("pids=''")
            for name in chunk:
                opt = options.get(name, "")
                lines += [f"/bin/busybox insmod /vendor_dlkm/lib/modules/{name}.ko {opt} &",
                          'pids="$pids $!"']
            lines.append('for pid in $pids; do wait "$pid" || exit 1; done')
        sort.done(*ready)
    for name in order:
        lines.append(f'[ "$(/bin/busybox cat /sys/module/{name}/initstate)" = live ]')
    lines += [f"echo MYRON_CONCURRENT_MODULES_LIVE_{len(order)}",
              "/bin/busybox poweroff -f", "exit 1"]
    return "\n".join(lines) + "\n"


def build_ramdisk(args, tmp, mode):
    altered = mode == "altered-vendor"
    vendor = tmp / "vendor"
    target = vendor / AUDIO
    target.write_bytes(args.stock_audio.read_bytes() + (b"\n" if altered else b""))
    if args.bluetooth_interfaces:
        for src, dest, change in ((args.bluetooth_interfaces, INTERFACES, "altered-interfaces"),
                                  (args.original_effects, EFFECTS, "altered-effects"),
                                  (args.stub_effects, STUB_EFFECTS, "altered-stub-effects")):
            (vendor / dest).write_bytes(src.read_bytes() + (b"\n" if mode == change else b""))
        shadow = vendor / AUDIO.with_name(INTERFACES.name)
        if mode == "shadowed-interfaces":
            shutil.copyfile(args.bluetooth_interfaces, shadow)
        else:
            shadow.unlink(missing_ok=True)
    subprocess.run(["mkfs.erofs", "--all-root", str(tmp / "stock.img"), str(vendor)],
                   check=True, stdout=subprocess.DEVNULL)
    lines = ["dir /" + name + " 0755 0 0" for name in
             ("dev", "sys", "bin", "system", "system/bin", "vendor", "vendor_dlkm")]
    lines.extend(["nod /dev/console 0600 0 0 c 5 1", "nod /dev/ttyAMA0 0600 0 0 c 204 64"])
    for dest, src in [("/init", tmp / "first"), ("/system/bin/init", tmp / "second"),
                      ("/bin/busybox", args.busybox), ("/vm-init", args.vm_init),
                      ("/dlkm.img", args.vendor_dlkm), ("/stock.img", tmp / "stock.img"),
                      ("/original.xml", target), ("/sensors.conf", args.stock_sensors),
                      ("/pcie.options", tmp / "pcie.options"), ("/unsigned.ko", tmp / "unsigned.ko")]:
        # gen_init_cpio takes whitespace-delimited paths. Use unambiguous local names.
        alias = tmp / ("file-" + dest.strip("/").replace("/", "-"))
        if not alias.is_symlink():
            alias.symlink_to(src.resolve())
        lines.append(f"file {dest} {alias.name} 0755 0 0")
    if altered:
        lines.append("file /negative first 0444 0 0")
    elif mode == "concurrent":
        lines.append("file /parallel parallel.sh 0444 0 0")
    if args.bluetooth_interfaces:
        lines.append("file /bluetooth first 0444 0 0")
        if mode not in ("desktop", "concurrent"):
            lines.append("file /fallback first 0444 0 0")
    (tmp / "manifest").write_text("\n".join(lines) + "\n")
    raw = subprocess.check_output([args.cpio_generator.resolve(), "manifest"], cwd=tmp)
    (tmp / "initramfs.gz").write_bytes(gzip.compress(raw, compresslevel=1, mtime=0))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("boot", "vendor-dlkm", "stock-audio", "stock-sensors", "busybox",
                 "vm-init", "cpio-generator", "log-dir"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--pcie-option", required=True)
    parser.add_argument("--baseline-vendor-dlkm", type=Path,
                        help="Check that the image changes only etc/build.prop from this baseline")
    for name in ("bluetooth-interfaces", "original-effects", "stub-effects"):
        parser.add_argument("--" + name, type=Path)
    args = parser.parse_args()
    bt_inputs = (args.bluetooth_interfaces, args.original_effects, args.stub_effects)
    if any(bt_inputs) and not all(bt_inputs):
        parser.error("Bluetooth testing requires the original interface list and both effects files")
    args.log_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        kernel = boot_kernel(args.boot)
        (tmp / "Image").write_bytes(kernel)
        tree = tmp / "dlkm"
        subprocess.run(["fsck.erofs", "--extract=" + str(tree), args.vendor_dlkm], check=True)
        if args.baseline_vendor_dlkm:
            check_baseline(args.baseline_vendor_dlkm, tree, tmp)
        checked = [args.stock_audio, args.stock_sensors, tree / "etc/build.prop",
                   tree / "etc/myron25_audio.xml"]
        if args.bluetooth_interfaces:
            checked.extend((*bt_inputs, tree / "etc/myron_audio_services.prop",
                            tree / "etc/myron_audio_interfaces.xml"))
        for path in checked:
            if hashlib.sha256(path.read_bytes()).hexdigest().encode() not in kernel:
                raise ValueError("Input hash not recognized by kernel: " + str(path))
        if (tree / "etc/myron25_audio.xml").read_bytes() == args.stock_audio.read_bytes():
            raise ValueError("Test requires distinct vendor and desktop policies")
        modules = tree / "lib/modules"
        order = (modules / "modules.load").read_text().splitlines()
        if len(order) != len(set(order)) or set(order) != {m.stem for m in modules.glob("*.ko")}:
            raise ValueError("Module inventory differs from load list")
        if (modules / "modules.options").read_text().strip() != "options machine_dlkm myron_tfa_links=1":
            raise ValueError("vm-init needs the machine driver's TFA option")
        if not re.fullmatch(r"pcie_sm_regs=0x[\da-fA-F]+(,0x[\da-fA-F]+){4}", args.pcie_option):
            raise ValueError("Invalid board PCIe option")
        (tmp / "parallel.sh").write_text(parallel_plan(modules, order, args.pcie_option))
        (tmp / "pcie.options").write_text(args.pcie_option)
        binary = (modules / "socinfo.ko").read_bytes()
        trailer = b"~Module signature appended~\n"
        if not binary.endswith(trailer):
            raise ValueError("socinfo.ko has no signature")
        # Remove the detached signature and its descriptor only for the negative control.
        size, = struct.unpack(">I", binary[-len(trailer)-4:-len(trailer)])
        (tmp / "unsigned.ko").write_bytes(binary[:-(len(trailer) + 12 + size)])
        (tmp / "first").write_text(FIRST)
        (tmp / "second").write_text(SECOND)
        for src, dest in ((args.stock_audio, AUDIO), (args.stock_sensors, SENSORS)):
            target = tmp / "vendor" / dest
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src, target)
            target.chmod(0o644)
        dtb = tmp / "virt.dtb"
        base = tmp / "base.dtb"
        overlay = tmp / "test.dtbo"
        fixture = Path(__file__).parent / "fixtures/touch.dtso"
        subprocess.run([*QEMU, "-M", f"virt,gic-version=3,dumpdtb={base}"], check=True)
        subprocess.run(["dtc", "-q", "-@", "-I", "dts", "-O", "dtb",
                        "-o", overlay, fixture], check=True)
        subprocess.run(["fdtoverlay", "-i", base, "-o", dtb, overlay], check=True)
        modes = ["desktop", "concurrent", "altered-vendor"]
        if args.bluetooth_interfaces:
            modes.extend(("altered-interfaces", "shadowed-interfaces", "altered-effects", "altered-stub-effects"))
        for mode in modes:
            build_ramdisk(args, tmp, mode)
            log = args.log_dir / f"{mode}.log"
            with log.open("wb") as f:
                subprocess.run([*QEMU, "-M", "virt,gic-version=3", "-dtb", dtb,
                                "-kernel", tmp / "Image", "-initrd", tmp / "initramfs.gz",
                                "-append", "console=ttyAMA0 earlycon=pl011,0x9000000 "
                                "rdinit=/init module.sig_enforce=1 printk.devkmsg=on panic=-1 nokaslr"],
                               stdout=f, stderr=subprocess.STDOUT, timeout=150, check=True)
            text = log.read_text(errors="replace")
            if re.search(r"MYRON_TEST_FAILED|BUG:|Oops:|Kernel panic|WARNING: CPU:", text):
                raise ValueError(f"Guest failure in {log}")
            expected = ["MYRON_STOCK_SENSORS_UNCHANGED"]
            if args.bluetooth_interfaces:
                fallback = mode not in ("desktop", "concurrent")
                audio_rc = -74 if mode == "altered-vendor" else 0
                bt_rc = (-17 if mode == "shadowed-interfaces" else -74) if fallback else 0
                expected.extend([f"desktop policy={audio_rc} Bluetooth interface profile={bt_rc}",
                                 "MYRON_BLUETOOTH_FALLBACK" if fallback else "MYRON_BLUETOOTH_PROFILE_BOUND"])
            else:
                expected.append("desktop audio policy bind=" + ("-74" if mode == "altered-vendor" else "0"))
            if mode == "altered-vendor":
                expected.append("MYRON_ALTERED_POLICY_REJECTED")
            elif mode == "concurrent":
                expected += ["MYRON_DESKTOP_POLICY_BOUND",
                             f"MYRON_CONCURRENT_MODULES_LIVE_{len(order)}"]
            elif mode != "desktop":
                expected.append("MYRON_DESKTOP_POLICY_BOUND")
            else:
                expected += ["MYRON_DESKTOP_POLICY_BOUND",
                             "PASS unsigned module rejected", "MYRON_618_OFFLINE_PASS",
                             "MYRON_VM_PCIE_BOOT_OPTION " + args.pcie_option]
                if re.findall(r"PASS module ([\w-]+)\.ko", text) != order:
                    raise ValueError(f"Module order differs from mounted image in {log}")
            for marker in expected:
                if marker not in text:
                    raise ValueError(f"Missing {marker} in {log}")
            if mode == "altered-vendor":
                print("PASS changed original audio XML rejected at PID 1 exec, sensors unchanged")
            elif mode == "concurrent":
                print(f"PASS {len(order)} signed modules live after concurrent, dependency-ordered insertion")
            elif mode != "desktop":
                print(f"PASS {mode}: original stub service selection and desktop policy retained")
            else:
                print("PASS desktop policy bound at PID 1 exec, original sensors unchanged")
                print(f"PASS {len(order)} signed modules inserted from mounted release EROFS in order")


if __name__ == "__main__":
    main()
