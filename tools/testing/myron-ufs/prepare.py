#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Repack one matching myron Evolution X image set with the recovery UFS probe."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

from ramdisk import need, pack, rewrite, unpack

# Image lengths in the November 8 reference build. Slot devices may be larger.
PARTS = {"boot": 96 << 20, "vendor_boot": 96 << 20, "dtbo": 22 << 20, "recovery": 100 << 20}
PAYLOAD = ("Image", "dtb.img", "dtbo.img", "myron-ufs-probe")
HERE = Path(__file__).resolve().parent


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def arm64_flags(path):
    with path.open("rb") as f:
        header = f.read(64)
    need(len(header) == 64 and header[56:60] == b"ARM\x64", "expected a raw arm64 Image")
    flags = struct.unpack_from("<Q", header, 24)[0]
    need(flags & 7 == 2, "expected a little-endian arm64 kernel with 4 KiB pages")
    return flags


def check_probe(data):
    need(data[:6] == b"\x7fELF\x02\x01" and len(data) >= 64 and
         struct.unpack_from("<HH", data, 16) in ((2, 183), (3, 183)), "probe is not an arm64 ELF executable")
    off = struct.unpack_from("<Q", data, 32)[0]
    width, count = struct.unpack_from("<HH", data, 54)
    need(off >= 64 and width == 56 and count and off + width*count <= len(data), "invalid ELF program headers")
    types = {struct.unpack_from("<I", data, off+i*width)[0] for i in range(count)}
    need(1 in types and 3 not in types, "early probe must be linked without an ELF interpreter")


def tool(path, *args):
    r = subprocess.run([sys.executable, str(path), *map(str, args)], capture_output=True)
    if r.returncode:
        raise ValueError(f"{path.name}: {r.stderr.decode(errors='replace') or r.stdout.decode(errors='replace')}")
    return r.stdout


def root_ids(blob):
    h = struct.unpack_from(">10I", blob)
    need(h[0] == 0xd00dfeed and 40 <= h[1] <= len(blob) and
         h[2] + h[9] <= h[1] and h[3] + h[8] <= h[1], "invalid FDT bounds")
    pos = h[2]
    need(blob[pos:pos+5] == b"\0\0\0\1\0", "missing FDT root")
    pos += 8
    ids = {}
    while pos + 4 <= h[2] + h[9]:
        token = struct.unpack_from(">I", blob, pos)[0]
        pos += 4
        if token == 4:
            continue
        if token != 3:
            break
        size, offset = struct.unpack_from(">II", blob, pos)
        pos += 8
        need(offset < h[8] and pos + size <= h[2] + h[9], "bad FDT property")
        start = h[3] + offset
        key = blob[start:blob.index(b"\0", start, h[3]+h[8])].decode()
        if key in ("model", "compatible", "qcom,msm-id", "qcom,board-id", "qcom,pmic-id", "xiaomi,miboard-id"):
            ids[key] = blob[pos:pos+size].hex()
        pos = (pos + size + 3) & ~3
    return h[1], ids


def base_ids(path):
    blob = path.read_bytes()
    result = []
    while blob:
        size, identity = root_ids(blob)
        need("qcom,msm-id" in identity and "qcom,board-id" in identity, "ambiguous DTB identity")
        result.append(identity)
        blob = blob[size:]
    need(len(result) == 8, "expected eight Canoe base DTBs")
    return result


def overlay_ids(path):
    blob = path.read_bytes()
    magic, size, header, entry, count, table, page, version = struct.unpack_from(">8I", blob)
    need(magic == 0xd7b7ab1e and header == 32 and entry == 32 and version == 0 and
         page == 4096 and 0 < count <= 128 and table + entry*count <= size <= len(blob), "invalid DTBO")
    result = []
    for i in range(count):
        length, off, *ids = struct.unpack_from(">8I", blob, table + entry*i)
        need(length and off >= table + count*entry and off + length <= size, "invalid DTBO payload")
        actual, board = root_ids(blob[off:off+length])
        need(actual == length, "DTBO payload size mismatch")
        need(b"Myron" in bytes.fromhex(board.get("model", "")) and
             board.get("xiaomi,miboard-id") == "0000000400000000", "expected the myron board overlay")
        result.append((ids, board))
    return result


def vendor_layout(path):
    with path.open("rb") as f:
        header = f.read(2128)
        need(header[:8] == b"VNDRBOOT" and struct.unpack_from("<I", header, 8)[0] == 4,
             "expected vendor_boot v4")
        pg = struct.unpack_from("<I", header, 12)[0]
        rsize = struct.unpack_from("<I", header, 24)[0]
        hsize, dsize = struct.unpack_from("<II", header, 2096)
        tsize, count, width, _ = struct.unpack_from("<4I", header, 2112)
        need(pg == 4096 and hsize == 2128 and count and width == 108 and tsize == width*count,
             "invalid vendor ramdisk table")
        align = lambda n: (n + pg - 1) // pg * pg
        f.seek(align(hsize) + align(rsize) + align(dsize))
        table = f.read(tsize)
    result = []
    cursor = 0
    for i in range(count):
        length, off, kind, name, *board_id = struct.unpack_from("<III32s16I", table, i*width)
        need(length and off == cursor and off + length <= rsize, "invalid vendor ramdisk fragment range")
        result.append((kind, name, board_id))
        cursor += length
    need(cursor == rsize, "incomplete vendor ramdisk table")
    return result


