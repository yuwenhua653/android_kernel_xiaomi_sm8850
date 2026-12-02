#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Read myron slot images or collect UFS evidence over an existing ADB connection."""
import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import zipfile

from evidence import EARLY, UUID, analyze, excerpt
from prepare import PARTS, sha
from ramdisk import need


class Device:
    def __init__(self, adb, serial):
        self.cmd = [adb]
        lines = self.call(["devices"]).decode().splitlines()
        devices = [s.split()[0] for s in lines if len(s.split()) == 2 and s.split()[1] == "device"]
        need(serial in devices if serial else len(devices) == 1,
             "select one connected, authorized myron with --serial")
        self.cmd += ["-s", serial or devices[0]]
        self.root = ""
        products = [self.shell("getprop " + prop).strip() for prop in
                    ("ro.product.device", "ro.build.product", "ro.product.vendor.device")]
        need("myron" in products and not ({"nezha", "annibale"} & set(products)),
             f"device does not identify as myron: {products}")

    def call(self, args, timeout=35):
        p = subprocess.run([*self.cmd, *args], capture_output=True, timeout=timeout)
        if p.returncode:
            raise ValueError(p.stderr.decode(errors="replace").strip() or f"ADB command failed ({p.returncode})")
        return p.stdout

    def shell(self, cmd, timeout=35):
        return self.call(["shell", "-T", cmd], timeout).decode(errors="replace").strip()

    def privilege(self):
        if self.shell("id -u") == "0":
            return True
        try:
            if self.shell("su -c 'id -u'", 25) == "0":
                self.root = "su"
                return True
        except (ValueError, subprocess.TimeoutExpired):
            pass
        return False

    def as_root(self, cmd):
        return ("su -c " + shlex.quote(cmd)) if self.root else cmd

    def metadata(self):
        props = ("ro.product.device", "ro.boot.slot_suffix", "ro.build.fingerprint",
                 "ro.bootmode", "ro.boot.bootreason", "ro.boot.verifiedbootstate",
                 "ro.boot.vbmeta.device_state")
        meta = {k: self.shell("getprop " + k) for k in props}
        meta["release"] = self.shell("uname -r")
        meta["boot_id"] = self.shell("cat /proc/sys/kernel/random/boot_id")
        return meta


def compare(images, candidate):
    report = json.loads((candidate/"build.json").read_text())
    mismatched = []
    for part in PARTS:
        name = part + ".img"
        need(sha(candidate/name) == report["image_sha256"][part], f"damaged candidate: {name}")
        matched = sha(images/name) == report["original_sha256"][part]
        print(f"{name:16} " + ("MATCH" if matched else "DIFFERENT"))
        if not matched:
            mismatched.append(name)
    return not mismatched


def snapshot(d, a):
    need(d.privilege(), "root access is required to read the four slot partitions")
    meta = d.metadata()
    suffix = meta["ro.boot.slot_suffix"]
    need(suffix in ("_a", "_b"), "could not identify the running A/B slot")
    need(re.fullmatch(UUID, meta["boot_id"]), "could not identify the running boot")
    out = a.out.resolve()
    need(not out.exists(), "snapshot destination already exists")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".myron-snapshot-", dir=out.parent) as tmp:
        dest = Path(tmp)/"images"
        dest.mkdir(mode=0o700)
        hashes = {}
        for part, size in PARTS.items():
            name = part + suffix
            paths = [f"/dev/block/by-name/{name}", f"/dev/block/bootdevice/by-name/{name}"]
            cmd = f"for p in {' '.join(paths)}; do if [ -b \"$p\" ]; then echo \"$p\"; break; fi; done"
            block = d.shell(d.as_root(cmd))
            need(block in paths and d.shell(d.as_root("blockdev --getsize64 " + block)) == str(size),
                 f"{name}: missing partition or unexpected size")
            image = dest/(part+".img")
            print(f"Reading {name} ({size >> 20} MiB)", flush=True)
            with image.open("xb") as f:
                read = d.as_root(f"dd if={block} bs=1048576 2>/dev/null")
                proc = subprocess.run([*d.cmd, "exec-out", read], stdout=f, stderr=subprocess.PIPE, timeout=240)
            need(proc.returncode == 0 and image.stat().st_size == size, f"{name}: incomplete read")
            image.chmod(0o600)
            hashes[part] = sha(image)
            remote = d.shell(d.as_root("sha256sum " + block), 150).split()
            need(remote and remote[0] == hashes[part], f"{name}: readback checksum differs")
        need(d.shell("getprop ro.boot.slot_suffix") == suffix and
             d.shell("cat /proc/sys/kernel/random/boot_id") == meta["boot_id"], "device rebooted during snapshot")
        (dest/"inputs.json").write_text(json.dumps({**meta, "sha256": hashes}, indent=2) + "\n")
        dest.rename(out)
    print(f"Saved verified originals for slot {suffix[1:]} to {out}")
    if a.candidate:
        need(compare(out, a.candidate), "base differs; keep this snapshot and prepare images from it")


