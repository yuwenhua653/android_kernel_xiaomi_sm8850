#!/usr/bin/env bash
# Rebuild complete networking modules, including modpost, after build-verified.sh.
set -euo pipefail
export LOCALVERSION=
: "${KERNEL_DIR:?set KERNEL_DIR to the patched kernel checkout}"
: "${MODULES_DIR:?set MODULES_DIR to the patched vendor module checkout}"
: "${OUT_DIR:?set OUT_DIR to the build-verified.sh output directory}"
kernel=$(realpath "$KERNEL_DIR")
modules=$(realpath "$MODULES_DIR")
build=$(realpath "$OUT_DIR")
out=$(realpath "$build/kernel")
ext=$(realpath "$build/external")
test -s "$out/Module.symvers"

reports="$build/network-results"
mkdir -p "$reports"
network_module() {
    local sub=$1 deps=$2
    shift 2
    mkdir -p "$ext/$sub"
    local log="$reports/${sub//\//_}.log"
    if ! make --no-print-directory -C "$kernel" O="$out" ARCH=arm64 LLVM=1 -j"${JOBS:-4}" \
        MYRON_DESKTOP_TEST=y MYRON_PRIMARY_DISPLAY=y MYRON_KGSL=y KBUILD_MODPOST_WARN= \
        M="$modules/qcom/opensource/$sub" MO="$ext/$sub" KBUILD_EXTRA_SYMBOLS="$deps" "$@" >"$log" 2>&1; then
        tail -35 "$log" >&2
        return 1
    fi
    echo "PASS $sub"
}
network_module datarmnet-ext/mem "" modules
network_module dataipa "$ext/datarmnet-ext/mem/Module.symvers" gsim.ko ipam.ko
network_module datarmnet "$ext/datarmnet-ext/mem/Module.symvers $ext/dataipa/Module.symvers" rmnet_ctl.ko rmnet_core.ko
for driver in shs perf offload; do
    network_module "datarmnet-ext/$driver" "$ext/datarmnet/Module.symvers" \
        RMNET_CORE_INC_DIR="$modules/qcom/opensource/datarmnet/core" modules
done
network_module data-kernel/drivers/smem-mailbox "" modules
network_module wlan/platform "$ext/data-kernel/drivers/smem-mailbox/Module.symvers" modules
network_module wlan/qcacld-3.0 "$ext/wlan/platform/Module.symvers $ext/dataipa/Module.symvers" modules
