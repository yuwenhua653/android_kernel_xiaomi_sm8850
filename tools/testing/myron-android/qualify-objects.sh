#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Compile the changed providers with the actual kernel-generated headers.
# Object-level qualification: no modpost, signature, or phone-load claim.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
kernel=$(realpath "$here/../../..")
: "${KERNEL_BUILD:?set KERNEL_BUILD to a configured and prepared ARM64 kernel build}"
: "${MODULES_DIR:?set MODULES_DIR to the matching external modules checkout}"
: "${OUT_DIR:?set OUT_DIR to a separate object qualification directory}"
kb=$(realpath "$KERNEL_BUILD")
modules=$(realpath "$MODULES_DIR")
mkdir -p "$OUT_DIR"
out=$(realpath "$OUT_DIR")
export ARCH=arm64 LLVM=1 LOCALVERSION=
args=(-C "$kb" -j"${JOBS:-4}")
obj() {
	local src=$1 dest=$2
	shift 2
	mkdir -p "$out/$dest"
	make "${args[@]}" M="$src" MO="$out/$dest" KBUILD_EXTRA_SYMBOLS= "$@"
}
obj "$kernel/drivers/bus/mhi/host" objcheck/mhi mhi.o
obj "$kernel/drivers/i2c/busses/myron" objcheck/qup msm_gpi.o i2c-msm-geni.o
obj "$modules/qcom/opensource/audio-kernel" external/audio-kernel \
	wcd_core_dlkm.o wcd9xxx_dlkm.o pinctrl_lpi_dlkm.o
obj "$modules/qcom/opensource/wlan/platform" external/wlan/platform cnss2.o
obj "$modules/qcom/opensource/bt-kernel" external/bt-kernel btpower.o btfmcodec.o bt_fm_swr.o
obj "$kernel/drivers/power/supply/mca" objcheck/mca \
	CONFIG_MYRON_MCA_BASE=m CONFIG_MYRON_MCA_INTERFACE=m CONFIG_MYRON_MCA_PLATFORM=m \
	CONFIG_MYRON_MCA_SERVICES=m CONFIG_MYRON_CHARGE_IC=m CONFIG_MYRON_MCA_COMPLETE_SERVICES=m \
	CONFIG_MCA_QCOM_PANEL=m CONFIG_MCA_EXTERNAL_BOOST_HL7603=m CONFIG_MCA_EXTERNAL_WIRELESS_SC96281=m \
	KCFLAGS="-DCONFIG_QTI_PMIC_GLINK_MODULE=1" \
	mca_platform/mca_platform_wireless_class.o mca_hardware_ic/wireless_ic/sc96281/sc96281_core.o
echo 'PASS revised hardware and native wireless source objects, not signed/load-tested modules.'
