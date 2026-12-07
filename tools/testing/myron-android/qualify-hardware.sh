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
		KBUILD_EXTRA_SYMBOLS="$symbols" "$@"
}
external mm-drivers/msm_ext_display "" msm_ext_display.ko
external audio-kernel "$out/mm-drivers/msm_ext_display/Module.symvers" modules
external data-kernel/drivers/smem-mailbox "" modules
external wlan/platform "$out/data-kernel/drivers/smem-mailbox/Module.symvers" modules
external bt-kernel "$out/wlan/platform/Module.symvers $out/audio-kernel/Module.symvers" \
	btpower.ko btfmcodec.ko bt_fm_swr.ko
python3 "$here/tests/check_hardware_candidate.py" "$kb" "$base" "$out"
