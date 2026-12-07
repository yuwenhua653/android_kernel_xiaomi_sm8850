#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Source/ABI qualification only. Does not create or flash partition images.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KERNEL_BUILD:?set KERNEL_BUILD to the completed matching ARM64 kernel build}"
: "${MODULES_DIR:?set MODULES_DIR to the matching external modules checkout}"
: "${BASE_MODULES:?set BASE_MODULES to the extracted v42 lib/modules}"
: "${OUT_DIR:?set OUT_DIR to a new qualification directory}"
kb=$(realpath "$KERNEL_BUILD")
modules=$(realpath "$MODULES_DIR")
base=$(realpath "$BASE_MODULES")
mkdir -p "$OUT_DIR"
out=$(realpath "$OUT_DIR")
test -s "$kb/Module.symvers"
test -s "$base/modules.load"
export ARCH=arm64 LLVM=1 LOCALVERSION=
args=(-C "$kb" -j"${JOBS:-6}")
external() {
	local sub=$1 symbols=$2
	shift 2
	mkdir -p "$out/$sub"
	make "${args[@]}" M="$modules/qcom/opensource/$sub" MO="$out/$sub" \
		MYRON_DESKTOP_TEST=y MYRON_PRIMARY_DISPLAY=y MYRON_KGSL=y \
		KBUILD_EXTRA_SYMBOLS="$symbols" "$@"
}
external mm-drivers/msm_ext_display "" msm_ext_display.ko
external audio-kernel "$out/mm-drivers/msm_ext_display/Module.symvers" modules
external data-kernel/drivers/smem-mailbox "" modules
external wlan/platform "$out/data-kernel/drivers/smem-mailbox/Module.symvers" modules
external bt-kernel "$out/wlan/platform/Module.symvers $out/audio-kernel/Module.symvers" \
	btpower.ko btfmcodec.ko bt_fm_swr.ko
external mm-drivers/hw_fence "" msm_hw_fence.ko
external synx-kernel "$out/mm-drivers/hw_fence/Module.symvers" modules
external mmrm-driver "" msm-mmrm.ko
external securemsm-kernel "" smmu_proxy_dlkm.ko
external camera-kernel "$out/mmrm-driver/Module.symvers $out/securemsm-kernel/Module.symvers $out/synx-kernel/Module.symvers" modules
extra=()
if [[ "${FRESH_ALL:-0}" == 1 ]]; then
	: "${CHARGE_QUAL:?set CHARGE_QUAL to a completed qualification-charging output of this kernel build}"
	# Rebuild every previously retained provider, not just the revised ones.
	# Keep the independent read-only charge profile; do not substitute the
	# native-only GPI/I2C or MCA modules here.
	external mm-drivers/hfi_core "" msm_hfi_core.ko
	external mm-drivers/sync_fence "" sync_fence.ko
	external display-drivers "$out/mm-drivers/hfi_core/Module.symvers" msm_drm.ko
	external graphics-kernel "" msm_kgsl.ko
	external dsp-kernel "" frpc-adsprpc.ko
	external datarmnet-ext/mem "" modules
	external dataipa "$out/datarmnet-ext/mem/Module.symvers" gsim.ko ipam.ko
	external datarmnet "$out/datarmnet-ext/mem/Module.symvers $out/dataipa/Module.symvers" rmnet_ctl.ko rmnet_core.ko
	external wlan/qcacld-3.0 "$out/wlan/platform/Module.symvers $out/dataipa/Module.symvers" modules
	extra=(--all-rebuilt --charge-qual "$CHARGE_QUAL")
fi
if [[ -n "${GRAPH_STAGE:-}" ]]; then
	extra+=(--stage "$GRAPH_STAGE")
fi
python3 "$here/tests/check_hardware_candidate.py" "$kb" "$base" "$out" "${extra[@]}"
