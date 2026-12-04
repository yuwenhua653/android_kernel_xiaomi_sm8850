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
        else:
            body.append(f"{key} = [{val.hex(' ')}];" if val else f"{key};")
    return "\n".join(body)


def subtree(root, path):
    for part in path.strip("/").split("/"):
        root = root.setdefault(part, {})
    return root


def fold(board, usb, dest):
    old = children(board, "/")
    first = 1 + max(int(n.split("@")[1]) for n in old if n.startswith("fragment@"))
    usb_fragments = [n for n in children(usb, "/") if n != "__fixups__"]
    if not usb_fragments or any(not n.startswith("fragment@") for n in usb_fragments):
        raise ValueError("expected fragments referencing existing providers only")
    names = {n: f"fragment@{i}" for i, n in enumerate(usb_fragments, first)}
    extra = {}

    def copy_node(path):
        data = {k: value(usb, path, k) for k in props(usb, path)}
        if "phandle" in data or "linux,phandle" in data:
            raise ValueError("overlay defines a new phandle")
        for n in children(usb, path):
            data[n] = copy_node(path + "/" + n)
        return data

    for oldname, newname in names.items():
        extra[newname] = copy_node("/" + oldname)

    local = set(props(board, "/__symbols__"))
    external = set(props(board, "/__fixups__"))
    fixups = {}
    offsets = defaultdict(list)
    for symbol in props(usb, "/__fixups__"):
        entries = bytes(value(usb, "/__fixups__", symbol)).rstrip(b"\0").decode().split("\0")
        for entry in entries:
            path, key, position = entry.rsplit(":", 2)
            parts = path.strip("/").split("/")
            parts[0] = names[parts[0]]
            path = "/" + "/".join(parts)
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
                if symbol not in fixups:
                    fixups[symbol] = value(board, "/__fixups__", symbol) if symbol in external else bytearray()
                fixups[symbol].extend(f"{path}:{key}:{off}\0".encode())
    extra["__fixups__"] = fixups
    for (path, key), items in offsets.items():
        subtree(extra, "/__local_fixups__" + path)[key] = struct.pack(f">{len(items)}I", *items)

    # A regular DTS assembly preserves all existing numeric phandles and fixups.
    # Place added fragments after the originals so they can update board-local nodes.
    source = run("dtc", "-qqq", "-I", "dtb", "-O", "dts", board)
    source += ("/ {\n" + render(extra) + "\n};\n").encode()
    subprocess.run(["dtc", "-qqq", "-I", "dts", "-O", "dtb", "-o", dest, "-"],
                   input=source, check=True)


def build(bases, table, usb, out):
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
    a = p.parse_args()
    build(a.bases, a.table, a.usb, a.out)
