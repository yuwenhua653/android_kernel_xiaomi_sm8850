#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Check built-in Myron UFS WLUN registration on QEMU virt before userspace.
This tests initcall dispatch, not physical UFS probing or a real disk.
"""
import argparse
import os
from pathlib import Path
import re
import select
import subprocess
import time

OLD = "ufshcd_core_init"
ENTRY = "myron_ufshcd_core_init"
MARK = "myron: UFS device WLUN driver registered"
LATE = "entering initcall level: late"
PREFIX = re.compile(r"^(?:\[[^\]]+\]\s*)+")
SYMBOL = ENTRY + r"(?:\+0x[0-9a-f]+/0x[0-9a-f]+)?"


def check(log, os4):
    lines = [PREFIX.sub("", line.strip()) for line in log.splitlines()]
    if lines.count("blacklisting initcall " + OLD) != int(os4):
        raise ValueError("unexpected blacklist parsing, check the effective command line")
    if any(re.match(r"BUG:|Oops:|Kernel panic|WARNING: CPU:", s) for s in lines):
        raise ValueError("kernel fault or warning during initcalls")
    events = []
    for s in lines:
        if s in ("entering initcall level: device", LATE, MARK):
            events.append(s)
        elif re.fullmatch(r"calling\s+" + SYMBOL + r" @ \d+", s):
            events.append("start")
        elif re.fullmatch(r"initcall " + SYMBOL + r" returned 0 after \d+ usecs", s):
            events.append("success")
        elif (s.startswith(("calling ", "initcall ")) and OLD in s) or "WLUN driver registration failed" in s:
            raise ValueError("unexpected UFS event: " + s)
    if events != ["entering initcall level: device", "start", MARK, "success", LATE]:
        raise ValueError(f"expected one successful device-level WLUN registration, observed {events}")


def boot(args, image, os4):
    cmdline = "console=ttyAMA0 earlycon=pl011,0x9000000 nokaslr initcall_debug=1 panic=-1"
    if os4:
        cmdline += " initcall_blacklist=" + OLD
    cmd = ["qemu-system-aarch64", "-M", "virt,gic-version=3", "-cpu", "max",
           "-m", "768", "-smp", "2", "-nodefaults", "-display", "none",
           "-monitor", "none", "-serial", "stdio", "-no-reboot",
           "-kernel", str(image), "-append", cmdline]
    if args.qemu_data:
        cmd += ["-L", str(args.qemu_data)]
    buf = bytearray()
    deadline = time.monotonic() + args.timeout
    with subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as vm:
        try:
            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not select.select([vm.stdout], [], [], remaining)[0]:
                    raise TimeoutError(f"late initcall level not reached in {args.timeout}s")
                chunk = os.read(vm.stdout.fileno(), 16384)
                if not chunk:
                    raise ValueError("QEMU exited early: " + buf[-512:].decode(errors="replace"))
                buf.extend(chunk)
                if len(buf) > 4 * 1024 * 1024:
                    raise ValueError("unexpectedly large serial trace")
                if LATE.encode() in buf[-len(chunk)-len(LATE):]:
                    break
        finally:
            vm.kill()
    trace = buf[:buf.index(LATE.encode()) + len(LATE)].decode(errors="replace")
    check(trace, os4)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--image", type=Path, help="raw ARM64 Image")
    group.add_argument("--build-dir", type=Path, help="kernel output or exported build directory")
    parser.add_argument("--qemu-data", type=Path, help="optional QEMU firmware directory")
    parser.add_argument("--timeout", type=int, default=90, help="seconds per boot")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    image = args.image
    if args.build_dir:
        choices = [args.build_dir / p for p in ("arch/arm64/boot/Image", "Image")]
        found = [p for p in choices if p.is_file()]
        if len(found) != 1:
            parser.error("expected one Image in build directory, use --image to disambiguate")
        image = found[0]
    if not image.is_file():
        parser.error("kernel Image not found")
    failed = False
    for os4, label in ((False, "control"), (True, "OS4")):
        try:
            boot(args, image, os4)
        except (OSError, ValueError) as error:
            print(f"FAIL {label}: {error}", flush=True)
            failed = True
        else:
            print(f"PASS {label}: {ENTRY} registered WLUN exactly once at device init", flush=True)
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
