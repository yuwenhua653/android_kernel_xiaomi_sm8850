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
export ARCH=arm64 LLVM=1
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
external synx-kernel KBUILD_EXTRA_SYMBOLS= ipclite.ko
external display-drivers KBUILD_EXTRA_SYMBOLS="$ext/mm-drivers/hfi_core/Module.symvers" msm_drm.ko
external graphics-kernel KBUILD_EXTRA_SYMBOLS= msm_kgsl.ko
external dsp-kernel KBUILD_EXTRA_SYMBOLS= frpc-adsprpc.ko
external datarmnet-ext/mem KBUILD_EXTRA_SYMBOLS= rmnet_mem.ko
external dataipa KBUILD_EXTRA_SYMBOLS= gsim.ko
external audio-kernel KBUILD_EXTRA_SYMBOLS="$ext/mm-drivers/msm_ext_display/Module.symvers" \
    gpr_dlkm.ko audio_pkt_dlkm.ko audpkt_ion_dlkm.ko adsp_loader_dlkm.ko \
    q6_notifier_dlkm.ko q6_pdr_dlkm.ko snd_event_dlkm.ko spf_core_dlkm.ko
external wlan/platform cnss2/power.o
external datarmnet rmnet_ctl.o rmnet_core.o
make "${args[@]}" M="$here/tests/fixtures" MO="$build/vm-fixtures" modules
python3 "$here/tests/run.py" "$kernel" "$modules"
python3 "$here/tests/gdsc-check.py" "$kernel"
python3 "$here/tests/zap-check.py" "$modules"
python3 "$here/tests/test-scm.py" "$kernel"
python3 "$here/tests/test_vm.py" --out "$out" --ext "$ext" --modules "$here/tests/vm-modules.txt" \
    --fixtures "$build/vm-fixtures" --log "$build/qemu.log"
