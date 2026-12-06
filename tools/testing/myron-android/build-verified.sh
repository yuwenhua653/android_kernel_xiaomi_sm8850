#!/usr/bin/env bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KERNEL_DIR:?set KERNEL_DIR to the patched kernel checkout}"
: "${MODULES_DIR:?set MODULES_DIR to the patched vendor module checkout}"
: "${OUT_DIR:?set OUT_DIR to a separate build directory}"
kernel=$(realpath "$KERNEL_DIR")
modules=$(realpath "$MODULES_DIR")
mkdir -p "$OUT_DIR"
build=$(realpath "$OUT_DIR")
out=$build/kernel
ext=$build/external
mkdir -p "$out" "$ext"
out=$(realpath "$out")
ext=$(realpath "$ext")
export ARCH=arm64 LLVM=1 LOCALVERSION=
jobs=${JOBS:-4}
fragment=$kernel/arch/arm64/configs/vendor/myron_6_18_hardware.config
"$kernel/scripts/kconfig/merge_config.sh" -m -O "$out" "$here/source/baseline.config" "$fragment"
args=(--no-print-directory -C "$kernel" O="$out" -j"$jobs" MYRON_DESKTOP_TEST=y)
make "${args[@]}" olddefconfig
make "${args[@]}" Image modules
python3 "$here/tests/check_config.py" "$here/source/baseline.config" "$fragment" "$out"
external() {
    local sub=$1
    shift
    make "${args[@]}" M="$modules/qcom/opensource/$sub" MO="$ext/$sub" \
        MYRON_PRIMARY_DISPLAY=y MYRON_KGSL=y "$@"
}
external mm-drivers/hfi_core KBUILD_EXTRA_SYMBOLS= msm_hfi_core.ko
external mm-drivers/msm_ext_display KBUILD_EXTRA_SYMBOLS= msm_ext_display.ko
external mm-drivers/sync_fence KBUILD_EXTRA_SYMBOLS= sync_fence.ko
external mm-drivers/hw_fence KBUILD_EXTRA_SYMBOLS= msm_hw_fence.ko
external synx-kernel KBUILD_EXTRA_SYMBOLS="$ext/mm-drivers/hw_fence/Module.symvers" modules
external camera-kernel KBUILD_EXTRA_SYMBOLS= \
    drivers/cam_req_mgr/cam_req_mgr_core.o drivers/cam_req_mgr/cam_req_mgr_dev.o \
    drivers/cam_req_mgr/cam_req_mgr_util.o drivers/cam_req_mgr/cam_mem_mgr.o \
    drivers/cam_req_mgr/cam_req_mgr_timer.o drivers/cam_req_mgr/cam_req_mgr_debug.o \
    drivers/cam_cpas/cpas_top/cam_cpastop_hw.o drivers/cam_cpas/camss_top/cam_camsstop_hw.o \
    drivers/cam_cpas/cam_cpas_soc.o drivers/cam_cpas/cam_cpas_intf.o drivers/cam_cpas/cam_cpas_hw.o
external display-drivers KBUILD_EXTRA_SYMBOLS="$ext/mm-drivers/hfi_core/Module.symvers" msm_drm.ko
external graphics-kernel KBUILD_EXTRA_SYMBOLS= msm_kgsl.ko
external dsp-kernel KBUILD_EXTRA_SYMBOLS= frpc-adsprpc.ko
external audio-kernel KBUILD_EXTRA_SYMBOLS="$ext/mm-drivers/msm_ext_display/Module.symvers" modules
bash "$here/check-network-build.sh"
external bt-kernel KBUILD_EXTRA_SYMBOLS="$ext/wlan/platform/Module.symvers" btpower.ko
make "${args[@]}" M="$here/tests/fixtures" MO="$build/vm-fixtures" modules
python3 "$here/tests/run.py" "$kernel" "$modules"
python3 "$here/tests/gdsc-check.py" "$kernel"
python3 "$here/tests/zap-check.py" "$modules"
python3 "$here/tests/test-scm.py" "$kernel"
python3 "$here/tests/test_vm.py" --out "$out" --ext "$ext" --modules "$here/tests/vm-hardware-modules.txt" \
    --fixtures "$build/vm-fixtures" --log "$build/qemu.log"
