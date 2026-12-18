#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Sample Nezha wired charging using adb, including while the USB cable is away.

Run with Python 3.8+ and adb on PATH. After READY move the phone to the
charger for 95 seconds. Note the external meter reading, then reconnect.
The device writes a temporary sampler and log. It retains only selected
numeric charger events from the kernel log. It needs no root, records no
device identifiers or authentication payloads and leaves charger settings alone.
"""
import argparse
import datetime
import pathlib
import re
import secrets
import shutil
import subprocess
import sys
import time

SAMPLE = r"""
field() {
    value=$(cat "$2" 2>/dev/null) && [ -n "$value" ] || value=NA
    printf '%s=%s\n' "$1" "$value"
}
sample() {
    echo "SAMPLE $(date +%s)"
    m=/sys/module
    u=/sys/class/power_supply/usb
    x=/sys/class/xm_power
    field pd_cache "$m/qcom_adsp_pd_protocol/parameters/provider_status"
    quick=$(cat "$m/mca_strategy_quickchg/parameters/probe_status" 2>/dev/null |
            cut -d ' ' -f 1-5)
    printf 'quick_probe=%s\n' "$quick"
    buck=unobserved
    for d in /sys/bus/platform/drivers/strategy_buckchg_class/*; do
        if [ -L "$d" ] && [ -d "$d/of_node" ]; then buck=bound; break; fi
    done
    echo "buck=$buck"
    field online "$u/online"
    field supply "$u/type"
    field bus_uv "$u/voltage_now"
    field bus_ua "$u/current_now"
    field real_type /sys/class/qcom-battery/real_type
    field policy_type "$x/charger/charger_common/real_type"
    field pd_verified "$x/typec/strategy_pd_auth/verified"
    field battery_auth "$x/fuelgauge/strategy_fg/authentic"
    field wired_limit "$x/charger/charger_thermal/wired_ctrl_limit"
    field wired_setting_ua "$x/charger/charger_thermal/wired_chg_curr"
    dumpsys battery 2>/dev/null |
        grep -E '^[[:space:]]*(AC powered|USB powered|Wireless powered|status|level|voltage|temperature):'
    echo END
}
"""
WORKER = SAMPLE + r"""
umask 077
uname -r
start=$(date '+%m-%d %H:%M:%S.000')
stop=$(($(date +%s) + 90))
while :; do
    sample
    [ "$(date +%s)" -ge "$stop" ] && break
    sleep 5
done
# USB telemetry may be inaccessible to shell. Retain only known numeric
# fields from MCA/PD events since this session began, never whole log lines.
echo CHARGER_EVENTS
if [ -n "$start" ]; then
    logcat -d -b kernel -T "$start" -v raw 2>/dev/null |
        grep -E '\[(mca_[a-z_]+|qcom_adsp_pd)\]' |
        grep -Eo 'real_type changed: [0-9]+ => [0-9]+|set pd_verif(ed|ied): [01]|start charging failed: -?[0-9]+|trigger over voltage secure_cur: [0-9]+, pps_taper_fcc_ma: [0-9]+|cur_stage\[[0-9]+\]: adp_volt: [0-9]+/[0-9]+, ibat: [-0-9/]+, vbat: [-0-9/]+, ibus: [-0-9/]+|vbus: [0-9]+, ibus: -?[0-9]+|receive batt_auth event, value [0-9]+|jeita_hot vote value: -?[0-9]+|thermal_cur: -?[0-9]+ -?[0-9]+' |
        tail -n 240
fi
echo FINISHED
"""


def shell(command, data=None):
    result = subprocess.run(ADB + ["shell", "-T", command], input=data,
                            capture_output=True, timeout=25)
    if result.returncode:
        raise RuntimeError(result.stderr.decode("utf-8", "replace").strip()
                           or "adb shell failed")
    return result.stdout.decode("utf-8", "replace").replace("\r", "")


def check_phone():
    devices = shell("getprop ro.product.vendor.device; getprop ro.product.device").split()
    if "nezha" not in devices:
        raise RuntimeError("Connect an authorized Xiaomi 17 Ultra (nezha).")


def annotated(raw):
    # The two bus samples are consecutive, not simultaneous. The PD request
    # cache, thermal setting and battery voltage are not live input power.
    values = {}
    for block in raw.splitlines():
        if block.startswith("SAMPLE "):
            values = {}
        elif block == "END":
            try:
                uv = int(values["bus_uv"])
                ua = int(values["bus_ua"])
                if values["online"] == "1" and 0 < uv < 60_000_000 and 0 <= ua < 20_000_000:
                    yield f"bus_estimate_W={uv * ua / 1e12:.2f}"
            except (KeyError, ValueError):
                pass
        elif "=" in block and block.startswith(("online=", "bus_uv=", "bus_ua=")):
            name, value = block.split("=", 1)
            values[name] = value
        yield block


def collect(path, token):
    for _ in range(30):
        raw = shell("cat " + path + "/log")
        if raw.rstrip().endswith("FINISHED"):
            break
        time.sleep(4)
    if "\nEND\n" not in raw:
        raise RuntimeError("No complete sample available. Check adb access.")
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    target = pathlib.Path(f"nezha-wired-{stamp}-{token}.txt")
    with target.open("x", encoding="utf-8") as out:
        print("NA/empty/unobserved = unavailable, not a negative result.", file=out)
        print("PD values are cached requests. bus_estimate_W uses USB telemetry.", file=out)
        print("\n".join(annotated(raw)), file=out)
    print("Saved", target.resolve())
    if raw.rstrip().endswith("FINISHED"):
        shell(f"rm -f {path}/run.sh {path}/log && rmdir {path}")
    else:
        print("Partial log. The device copy was retained for --resume", token)


def main():
    global ADB
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-s", "--serial", help="select one adb device")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--resume", metavar="TOKEN", help="retrieve an interrupted session")
    mode.add_argument("--once", action="store_true", help="print one sample on the current link")
    args = parser.parse_args()
    adb = shutil.which("adb") or shutil.which("adb.exe")
    if not adb:
        local = pathlib.Path.home() / "platform-tools-latest-windows/platform-tools/adb.exe"
        if local.is_file():
            adb = str(local)
    if not adb:
        raise RuntimeError("Add Android platform-tools to PATH.")
    ADB = [adb] + (["-s", args.serial] if args.serial else [])
    check_phone()
    if args.once:
        print("\n".join(annotated(shell(SAMPLE + "\nsample\n"))))
        return
    token = args.resume if args.resume is not None else secrets.token_hex(8)
    if not re.fullmatch("[0-9a-f]{16}", token):
        raise ValueError("Invalid resume token.")
    path = "/data/local/tmp/nezha-wired-" + token
    if args.resume is None:
        shell(f"umask 077; mkdir {path}")
        print("To recover this session use --resume", token, flush=True)
        shell(f"umask 077; cat > {path}/run.sh", WORKER.encode("ascii"))
        shell(f"umask 077; nohup sh {path}/run.sh >{path}/log 2>&1 </dev/null &")
        for _ in range(24):
            if "\nEND\n" in shell("cat " + path + "/log 2>/dev/null || :"):
                break
            time.sleep(0.5)
        else:
            raise RuntimeError("Sampling failed to start. Keep the phone connected.")
        print("READY - connect the charger for 95 seconds and note the meter reading.", flush=True)
        input("Reconnect the phone to this PC, then press Enter. ")
        check_phone()
    collect(path, token)


if __name__ == "__main__":
    try:
        main()
    except (EOFError, KeyboardInterrupt, OSError, RuntimeError, ValueError,
            subprocess.TimeoutExpired) as exc:
        sys.exit(f"Stopped: {exc}")
