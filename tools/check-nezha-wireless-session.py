#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Measure the Nezha battery's change in remaining charge while on a wireless pad."""
import argparse
import csv
import subprocess
import sys
import time


FIELDS = ("usb/online", "wireless/present", "wireless/online", "battery/charge_now",
          "battery/current_now", "battery/voltage_now", "battery/capacity", "battery/temp",
          "wireless/current_now", "wireless/voltage_now", "wireless/input_current_limit")
LABELS = ("usb_online", "pad_present", "rx_online", "remaining_uAh", "battery_uA",
          "battery_uV", "soc_pct", "temp_deciC", "rx_uA", "rx_uV", "input_limit_uA")


def sample(adb):
    # Keep missing readings in place. A single shell call also limits sampling skew.
    cmd = ("cd /sys/class/power_supply || exit 1; for p in " + " ".join(FIELDS) +
           '; do if v=$(cat "$p" 2>/dev/null); then echo "$v"; else echo NA; fi; done')
    result = subprocess.run([*adb, "shell", cmd], check=True, capture_output=True,
                            text=True, timeout=30)
    values = result.stdout.splitlines()
    if len(values) != len(FIELDS):
        raise ValueError("incomplete power-supply snapshot")
    return dict(zip(LABELS, (int(v) if v.strip() != "NA" else None for v in values)))


def net_charge(samples):
    if len(samples) < 2:
        return None
    for row in samples:
        if (row["usb_online"], row["pad_present"], row["rx_online"]) != (0, 1, 1):
            return None
        if row["remaining_uAh"] is None or row["remaining_uAh"] < 0:
            return None
    return samples[-1]["remaining_uAh"] - samples[0]["remaining_uAh"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-s", "--serial", help="ADB serial of the wirelessly connected phone")
    parser.add_argument("--minutes", type=int, default=10)
    parser.add_argument("--interval", type=int, default=15, help="sampling interval in seconds")
    args = parser.parse_args()
    duration = args.minutes * 60
    if not 0 < args.interval <= duration:
        parser.error("choose a positive duration and an interval within that duration")
    adb = ["adb"] + (["-s", args.serial] if args.serial else [])
    device = subprocess.check_output([*adb, "shell", "getprop ro.product.device"],
                                     text=True, timeout=15).strip()
    if device != "nezha":
        parser.exit(2, f"Expected ro.product.device=nezha, got {device!r}\n")
    output = csv.writer(sys.stdout)
    output.writerow(("elapsed_s", *LABELS))
    rows = []
    start = time.monotonic()
    due = 0
    while True:
        time.sleep(max(0, start + due - time.monotonic()))
        row = sample(adb)
        elapsed = time.monotonic() - start
        output.writerow((round(elapsed, 2), *(row[name] for name in LABELS)))
        sys.stdout.flush()
        rows.append(row)
        if due == duration:
            break
        due = min(duration, max(due + args.interval, int(elapsed) + 1))
    delta = net_charge(rows)
    if delta is None:
        print("Inconclusive: check USB, pad state and gauge readings in the CSV.", file=sys.stderr)
        return 2
    print(f"Battery net charge {delta:+d} uAh over {elapsed:.0f} s "
          f"({len(rows)} samples).", file=sys.stderr)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, subprocess.SubprocessError, ValueError) as error:
        sys.exit(str(error))
