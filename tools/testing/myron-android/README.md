# Redmi K90 Pro Max Linux 6.18 driver checks

The two companion repositories use the `myron-6.18` branch. The hardware profile targets the AOSP vendor stack for SM8850/Canoe. The v30 desktop baseline paired the v29 `#29` kernel with the [v30 profile](profiles/v30/vendor_dlkm). It displayed the desktop and battery level, stayed on for two minutes, and woke after about 40 seconds with the display off.

On the K90 Pro Max, the v32 package stayed on the text console and ADB did not appear. The last active driver on the handset is unknown. The PCIe changes after v32 have been tested offline. The v34 handset capture showed Wi-Fi disabled before and after toggling it. The v35 candidate includes matched v30 rollback images in `restore/`.

## Hardware profile

The [hardware profile](profiles/hardware/vendor_dlkm) enables the real audio HAL and the three TFA98xx speaker links. Its v35 92-module load list includes all 27 v30 modules, the Peach CNSS/qcacld station driver and its QRTR/MHI transport, IPA/RMNET, the modem, ADSP and CDSP transports, the three speaker links, Bluetooth high-speed UART and power, and the camera request manager and its suppliers. Keep both images from one build together. Wi-Fi association, SIM registration/mobile data, and actual speaker output still require a phone.

The kernel uses the stock PCIe ITS/MSI and SMMU mappings. The WLAN client binds after its CNSS supplier. The modem uses a 4 MiB RMTFS UIO mapping and a dedicated below-4-GiB allocation for PAS metadata. The kernel starts the ADSP and exposes the modem through remoteproc to the vendor power-management service. The I²C controller admits the three speaker addresses on QUP3 and keeps the QUP1 fuel gauge read-only.

The complete camera module links 145 objects. Its clock provider uses the Canoe CRM frequency table, distinct average and peak bandwidth votes, three software power states, and dedicated PLL calibration voltage. The trusted-camera path uses the CSF 2.5.0/2.5.1 protocol, the board's Gunyah queue, and 64-bit SCM ownership masks for VMIDs 45 and 49. Ordinary preview buffers use the native system and display DMA heaps. Protected buffers allocated by this camera driver can be passed by file descriptor. An unrelated exporter cannot supply a trusted mapping through this implementation. Legacy protected CSF and EVA no-pixel allocations need a compatible memory provider.

The mainline myron port documents tested WCN7860 Wi-Fi, b3e Bluetooth NVM, modem calls, two speakers and three microphones. Its camera and third speaker are listed as unfinished. Android uses the stock Peach qcacld and vendor HALs. The comparison used the same-board firmware list, the sheng 6.18.39 driver port, and Qualcomm's 6.18.63 CAMSS and power-domain implementations. [myron board firmware](https://github.com/Freak21227/myron-linux-mainline/blob/85b7f0134583019027da2d18a2fd16ba6ac49f45/firmware/README.md) · [sheng kernel](https://github.com/peiyuesheng666/android_kernel_xiaomi_sheng/tree/af73671210501b4c66765e1e0551af81e40a6e34) · [Qualcomm kernel](https://github.com/qualcomm-linux/kernel/tree/446058cd9f670b3e4650cef81dbe209c5d1c474c)

## Rebuild and run

Use Android Clang r584948c (22.0.1), Android Rust 1.93.1 with library sources, bindgen, pahole, QEMU AArch64, dtc/fdtoverlay, kmod and a host C compiler. The build used pahole 1.30 and bindgen 0.71.1. Set `LIBCLANG_PATH` and `RUST_LIB_SRC` for these toolchains. From the kernel checkout, point `MODULES_DIR` at the matching external modules and `OUT_DIR` at a separate build directory.

```sh
export KERNEL_DIR="$PWD"
export MODULES_DIR="$(realpath ../android_kernel_xiaomi_sm8850-modules)"
export OUT_DIR="$PWD/../out-myron-618"
export RUSTC_BOOTSTRAP=1 KBUILD_BUILD_VERSION=35
bash tools/testing/myron-android/build-verified.sh
```

The script builds the kernel and complete external modules with modpost, checks the final config, and runs the host driver regressions and a signed-module QEMU guest. The guest checks signature enforcement, the QRTR socket, shared memory, touch input, fuel gauge loss and recovery, and WLAN probing with no endpoint. It also checks the client API before the Qualcomm PCIe controller is ready and the handling of an unrelated PCIe Root Port. It resolves the dependencies of the module roots in `tests/vm-hardware-modules.txt`. The host test runs the driver's CESTA initialization against a register write recorder with the Canoe sequencer program, tests missing suppliers and checks resume. Physical PCIe link training and the Android boot sequence require the handset.

