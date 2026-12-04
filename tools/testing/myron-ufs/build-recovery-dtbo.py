#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Fold the USB2 recovery overlay into the phone-tested single-entry Android table."""
import argparse
from collections import defaultdict
from pathlib import Path
import struct
import subprocess
import tempfile


def run(*args):
    return subprocess.check_output([str(arg) for arg in args])


def props(blob, node):
    return run("fdtget", "-p", blob, node).decode().splitlines()


def children(blob, node):
    return run("fdtget", "-l", blob, node).decode().splitlines()


def value(blob, node, key):
    return bytearray(int(x, 16) for x in run("fdtget", "-tbx", blob, node, key).split())


def render(tree):
    body = []
    for key, val in tree.items():
        if isinstance(val, dict):
            body.append(f"{key} {{ {render(val)} }};")
        elif val is None:
            body.append(f"/delete-property/ {key};")
        else:
            body.append(f"{key} = [{val.hex(' ')}];" if val else f"{key};")
    return "\n".join(body)


def subtree(root, path):
    for part in path.strip("/").split("/"):
        root = root.setdefault(part, {})
    return root


def references(blob):
    node = "/__fixups__"
    keys = props(blob, node)
    args = [arg for key in keys for arg in (node, key)]
    lines = run("fdtget", "-ts", blob, *args).decode().splitlines()
    if len(keys) != len(lines):
        raise ValueError("invalid external fixup table")
    return {key: line.split() for key, line in zip(keys, lines)}


def fold(board, usb, dest):
    old = children(board, "/")
    first = 1 + max(int(n.split("@")[1]) for n in old if n.startswith("fragment@"))
    usb_fragments = [n for n in children(usb, "/") if n != "__fixups__"]
    if not usb_fragments or any(not n.startswith("fragment@") for n in usb_fragments):
        raise ValueError("expected fragments referencing existing providers only")
    usb_refs = references(usb)
    old_refs = references(board)
    local = set(props(board, "/__symbols__"))
    owners = {}
    for symbol in local.intersection(usb_refs):
        for ref in usb_refs[symbol]:
            path, key, off = ref.rsplit(":", 2)
            if key == "target" and off == "0" and path[1:] in usb_fragments:
                owners[path[1:]] = run("fdtget", "-ts", board, "/__symbols__", symbol).decode().strip()

    names = {}
    extra = {}
    replaced = set()

    def copy_node(path, destination, in_board):
        data = subtree(extra, destination)
        for key in props(usb, path):
            if key in ("phandle", "linux,phandle"):
                raise ValueError("overlay defines a new phandle")
            data[key] = value(usb, path, key)
            if in_board:
                replaced.add((destination, key))
        for n in children(usb, path):
            copy_node(path + "/" + n, destination + "/" + n, in_board)

    # Android libufdt resolves fragment targets against the original base's
    # phandle table. Edit nodes introduced by this board in their own fragment.
    for i, name in enumerate(usb_fragments, first):
        if name in owners:
            copy_node("/" + name + "/__overlay__", owners[name], True)
        else:
            names[name] = f"/fragment@{i}"
            copy_node("/" + name, names[name], False)

    # Replacing a property also replaces its relocations, including entries
    # expressed using another label for the same regulator.
    refs = {sym: [r for r in entries if tuple(r.rsplit(":", 2)[:2]) not in replaced]
            for sym, entries in old_refs.items()}
    for path, key in sorted(replaced):
        node = "/__local_fixups__" + path
        if run("fdtget", "-tx", "-d", "-", board, node, key).strip() != b"-":
            subtree(extra, node)[key] = None
    offsets = defaultdict(list)
    for symbol, entries in usb_refs.items():
        for entry in entries:
            path, key, position = entry.rsplit(":", 2)
            fragment, _, rest = path[1:].partition("/")
            if fragment in owners:
                if not rest and key == "target":
                    continue
                if rest.split("/")[0] != "__overlay__":
                    raise ValueError(f"unexpected board-local fixup: {entry}")
                path = owners[fragment] + rest[len("__overlay__"):]
            else:
                path = names[fragment] + ("/" + rest if rest else "")
            off = int(position)
            data = subtree(extra, path)[key]
            if off % 4 or data[off:off+4] != b"\xff" * 4:
                raise ValueError(f"invalid USB reference: {entry}")
            if symbol in local:
                provider = bytes(value(board, "/__symbols__", symbol)).rstrip(b"\0").decode()
                ph = value(board, provider, "phandle")
                if len(ph) != 4:
                    raise ValueError(f"invalid local phandle for {symbol}")
                data[off:off+4] = ph
                offsets[path, key].append(off)
            else:
                refs.setdefault(symbol, []).append(f"{path}:{key}:{off}")
    extra["__fixups__"] = {
        key: b"".join(entry.encode() + b"\0" for entry in entries) or None
        for key, entries in refs.items() if entries != old_refs.get(key)
    }
    for (path, key), items in offsets.items():
        subtree(extra, "/__local_fixups__" + path)[key] = struct.pack(f">{len(items)}I", *items)

    # A regular DTS assembly preserves all existing numeric phandles and fixups.
    source = run("dtc", "-qqq", "-I", "dtb", "-O", "dts", board)
    source += ("/ {\n" + render(extra) + "\n};\n").encode()
    subprocess.run(["dtc", "-qqq", "-I", "dts", "-O", "dtb", "-o", dest, "-"],
                   input=source, check=True)


