#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile the P11U FOD transaction header against a fault-injected mock bus."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def test_driver(kernel):
    touch = kernel / "drivers/input/touchscreen/myron"
    source = Path(__file__).resolve().with_name("fts_fod.c")
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "fts_fod"
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11",
                        "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined",
                        "-fno-sanitize-recover=all", "-I", touch, source, "-o", exe],
                       check=True)
        subprocess.run([exe], check=True)


if __name__ == "__main__":
    test_driver(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
