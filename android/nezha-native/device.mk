# SPDX-License-Identifier: GPL-2.0-only
# Android first-stage init selects modules.load.recovery from this same ramdisk.
nezha_native_ramdisk_dir := $(call my-dir)
PRODUCT_COPY_FILES += \
    $(nezha_native_ramdisk_dir)/modules.load.recovery:$(TARGET_COPY_OUT_VENDOR_RAMDISK)/lib/modules/modules.load.recovery