def check_android_nodes(reference, android, index):
    paths = ["/soc/dwc3@a600000", "/soc/ufshc@1d84000", "/chosen/framebuffer@fc800000"]
    for label in ("usb0", "eusb2_phy0", "pmih010x_eusb2_repeater",
                  "L4F", "L1D", "L15B", "L5B", "apps_smmu"):
        paths.append(run("fdtget", "-ts", reference, "/__symbols__", label).decode().strip())
    for path in paths:
        keys = sorted(props(reference, path))
        args = [entry for key in keys for entry in (path, key)]
        if sorted(props(android, path)) != keys or (
                args and run("fdtget", "-tbx", reference, *args)
                != run("fdtget", "-tbx", android, *args)):
            raise ValueError(f"Android overlay differs on base {index} at {path}")


def build(bases, table, usb, out, android_apply=None):
    raw = table.read_bytes()
    magic, total, hdr, stride, count, off, page, version = struct.unpack_from(">8I", raw)
    if (magic, hdr, stride, count, off, page, version) != (0xd7b7ab1e, 32, 32, 1, 32, 4096, 0):
        raise ValueError("unexpected myron Android DT table")
    length, pos = struct.unpack_from(">II", raw, off)
    if pos != off + stride or pos + length != total or total > len(raw):
        raise ValueError("unexpected board overlay extent")
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        board, merged = d/"board", d/"merged"
        board.write_bytes(raw[pos:total])
        fold(board, usb, merged)
        data = bases.read_bytes()
        for i in range(8):
            magic, size = struct.unpack_from(">II", data)
            if magic != 0xd00dfeed or not 40 <= size <= len(data):
                raise ValueError(f"invalid base {i}")
            base = d/"base"
            base.write_bytes(data[:size])
            data = data[size:]
            run("fdtoverlay", "-i", base, "-o", d/"reference", board, usb)
            run("fdtoverlay", "-i", base, "-o", d/"candidate", merged)
            def canonical(dtb):
                return run("dtc", "-qqq", "-s", "-I", "dtb", "-O", "dts", dtb)
            if canonical(d/"reference") != canonical(d/"candidate"):
                raise ValueError(f"combined table differs from sequential overlays on base {i}")
            if android_apply:
                run(android_apply, base, merged, d/"android")
                check_android_nodes(d/"reference", d/"android", i)
            print(f"base {i}: complete tree matches the sequential overlays", flush=True)
        if data:
            raise ValueError("unexpected trailing base data")
        result = bytearray(raw[:pos]) + merged.read_bytes()
        struct.pack_into(">I", result, 4, len(result))
        struct.pack_into(">I", result, off, len(result) - pos)
        result.extend(bytes(-len(result) % page))
        with out.open("xb") as f:
            f.write(result)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("bases", "table", "usb", "out"):
        p.add_argument("--" + name, required=True, type=Path)
    p.add_argument("--android-apply", metavar="EXECUTABLE",
                   help="also apply each base with Android's host ufdt_apply_overlay tool")
    a = p.parse_args()
    build(a.bases, a.table, a.usb, a.out, a.android_apply)