def avb_info(avb, path, part):
    length = path.stat().st_size
    with path.open("rb") as raw:
        need(length >= avb.AvbFooter.SIZE, f"{part}: too short for an AVB footer")
        raw.seek(-avb.AvbFooter.SIZE, os.SEEK_END)
        need(raw.read(4) == b"AVBf",
             f"{part}: no AVB footer at the end of the {length}-byte input; inspect the snapshot layout before repacking")
    image = avb.ImageHandler(str(path), read_only=True)
    try:
        foot, hdr, descs, size = avb.Avb()._parse_image(image)
        need(foot and size == length, f"{part}: invalid AVB image extent")
        hashes = [d for d in descs if isinstance(d, avb.AvbHashDescriptor)]
        props = [d for d in descs if isinstance(d, avb.AvbPropertyDescriptor)]
        need(len(hashes) == 1 and len(props)+1 == len(descs), f"{part}: unsupported AVB descriptors")
        d = hashes[0]
        need(d.partition_name == part and d.flags in (0, 1) and d.digest and d.image_size == foot.original_image_size,
             f"{part}: unsupported AVB hash or partition")
        aux = foot.vbmeta_offset + avb.AvbVBMetaHeader.SIZE + hdr.authentication_data_block_size
        image.seek(aux + hdr.public_key_offset)
        key = image.read(hdr.public_key_size)
        image.seek(aux + hdr.public_key_metadata_offset)
        keymeta = image.read(hdr.public_key_metadata_size)
        need(len({p.key for p in props}) == len(props), "duplicate AVB property")
        algorithm = avb.lookup_algorithm_by_type(hdr.algorithm_type)[0]
        return dict(partition_size=size, algorithm=algorithm, key=key, keymeta=keymeta, flags=hdr.flags,
                    rollback=hdr.rollback_index, location=hdr.rollback_index_location,
                    release=hdr.release_string, hash_algo=d.hash_algorithm, salt=d.salt.hex(),
                    hash_flags=d.flags, properties={p.key: bytes(p.value) for p in props})
    finally:
        image._image.close()


def unpack_args(mk, image, folder):
    raw = tool(mk / "unpack_bootimg.py", "--boot_img", image, "--out", folder, "--format=mkbootimg", "-0")
    need(raw.endswith(b"\0"), "truncated unpack_bootimg arguments")
    args = [os.fsdecode(x) for x in raw[:-1].split(b"\0")]
    need(args[args.index("--header_version")+1] == "4", "expected boot image header v4")
    need(not (folder/"boot_signature").exists(), "this boot image requires a separate GKI boot certificate")
    return args


def normalized(args, folder):
    prefix = str(folder) + os.sep
    return [a[len(prefix):] if a.startswith(prefix) else a for a in args]


def add_footer(avb_script, image, part, meta, key, work):
    args = ["add_hash_footer", "--image", image, "--partition_name", part, "--partition_size", meta["partition_size"],
            "--algorithm", meta["algorithm"], "--hash_algorithm", meta["hash_algo"], "--salt", meta["salt"],
            "--rollback_index", meta["rollback"], "--rollback_index_location", meta["location"],
            "--flags", meta["flags"], "--internal_release_string", meta["release"]]
    if meta["key"]:
        need(key and key.is_file(), f"{part} needs the AVB signing key for this build; use --avb-key")
        pub = work/(part+".pub")
        tool(avb_script, "extract_public_key", "--key", key, "--output", pub)
        need(pub.read_bytes() == meta["key"], f"{part}: supplied key differs from the original signer")
        args.extend(["--key", key])
    if meta["keymeta"]:
        f = work/(part+".keymeta")
        f.write_bytes(meta["keymeta"])
        args.extend(["--public_key_metadata", f])
    if meta["hash_flags"]:
        args.append("--do_not_use_ab")
    for n, (k, v) in enumerate(meta["properties"].items()):
        f = work/f"{part}.prop{n}"
        f.write_bytes(v)
        args.extend(["--prop_from_file", f"{k}:{f}"])
    tool(avb_script, *args)


