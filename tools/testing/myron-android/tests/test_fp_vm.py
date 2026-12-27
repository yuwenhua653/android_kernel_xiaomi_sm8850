#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the isolated QEMU overlay and compare guest ABI numbers to mi_fp."""
import os
from pathlib import Path
import re
import subprocess
import sys

from test_vm import fp_overlay

here = Path(__file__).resolve().parent
kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else here.parents[3]
pl061 = {"compatible": b"arm,pl061\0arm,primecell\0", "phandle": b"\x00\x00\x80\x02",
         "gpio-controller": b"", "#gpio-cells": b"\x00\x00\x00\x02"}
ready = {"/pl061@9030000": pl061}
fragment = fp_overlay({**ready, "/secure": {**pl061, "status": b"disabled\0"}})
assert "VM_PL061" not in fragment and fragment.count("<0x8002 2 0>") == 2
for tree in [{}, {**ready, "/another": pl061},
             *[{"/bad": {**pl061, **bad}} for bad in
               [{"phandle": b""}, {"phandle": bytes(4)}, {"phandle": b"\xff" * 4},
                {"compatible": b"arm,primecell\0"}, {"#gpio-cells": bytes(4)},
                {"status": b"disabled\0"}]]]:
    try:
        fp_overlay(tree)
    except ValueError:
        continue
    raise AssertionError("invalid PL061 accepted")

pairs = {
    'FP_INIT': 'FP_IOC_INIT', 'FP_EXIT': 'FP_IOC_EXIT', 'FP_ENABLE': 'FP_IOC_ENABLE_IRQ',
    'FP_DISABLE': 'FP_IOC_DISABLE_IRQ', 'IPC_ENABLE': 'QBT_ENABLE_IPC',
    'IPC_DISABLE': 'QBT_DISABLE_IPC', 'IPC_REQUEST': 'FP_IOC_REQUEST_IPC',
    'IPC_FREE': 'FP_IOC_FREE_IPC', 'FP_REQUEST': 'FP_IOC_REQUEST_RESOURCE',
    'FP_RELEASE': 'FP_IOC_RELEASE_RESOURCE', 'FP_INFO': 'FP_IOC_DEV_INFO',
    'FP_SIDE': 'FP_IOC_INTR2_SIDE_CONFIG', 'FP_ELECTRICAL': 'FP_IOC_INTR2_ELECTRICAL_CONFIG',
}
driver = (kernel / "drivers/input/fingerprint/mi_fp/fp_driver.h").read_text()
guest = (here / "fixtures/fp-probe.h").read_text()
lines = ["#include <stdint.h>", "#include <linux/ioctl.h>", "typedef uint8_t u8;"]
lines += re.findall(r"^#define (?:FP_IOC_\w+|QBT_\w+)\s+.*$", driver, re.M)
lines += re.findall(r"^#define VM_.*$", guest, re.M)
lines += [f'_Static_assert(VM_{key} == {ioctl}, "{key}");' for key, ioctl in pairs.items()]
cc = os.environ.get("TEST_CC", "cc")
subprocess.run([cc, "-std=gnu11", "-Wall", "-Werror", "-x", "c", "-fsyntax-only", "-"],
               input="\n".join(lines) + "\n", check=True, text=True)
for flags in ([], ["-DMYRON_QEMU_FP_PROBE"]):
    subprocess.run([cc, "-ffreestanding", "-fsyntax-only", *flags, here / "vm-init.c"], check=True)
print("PASS isolated PL061 overlay, rejection of ambiguous GPIO and 13 mi_fp ioctl numbers")
