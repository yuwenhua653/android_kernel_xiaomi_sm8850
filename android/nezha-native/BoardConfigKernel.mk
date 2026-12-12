# SPDX-License-Identifier: GPL-2.0-only
# Standalone Nezha entry for products without sm8850-common. The shared
# Android tree selects this same catalog through PRODUCT_DEVICE.
TARGET_KERNEL_SOURCE := kernel/xiaomi/sm8850
TARGET_KERNEL_CONFIG := gki_defconfig vendor/canoe_GKI.config vendor/nezha_GKI.config
BOARD_KERNEL_IMAGE_NAME := Image
TARGET_KERNEL_EXT_MODULE_ROOT := $(TARGET_KERNEL_SOURCE)-modules

# Kbuild runs make -C in each source tree. Anchor a relative Android OUT_DIR
# at the ROM root, including per-device output directories such as out_nezha_oss.
ifeq ($(filter /%,$(OUT_DIR)),)
override KERNEL_BUILD_OUT_PREFIX := $(abspath .)/
endif

nezha_native_modules := $(strip $(shell cat $(TARGET_KERNEL_EXT_MODULE_ROOT)/android/nezha-native/external-modules.list))
ifeq ($(nezha_native_modules),)
$(error Missing Nezha external module catalog in $(TARGET_KERNEL_EXT_MODULE_ROOT))
endif
TARGET_KERNEL_EXT_MODULES := $(nezha_native_modules) \
    $(filter-out $(nezha_native_modules) $(addsuffix :kbuild,$(nezha_native_modules)),$(TARGET_KERNEL_EXT_MODULES))
