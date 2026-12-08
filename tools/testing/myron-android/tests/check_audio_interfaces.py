#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the configured registration entry points against a matching vendor lib64 tree."""
import argparse
from pathlib import Path
import subprocess
import xml.etree.ElementTree as ET


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("interfaces", type=Path)
    parser.add_argument("lib64", type=Path)
    parser.add_argument("--native", action="store_true",
                        help="Check the ROM's original registrations without requiring the desktop Bluetooth overlay")
    args = parser.parse_args()
    entries = ET.parse(args.interfaces).getroot().findall("library")
    filenames = [entry.attrib["libraryName"] for entry in entries]
    provider = "android.hardware.bluetooth.audio-impl-qti.so"
    module = "android.hardware.bluetooth.audio_sw.so"
    if not filenames or len(filenames) != len(set(filenames)):
        raise ValueError("Expected unique audio library registrations")
    if not args.native and (provider not in filenames or module not in filenames or
                            filenames.index(provider) >= filenames.index(module)):
        raise ValueError("Bluetooth provider must be registered before the audio module")
    for entry in entries:
        name, symbol = entry.attrib["libraryName"], entry.attrib["method"]
        if "/" in name or name.startswith("."):
            raise ValueError("Expected a vendor library basename")
        matches = list(args.lib64.rglob(name))
        if len(matches) != 1:
            raise ValueError(f"Expected one {name}, found {len(matches)}")
        path = matches[0]
        header = path.read_bytes()[:20]
        if header[:6] != b"\x7fELF\x02\x01" or header[16:20] != b"\x03\x00\xb7\x00":
            raise ValueError(f"{name}: expected an ARM64 shared library")
        lines = subprocess.check_output(["readelf", "--dyn-syms", "--wide", path], text=True)
        exported = set()
        for line in lines.splitlines():
            fields = line.split()
            if (len(fields) >= 8 and fields[3:6] == ["FUNC", "GLOBAL", "DEFAULT"]
                    and fields[6].isdigit()):
                exported.add(fields[7].split("@", 1)[0])
        if symbol not in exported:
            raise ValueError(f"{name}: missing dynamic function {symbol}")
        print(f"PASS {name}: {symbol}")


if __name__ == "__main__":
    main()
