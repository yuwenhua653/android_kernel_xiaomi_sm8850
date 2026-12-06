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

def run(args, **kw):
    return subprocess.run(args, check=True, **kw)

def value(ko, key):
    return subprocess.check_output(["modinfo", "-F", key, ko], text=True).strip()

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--ext", type=Path, required=True)
    p.add_argument("--log", type=Path, required=True)
    p.add_argument("--modules", type=Path, required=True)
    p.add_argument("--fixtures", type=Path, help="Directory containing the built fixture.ko and myron_bq_mock.ko")
    p.add_argument("--signed-dir", type=Path, help="Extracted lib/modules from the candidate EROFS image")
    p.add_argument("--image", type=Path, help="Kernel extracted from the candidate Android boot image")
    a = p.parse_args()
    normalize = lambda name: name.replace("-", "_")
    objects = {normalize(k.stem): k for directory in (a.out, a.ext) for k in directory.rglob("*.ko")}
    wanted = a.modules.read_text().split()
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
    with tempfile.TemporaryDirectory() as scratch:
        t = Path(scratch)
        init = t / "init"
        run(["clang", "--target=aarch64-linux-gnu", *(["-DMYRON_QEMU_FIXTURES"] if a.fixtures else []), "-Os", "-nostdlib", "-static", "-fno-builtin", "-fuse-ld=lld", "-Wl,-e,_start", Path(__file__).with_name("vm-init.c"), "-o", init])
        entries = [f"file /init {init} 0755 0 0", "dir /sys 0755 0 0", "dir /modules 0755 0 0", "dir /dev 0755 0 0",
                   "nod /dev/console 0600 0 0 c 5 1", "nod /dev/ttyAMA0 0600 0 0 c 204 64"]
        for name in ordered:
            f = t / (name + ".ko")
            shutil.copyfile(objects[name], f)
            run(["llvm-strip","--strip-debug",f])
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
            for src, dst in (("fixture.ko","fixture.ko"),("myron_bq_mock.ko","gauge-test.ko")):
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
            if a.signed_dir.joinpath("modules.options").read_text().split() != ["options", "machine_dlkm", "myron_tfa_links=1"]:
                raise ValueError("missing three-codec machine option")
        listing = t / "order"
        listing.write_text("".join(n+".ko\n" for n in ordered))
        entries.append(f"file /modules.order {listing} 0400 0 0")
        spec = t / "spec"
        spec.write_text("\n".join(entries)+"\n")
        cpio = t / "initramfs.gz"
        archive = subprocess.check_output([a.out / "usr/gen_init_cpio", spec])
        cpio.write_bytes(gzip.compress(archive, compresslevel=1))
        command = ["qemu-system-aarch64", "-M", "virt,gic-version=3", "-cpu", "max", "-m", "1408", "-smp", "2",
                   "-nodefaults", "-display", "none", "-monitor", "none", "-serial", "stdio", "-no-reboot",
                   "-kernel", a.image or a.out / "arch/arm64/boot/Image", "-initrd", cpio,
                   "-append", "console=ttyAMA0 earlycon=pl011,0x9000000 rdinit=/init module.sig_enforce=1 printk.devkmsg=on panic=-1 nokaslr"]
        if a.fixtures:
            run(["qemu-system-aarch64","-M",f"virt,gic-version=3,dumpdtb={t / 'base.dtb'}","-cpu","max",
                 "-m","1408","-smp","2","-nodefaults","-display","none"])
            run(["dtc","-q","-@","-I","dts","-O","dtb","-o",t / "test.dtbo",Path(__file__).with_name("fixtures") / "touch.dtso"])
            run(["fdtoverlay","-i",t / "base.dtb","-o",t / "test.dtb",t / "test.dtbo"])
            command += ["-dtb", t / "test.dtb"]
        with a.log.open("wb") as log:
            run(command, stdout=log, stderr=subprocess.STDOUT, timeout=150)
        output = a.log.read_text(errors="replace")
        loaded = re.findall(r"PASS module ([\w-]+)\.ko", output)
        if loaded != ordered or "MYRON_618_OFFLINE_PASS" not in output or "MYRON_TEST_FAILED" in output:
            raise RuntimeError(f"only {len(loaded)} of {len(ordered)} completed; inspect {a.log}")
        if re.search(r"BUG:|Oops:|Kernel panic|WARNING: CPU:", output):
            raise RuntimeError("guest kernel reported a fault or warning")
        if a.signed_dir and "MYRON_PEACH_NO_ENDPOINT_OK" not in output:
            raise RuntimeError("missing no-endpoint control")
        if a.fixtures:
            if "MYRON29_MOCK_GAUGE_OK" not in output or "MYRON27_VM_EVDEV_OK" not in output:
                raise RuntimeError("missing fixture confirmation")
            print("PASS virtual SPI touch input and I2C fuel gauge with loss and recovery")
        print(f"PASS QEMU virt: signed module insertion for {len(loaded)} modules, unsigned negative control, QRTR and Android shared memory")
if __name__ == "__main__":
    main()
