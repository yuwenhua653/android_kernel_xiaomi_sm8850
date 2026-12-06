# Redmi K90 Pro Max Linux 6.18 driver checks

The two companion repositories use the `myron-6.18` branch. The hardware profile targets the AOSP vendor stack for SM8850/Canoe. The last phone-tested baseline paired the v29 `#29` kernel with the [v30 profile](profiles/v30/vendor_dlkm). It displayed the desktop and battery level, stayed on for two minutes, and woke after about 40 seconds with the display off.

## Hardware profile

The [v32 profile](profiles/hardware/vendor_dlkm) enables the real audio HAL and the three TFA98xx speaker links. Its module load list includes all 27 v30 modules and their rebuilt dependencies. The resulting 81-module image includes the Peach CNSS/qcacld station driver, IPA/RMNET, the modem and ADSP transports, and the Canoe machine and codec drivers. Keep both images from one build together. Wi-Fi association, SIM registration/mobile data, and actual speaker output still require a phone.

The kernel uses the stock PCIe ITS/MSI and SMMU mappings. The WLAN client binds after its CNSS supplier. The modem uses a 4 MiB RMTFS UIO mapping and a dedicated below-4-GiB allocation for PAS metadata. The kernel starts the ADSP and exposes the modem through remoteproc to the vendor power-management service. The I²C controller admits the three speaker addresses on QUP3 and keeps the QUP1 fuel gauge read-only.

## Rebuild and run

Use Android Clang r584948c (22.0.1), Android Rust 1.93.1 with library sources, bindgen, pahole, QEMU AArch64, dtc/fdtoverlay, kmod and a host C compiler. The build used pahole 1.30 and bindgen 0.71.1. Set `LIBCLANG_PATH` and `RUST_LIB_SRC` for these toolchains. From the kernel checkout, point `MODULES_DIR` at the matching external modules and `OUT_DIR` at a separate build directory.

```sh
export KERNEL_DIR="$PWD"
export MODULES_DIR="$(realpath ../android_kernel_xiaomi_sm8850-modules)"
export OUT_DIR="$PWD/../out-myron-618"
export RUSTC_BOOTSTRAP=1 KBUILD_BUILD_VERSION=32
bash tools/testing/myron-android/build-verified.sh
```

The script builds the kernel and complete external modules with modpost, checks the final config, and runs the host driver regressions and a signed-module QEMU guest. The guest checks signature enforcement, the QRTR socket, shared memory, touch input, fuel gauge loss and recovery, and WLAN probing with no endpoint. It resolves the dependencies of the module roots in `tests/vm-hardware-modules.txt`.

## Verify the images and firmware

To repeat the module test on the release bytes, extract the arm64 Image from Android boot v4 and `lib/modules` from the EROFS vendor_dlkm image. Run from the kernel checkout:

```sh
d=tools/testing/myron-android/tests
python3 "$d/test_vm.py" --out "$OUT_DIR/kernel" --ext "$OUT_DIR/external" \
    --fixtures "$OUT_DIR/vm-fixtures" --modules "$d/vm-hardware-modules.txt" \
    --image /path/to/extracted/Image --signed-dir /path/to/extracted/lib/modules --log "$OUT_DIR/qemu-images.log"
python3 "$d/check_boards.py" /path/to/vendor_boot.img /path/to/dtbo.img "$d/known-boards.json" --keep-merged /path/to/merged/boards
python3 "$d/check_hardware.py" /path/to/merged/boards --firmware /path/to/firmware \
    --tfa /path/to/tfa98xx.cnt --rmt-storage /path/to/rmt_storage --pm-service /path/to/pm-service \
    --options tools/testing/myron-android/profiles/hardware/vendor_dlkm/lib/modules/modules.options
python3 "$d/test_mdt_firmware.py" "$PWD" /path/to/merged/boards/0.dtb /path/to/firmware
```

The board directory holds all eight numbered merged DTBs. The firmware directory combines the matching ROM's modem and modemfirmware image directories. The checks verify board hashes and suppliers, the Peach P11U board file, IPA 5.5 firmware, TFA container and the userspace device interfaces. The real MDT loader runs against split ADSP and modem images with a mock secure monitor. On-device authentication and radio or audio behavior require the actual hardware.