## Verify the images and firmware

To repeat the module test on the release bytes, extract the arm64 Image from Android boot v4 and `lib/modules` from the EROFS vendor_dlkm image. Run from the kernel checkout:

```sh
d=tools/testing/myron-android/tests
python3 "$d/check_boards.py" /path/to/vendor_boot.img /path/to/dtbo.img "$d/known-boards.json" --keep-merged /path/to/merged/boards
python3 "$d/run.py" "$PWD" "$MODULES_DIR" --boot-dtb /path/to/merged/boards/0.dtb
python3 "$d/test_vm.py" --out "$OUT_DIR/kernel" --ext "$OUT_DIR/external" \
    --fixtures "$OUT_DIR/vm-fixtures" --modules "$d/vm-hardware-modules.txt" \
    --image /path/to/extracted/Image --signed-dir /path/to/extracted/lib/modules \
    --boot-dtb /path/to/merged/boards/0.dtb --log "$OUT_DIR/qemu-images.log"
python3 "$d/test_boot_groups.py" --out "$OUT_DIR/kernel" --ext "$OUT_DIR/external" \
    --image /path/to/extracted/Image --signed-dir /path/to/extracted/lib/modules \
    --fixtures "$OUT_DIR/vm-fixtures" --boot-dtb /path/to/merged/boards/0.dtb --log-dir "$OUT_DIR/boot-groups"
python3 "$d/check_hardware.py" /path/to/merged/boards --firmware /path/to/firmware \
    --bluetooth /path/to/bluetooth/image --tfa /path/to/tfa98xx.cnt --rmt-storage /path/to/rmt_storage --pm-service /path/to/pm-service \
    --options tools/testing/myron-android/profiles/hardware/vendor_dlkm/lib/modules/modules.options
python3 "$d/test_mdt_firmware.py" "$PWD" /path/to/merged/boards/0.dtb /path/to/firmware
```

The board directory holds all eight numbered merged DTBs. The firmware directory combines the matching ROM's modem and modemfirmware image directories. The checks verify board hashes and suppliers, the Peach P11U board file, IPA 5.5 firmware, TFA container and the userspace device interfaces. The real MDT loader runs against split ADSP, modem and CDSP images with a mock secure monitor. On-device authentication and radio or audio behavior require the actual hardware.

The group test boots desktop, WLAN, Bluetooth, modem, audio and camera-supplier groups on the same Image. Each includes the v30 module names rebuilt for the current kernel. The WLAN group pulls in IPA through qcacld. The modem and audio groups share the PAS driver. The test verifies that the union covers the signed image and keeps the original load order for each subset. The camera group checks 12 IFE-to-DDR paths, 18 BCM vote groups, and registration of CAMCC, MMRM, the trusted-camera sender and the request manager. The host exercises secure-buffer ownership transfer, failure rollback and reclamation.

For a Wi-Fi-only device trial, pair the v30 `vendor_dlkm/etc` files with
`profiles/wlan/vendor_dlkm/lib/modules/modules.load`. The list contains the
desktop modules and the Peach dependencies. The v34 image omitted the QRTR
transport for the MHI IPCR firmware channel. The guest now checks that a
Peach profile registers the MHI transport driver, and the host checks the
signed module's IPCR alias. Run the extracted-image test with
that image's own `modules.load`. The guest reads the running Canoe driver's
fabric tables and checks PCIe node 4003 through DDR node 4512, the IPA clock,
and the six BCM resource indices. The host checks the five CRM power states
and failure propagation. The full hardware profile exercises PAS and physical
audio separately.

Before packaging a candidate for all five hardware functions, run the full
hardware inventory on the Image and files extracted from vendor_dlkm:

```sh
python3 "$d/check_hardware_release.py" --out "$OUT_DIR/kernel" --image /path/to/extracted/Image \
    --signed-dir /path/to/extracted/lib/modules --properties /path/to/extracted/etc/build.prop
```

A nonzero exit lists missing hardware dependencies. Run this check together
with the eight board and firmware checks and signed guest tests above. QEMU
exercises module loading and driver registration. Real RF, the secure DSPs,
audio playback and camera streaming require the phone.
