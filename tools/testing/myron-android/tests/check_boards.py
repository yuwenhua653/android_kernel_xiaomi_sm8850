#!/usr/bin/env python3
"""Merge all stock base DTBs and verify each against the known bootable set."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

def u32(data, offset, order=">"):
    return struct.unpack_from(order + "I", data, offset)[0]

def nodes(blob):
    cursor = u32(blob, 8)
    strings = u32(blob, 12)
    paths = []
    result = {}
    while True:
        token = u32(blob, cursor)
        cursor += 4
        if token == 1:
            end = blob.index(b"\0", cursor)
            paths.append(blob[cursor:end].decode())
            cursor = (end + 4) & ~3
            result["/".join(paths) or "/"] = {}
        elif token == 2:
            paths.pop()
        elif token == 3:
            length, name_off = struct.unpack_from(">II", blob, cursor)
            cursor += 8
            name = blob[strings + name_off:blob.index(b"\0", strings + name_off)].decode()
            result["/".join(paths) or "/"][name] = blob[cursor:cursor + length]
            cursor += (length + 3) & ~3
        elif token == 9:
            return result
        elif token != 4:
            raise ValueError(f"unknown FDT token {token}")

def strings(value):
    return [s.decode(errors="backslashreplace") for s in value.rstrip(b"\0").split(b"\0") if s]

def analyze(vendor_boot, dtbo, known, keep=None):
    assert vendor_boot[:8] == b"VNDRBOOT" and u32(vendor_boot, 8, "<") == 4
    page = u32(vendor_boot, 12, "<")
    pad = lambda n: ((n + page - 1) // page) * page
    start = pad(u32(vendor_boot, 2096, "<")) + pad(u32(vendor_boot, 24, "<"))
    bases = vendor_boot[start:start + u32(vendor_boot, 2100, "<")]
    assert u32(dtbo, 0) == 0xd7b7ab1e and u32(dtbo, 16) == 1
    length, offset = struct.unpack_from(">II", dtbo, u32(dtbo, 20))
    overlay = dtbo[offset:offset + length]
    result = []
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / "dtbo").write_bytes(overlay)
        while bases:
            assert len(bases) >= 40 and u32(bases, 0) == 0xd00dfeed
            size = u32(bases, 4)
            assert 40 <= size <= len(bases)
            (tmp / "base").write_bytes(bases[:size])
            bases = bases[size:]
            subprocess.run(["fdtoverlay", "-i", tmp / "base", "-o", tmp / "merged", tmp / "dtbo"], check=True)
            image = (tmp / "merged").read_bytes()
            if keep is not None:
                keep.mkdir(exist_ok=True, parents=True)
                (keep / f"{len(result)}.dtb").write_bytes(image)
            sha = hashlib.sha256(image).hexdigest()
            expected = known[len(result)]
            if sha != expected["merged_sha256"]:
                raise ValueError(f"base {len(result)} mismatch: {sha}")
            devices = {}
            for path, props in nodes(image).items():
                compat = strings(props.get("compatible", b""))
                if any(x in path for x in ("1c00000.pcie", "pcie@1c00000", "remoteproc-adsp@", "remoteproc-cdsp@", "remoteproc-modem@", "cnss", "rmtfs", "mca_business_battery", "bq27z561", "wcn786", "ipa@", "audio-ion", "audio_ion", "qcom,gpr", "pcie@")):
                    if compat:
                        devices[path] = {"compatible": compat, "status": strings(props.get("status", b"okay"))[0]}
                        for key in ("qcom,non-hyp-assign", "qcom,smmu-enabled", "mpm_wake_set_gpios"):
                            if key in props:
                                devices[path][key] = props[key].hex()
                        if "rmtfs" in path:
                            for key in ("reg", "reg-names", "qcom,client-id"):
                                if key in props:
                                    devices[path][key] = strings(props[key]) if key.endswith("names") else props[key].hex()
            result.append(dict(index=len(result), model=expected["model"], merged_sha256=sha, devices=devices))
    assert len(result) == len(known) == 8
    return result

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("vendor_boot", "dtbo", "known"):
        p.add_argument(name, type=Path)
    p.add_argument("--keep-merged", type=Path)
    a = p.parse_args()
    data = analyze(a.vendor_boot.read_bytes(), a.dtbo.read_bytes(), json.loads(a.known.read_text())["boards"], a.keep_merged)
    print(json.dumps(data, indent=2))