def collect(d, out):
    meta = d.metadata()
    meta["root_available"] = d.privilege()
    errors, sources = {}, {}
    try:
        names = d.shell(d.as_root("ls -1 /sys/fs/pstore")).splitlines()
    except ValueError as e:
        names = []
        errors["pstore"] = str(e)
    cmds = {"dmesg": "dmesg"}
    for name in names:
        if re.fullmatch(r"(?:console|pmsg|dmesg)-ramoops-[0-9]+", name):
            cmds[name] = "cat /sys/fs/pstore/" + name
    for name, cmd in cmds.items():
        try:
            raw = d.call(["shell", "-T", d.as_root(cmd)])
            sources[name] = excerpt(raw, pmsg=name.startswith("pmsg-"))
        except ValueError as e:
            errors[name] = str(e)
    if not (set(cmds) - {"dmesg"}):
        errors.setdefault("pstore", "no readable ramoops files listed")
    report = {"device": meta, "read_errors": errors, "boots": analyze(sources, meta["boot_id"]),
              "early_failures_without_boot_id": {n: EARLY.findall(t) for n, t in sources.items() if EARLY.search(t)}}
    # Publish only a complete archive and only create a previously unused filename.
    out = out.resolve()
    need(not out.exists(), "log destination already exists")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        z = Path(tmp)/"logs.zip"
        with zipfile.ZipFile(z, "w", compression=zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("report.json", json.dumps(report, indent=2) + "\n")
            for name, content in sources.items():
                archive.writestr(name + ".txt", content)
        os.link(z, out)
    for row in report["boots"]:
        print(row["boot_id"], row["status"], "(live)" if row["current_boot"] else "(previous boot)")
    if not report["boots"]:
        print("NO_PROBE_RECORDS")
    print(out)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="command", required=True)
    check = sub.add_parser("check", help="compare four local originals with a test image set")
    check.add_argument("--images", required=True, type=Path)
    check.add_argument("--candidate", required=True, type=Path)
    snap = sub.add_parser("snapshot", help="back up and hash four partitions of the running slot")
    snap.add_argument("--out", required=True, type=Path)
    snap.add_argument("--candidate", type=Path)
    log = sub.add_parser("collect", help="collect filtered kernel and ramoops records")
    log.add_argument("--out", required=True, type=Path)
    for s in (snap, log):
        s.add_argument("--adb", default="adb")
        s.add_argument("--serial")
    a = p.parse_args()
    if a.command == "check":
        need(compare(a.images, a.candidate), "base differs; prepare from the matching originals")
    else:
        device = Device(a.adb, a.serial)
        if a.command == "snapshot":
            snapshot(device, a)
        else:
            collect(device, a.out)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError, subprocess.TimeoutExpired) as e:
        sys.exit(f"device: {e}")