def prepare(a):
    tools, payload, inputs, out = [p.resolve() for p in (a.tools, a.payload, a.images, a.out)]
    mk = tools/"mkbootimg"
    avb_script = tools/"avb/avbtool.py"
    sys.path.insert(0, str(avb_script.parent))
    import avbtool as avb
    manifest = json.loads((payload/"manifest.json").read_text())
    record = inputs/"inputs.json"
    snapshot = json.loads(record.read_text()) if record.is_file() else None
    for n in PAYLOAD:
        need(sha(payload/n) == manifest["sha256"][n], f"payload hash failed: {n}")
    need(not out.exists(), "output already exists; choose a new directory")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".myron-ufs-", dir=out.parent) as tmp:
        work = Path(tmp)
        dest = work/"images"
        dest.mkdir()
        meta, fingerprint, inputsums, stripped = {}, None, {}, {}
        for part in PARTS:
            image = inputs/(part+".img")
            inputsums[part] = sha(image)
            if snapshot is not None:
                need(snapshot["sha256"][part] == inputsums[part], f"{part}: snapshot SHA-256 differs")
                if "partition_bytes" in snapshot:
                    need(snapshot["partition_bytes"][part] == image.stat().st_size,
                         f"{part}: file length differs from the recorded device capacity")
            m = avb_info(avb, image, part)
            fp = m["properties"].get(f"com.android.build.{part}.fingerprint", b"").decode()
            product = fp.partition(":")[0].split("/")
            need(len(product) == 3 and product[-1] == "myron", f"{part}: requires an AVB fingerprint for myron")
            need(fingerprint is None or fp == fingerprint, "mixed build fingerprints in input images")
            fingerprint, meta[part] = fp, m
            tool(avb_script, "verify_image", "--image", image)
        probe = (payload/"myron-ufs-probe").read_bytes()
        check_probe(probe)

        for part in PARTS:
            original = inputs/(part+".img")
            built = dest/original.name
            if part == "dtbo":
                need(overlay_ids(original) == overlay_ids(payload/"dtbo.img"), "DTBO selection IDs differ")
                shutil.copyfile(payload/"dtbo.img", built)
            else:
                old, check = work/(part+"-input"), work/(part+"-check")
                args = unpack_args(mk, original, old)
                before = normalized(args, old)
                if part == "boot":
                    need((old/"kernel").stat().st_size and (old/"ramdisk").stat().st_size == 0,
                         "expected kernel-only boot image")
                    need(arm64_flags(old/"kernel") == arm64_flags(payload/"Image"), "arm64 boot flags differ")
                    shutil.copyfile(payload/"Image", old/"kernel")
                if part == "vendor_boot":
                    need(base_ids(old/"dtb") == base_ids(payload/"dtb.img"), "base DT hardware IDs or order differ")
                    need("myron" in args[args.index("--vendor_cmdline")+1] and
                         "EvolutionX-" in args[args.index("--vendor_cmdline")+1], "unknown vendor boot command line")
                    shutil.copyfile(payload/"dtb.img", old/"dtb")
                paths = [Path(args[i+1]) for i, arg in enumerate(args) if arg == "--vendor_ramdisk_fragment"]
                if part == "recovery":
                    need((old/"kernel").stat().st_size == 0, "expected kernel-less recovery")
                    paths = [old/"ramdisk"]
                if part == "vendor_boot":
                    need(len(paths) == len(vendor_layout(original)), "missing vendor ramdisk fragments")
                for f in paths:
                    fmt, raw = unpack(f, a.lz4)
                    updated, num = rewrite(raw, probe if part == "recovery" else None)
                    pack(f, fmt, updated, a.lz4)
                    stripped[f"{part}/{f.name}"] = num
                tool(mk/"mkbootimg.py", *args, "--vendor_boot" if part == "vendor_boot" else "--output", built)
                readback = unpack_args(mk, built, check)
                need(before == normalized(readback, check), f"{part}: header arguments changed")
                for f in old.iterdir():
                    if f.is_file():
                        need(sha(f) == sha(check/f.name), f"{part}: readback failed for {f.name}")
                if part == "vendor_boot":
                    need(vendor_layout(original) == vendor_layout(built), "vendor ramdisk metadata changed")
            add_footer(avb_script, built, part, meta[part], a.avb_key, work)
            need(avb_info(avb, built, part) == meta[part], f"{part}: AVB metadata changed")
            verify = ["verify_image", "--image", built]
            if meta[part]["key"]:
                verify += ["--key", a.avb_key]
            tool(avb_script, *verify)
        report = dict(fingerprint=fingerprint, release=manifest["release"], original_sha256=inputsums,
                      image_sha256={p: sha(dest/(p+".img")) for p in PARTS}, removed_modules=stripped,
                      parent_vbmeta_verified=False, phone_tested=False)
        (dest/"build.json").write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
        dest.rename(out)
    print(f"{fingerprint}\n{out}")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--images", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--avb-key", type=Path)
    p.add_argument("--payload", type=Path, default=HERE/"payload")
    p.add_argument("--tools", type=Path, default=HERE/"tools")
    p.add_argument("--lz4", type=Path)
    try:
        prepare(p.parse_args())
    except (OSError, ValueError, IndexError, KeyError, struct.error) as e:
        sys.exit(f"prepare: {e}")
