#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
"""Exercise the local QRTR name service lookup handlers using host fixtures."""

from pathlib import Path
import os
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FUNCTIONS = ("lookup_notify", "server_match", "ctrl_cmd_new_lookup",
             "ctrl_cmd_del_lookup", "ctrl_cmd_del_client")


def extract(raw, path):
    source = raw.decode("utf-8")
    snippets = []
    # The source file uses unindented closing braces only at the outer level.
    patterns = [
        r"^static DEFINE_XARRAY\(nodes\);.*?^\} qrtr_ns;",
        r"^struct qrtr_server_filter \{.*?^#define QRTR_NS_MAX_NODES[^\n]*",
        *(rf"^static (?:int|void) {name}\(.*?^\}}$" for name in FUNCTIONS),
    ]
    for pattern in patterns:
        hits = list(re.finditer(pattern, source, re.M | re.S))
        if len(hits) != 1:
            raise ValueError(f"{path}: expected one match for {pattern}")
        hit, = hits
        line = 1 + source.count("\n", 0, hit.start())
        snippets.append(f'#line {line} "{path}"\n{hit.group()}\n')
    return "\n".join(snippets)


def main():
    path = Path("net/qrtr/ns.c")
    raw = (HERE.parents[4] / path).read_bytes()
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / "ns_extract.inc").write_text(extract(raw, path))
        binary = work / "test_lookup"
        flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wformat=2",
                 "-Wno-sign-compare", "-O1", "-g", "-fno-omit-frame-pointer",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-fno-pie", "-no-pie", "-I", work, "-DEXPECT_LIMIT=128"]
        subprocess.run([os.environ.get("HOSTCC", "gcc"), *flags, HERE / "lookup.c",
                        "-o", binary], cwd=work, check=True)
        subprocess.run([binary], cwd=work, check=True, timeout=10)


if __name__ == "__main__":
    main()
