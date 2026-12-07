#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build against a completed 6.18 ARM64 kernel; never deploy or load on a phone.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
kernel=$(realpath "$here/../../..")
: "${KERNEL_BUILD:?set KERNEL_BUILD to a completed Myron 6.18 kernel build}"
: "${OUT_DIR:?set OUT_DIR to a separate charging qualification directory}"
kb=$(realpath "$KERNEL_BUILD")
test -s "$kb/Module.symvers"
mkdir -p "$OUT_DIR"
out=$(realpath "$OUT_DIR")
export ARCH=arm64 LLVM=1 LOCALVERSION=
args=(-C "$kb" -j"${JOBS:-8}")
mkdir -p "$out/transport" "$out/miev" "$out/ucsi" "$out/readonly" "$out/mca"
# External Kbuild wrappers keep the qualification definitions local rather
# than changing the already compiled kernel configuration.
ln -sfn "$kernel/drivers/soc/qcom/qti_pmic_glink.c" "$out/transport/qti_pmic_glink.c"
ln -sfn "$kernel/drivers/usb/typec/ucsi/ucsi_qti_glink.c" "$out/ucsi/ucsi_qti_glink.c"
ln -sfn "$kernel/drivers/power/supply/myron_mca_readonly/myron_mca_readonly.c" "$out/readonly/myron_mca_readonly.c"
printf '%s\n' 'obj-m := qti_pmic_glink.o' 'ccflags-y += -DCONFIG_QTI_PMIC_GLINK_MODULE=1' > "$out/transport/Makefile"
printf '%s\n' 'obj-m := ucsi_qti_glink.o' 'ccflags-y += -I$(srctree)/drivers/usb/typec/ucsi -DCONFIG_QTI_PMIC_GLINK_MODULE=1' > "$out/ucsi/Makefile"
printf '%s\n' 'obj-m := myron_mca_readonly.o' 'ccflags-y += -DCONFIG_QTI_PMIC_GLINK_MODULE=1' > "$out/readonly/Makefile"
make "${args[@]}" M="$out/transport" modules
make "${args[@]}" M="$out/ucsi" KBUILD_EXTRA_SYMBOLS="$out/transport/Module.symvers" modules
make "${args[@]}" M="$out/readonly" KBUILD_EXTRA_SYMBOLS="$out/transport/Module.symvers" modules
make "${args[@]}" M="$kernel/drivers/misc/miev" MO="$out/miev" CONFIG_MIEV=m modules
make "${args[@]}" M="$kernel/drivers/iio/adc/myron-adc5" MO="$out/adc" CONFIG_MYRON_PMIC_ADC5_GEN4=m modules
make "${args[@]}" M="$kernel/drivers/i2c/busses/myron" MO="$out/i2c-native" CONFIG_I2C_MYRON_QUP1=m \
    CONFIG_BATTERY_MYRON_BQ27Z561=n KCFLAGS="-DCONFIG_MYRON_MCA_NATIVE_I2C=1" modules
# Qualify the extra QUP4 controller with its own native-only build; the
# ordinary signed/desktop configuration must retain the static touch pair.
make "${args[@]}" M="$kernel/drivers/dma/qcom" MO="$out/qup4-gpi" CONFIG_QCOM_GPI_DMA=m \
    KCFLAGS="-DCONFIG_MYRON_MCA_WIRELESS_I2C=1" gpi.ko
make "${args[@]}" M="$kernel/drivers/i2c/busses" MO="$out/qup4-i2c" CONFIG_I2C_QCOM_GENI=m \
    KCFLAGS="-DCONFIG_MYRON_MCA_WIRELESS_I2C=1" i2c-qcom-geni.ko
make "${args[@]}" M="$kernel/drivers/power/supply/mca" MO="$out/mca" \
    CONFIG_MYRON_MCA_BASE=m CONFIG_MYRON_MCA_INTERFACE=m CONFIG_MYRON_MCA_PLATFORM=m \
    CONFIG_MYRON_MCA_SERVICES=m CONFIG_MYRON_CHARGE_IC=m CONFIG_MYRON_MCA_COMPLETE_SERVICES=m \
    CONFIG_MCA_QCOM_PANEL=m CONFIG_MCA_EXTERNAL_BOOST_HL7603=m CONFIG_MCA_EXTERNAL_WIRELESS_SC96281=m \
    KBUILD_EXTRA_SYMBOLS="$out/transport/Module.symvers $out/miev/Module.symvers $out/adc/Module.symvers" \
    KCFLAGS="-DCONFIG_QTI_PMIC_GLINK_MODULE=1" modules
test "$(find "$out/mca" -type f -name '*.ko' | wc -l)" -eq 49
"${HOSTCC:-cc}" -std=c11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I "$kernel/drivers/usb/typec/ucsi" "$here/tests/ucsi_qti_frame.c" -o "$out/ucsi-frame-test"
"$out/ucsi-frame-test"
echo 'PASS MCA: 49 policy/IC modules built and linked. No physical charging qualification.'
echo 'PASS native QUP4: separate GPI and GENI provider build. Not enabled in the desktop profile.'
