#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check that the wired candidate changes only wireless readiness and policy."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_boards import nodes


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--fdtoverlay", default="fdtoverlay")
    p.add_argument("--board-overlay", type=Path, required=True)
    p.add_argument("--wired-overlay", type=Path, required=True)
    p.add_argument("bases", nargs="+", type=Path)
    a = p.parse_args()
    expected = {
        ("/soc/mca_business_charger", "support-wls"): b"\0\0\0\0",
        **{("/soc/mca_strategy_" + name + "_class", "status"): b"disabled\0"
           for name in ("basic_wireless", "quick_wireless", "wireless_revchg")},
    }
    with tempfile.TemporaryDirectory() as tmp:
        board, wired = Path(tmp, "board.dtb"), Path(tmp, "wired.dtb")
        for base in a.bases:
            for src, dst, overlay in ((base, board, a.board_overlay),
                                      (board, wired, a.wired_overlay)):
                subprocess.run([a.fdtoverlay, "-i", src, "-o", dst, overlay],
                               check=True, timeout=30)
            before, after = nodes(board.read_bytes()), nodes(wired.read_bytes())
            assert before.keys() == after.keys(), f"{base}: topology changed"
            changed = {(n, k): after[n].get(k) for n in before
                       for k in before[n].keys() | after[n].keys()
                       if before[n].get(k) != after[n].get(k)}
            assert changed == expected, f"{base}: unexpected changes: {changed}"
            print(f"PASS {base.name}: only four wireless properties changed; "
                  "wired limits, thermal tables and reservations preserved")


if __name__ == "__main__":
    main()
