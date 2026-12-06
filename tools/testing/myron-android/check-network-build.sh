#!/usr/bin/env bash
# Rebuild complete networking modules, including modpost, after build-verified.sh.
set -euo pipefail
: "${KERNEL_DIR:?set KERNEL_DIR to the patched kernel checkout}"
: "${MODULES_DIR:?set MODULES_DIR to the patched vendor module checkout}"
: "${OUT_DIR:?set OUT_DIR to the build-verified.sh output directory}"
kernel=$(realpath "$KERNEL_DIR")
modules=$(realpath "$MODULES_DIR")
build=$(realpath "$OUT_DIR")
out=$(realpath "$build/kernel")
ext=$(realpath "$build/external")
test -s "$out/Module.symvers"
test -s "$ext/datarmnet-ext/mem/Module.symvers"
reports="$build/network-results"
mkdir -p "$reports"
failed=0
network_module() {
    local label=$1 sub=$2
    shift 2
    if make --no-print-directory -C "$kernel" O="$out" ARCH=arm64 LLVM=1 -j"${JOBS:-4}" \
        MYRON_DESKTOP_TEST=y MYRON_PRIMARY_DISPLAY=y MYRON_KGSL=y KBUILD_MODPOST_WARN= \
        M="$modules/qcom/opensource/$sub" MO="$ext/$sub" "$@" >"$reports/$label.log" 2>&1; then
        echo "PASS $label"
    else
        echo "FAIL $label — $reports/$label.log"
        failed=1
    fi
}
network_module cnss wlan/platform cnss2.ko
network_module ipa dataipa gsim.ko ipam.ko
network_module rmnet datarmnet rmnet_ctl.ko rmnet_core.ko
exit "$failed"
