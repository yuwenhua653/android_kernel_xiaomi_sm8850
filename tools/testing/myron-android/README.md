# Redmi K90 Pro Max Android driver checks

These tests exercise the SM8850/Canoe Linux 6.18 port with the companion modules checkout on its `myron-6.18` branch. The driver checkpoint used kernel tree `4985afb0660ee5c17c3cfc57adce7b19a807f67c`, modules tree `2f219bfdfd463786b73f68f7c14a6a167a87068e` and device-tree commit `4f509d86dd21f05119c789dda9bd4b57f6ef3e7b`.

## Phone baseline

The tested v30 setup paired the v29 `#29` kernel with the v30 vendor module image on slot A. It displayed battery charge, ran with the screen on for two minutes, and woke after approximately 40 seconds with the screen off. The v29 kernel tree was `4bfec79484ae2887441437130bc40e20cc9d92ef` and the companion module tree was `615c38a681b09922e560d359bdded0a630d09007`. The observed v29 reboot reason was generic.

The [v30 profile](profiles/v30/vendor_dlkm) contains the 27-entry boot loader list and the three read-only configuration inputs used by the desktop bring-up kernel. The PAS driver is absent from that list. The audio stub and sensor configuration let Android complete startup. Physical audio requires a working DSP, sound card and codec routing.

## Reproduce the offline checks

Set up Android Clang r584948c (22.0.1), Android Rust 1.93.1 with its library sources, bindgen, pahole, QEMU AArch64, dtc/fdtoverlay, kmod, a host C compiler and the usual Linux kernel host build dependencies. The offline build used pahole 1.30 and bindgen 0.71.1. The v29 baseline config records bindgen 0.72.0. Set `LIBCLANG_PATH` and `RUST_LIB_SRC` to the corresponding compiler library and Rust source directories.

From the kernel checkout with the companion `sm8850-modules` directory alongside it:

```sh
export KERNEL_DIR="$PWD"
export MODULES_DIR="$(realpath ../sm8850-modules)"
export OUT_DIR="$PWD/../out-myron-618"
export RUSTC_BOOTSTRAP=1
bash tools/testing/myron-android/build-verified.sh
bash tools/testing/myron-android/check-network-build.sh
```

`build-verified.sh` merges the board hardware fragment with the baseline config and builds the arm64 Image and modules. It checks the selected dependencies and the Canoe PAS DT aliases and exercises display timing, DSP start and shutdown, audio DMA-BUF ownership, pin-controller wake settings and GPU power management. The QEMU guest rejects an unsigned module, loads 38 signed modules, opens a QRTR socket, exercises Android shared memory and verifies touch and gauge error recovery over simulated SPI and I²C. The 38-entry list in `tests/vm-modules.txt` is the QEMU input. The newly built modules are signed for that test kernel.

`check-network-build.sh` tries to link the complete CNSS, IPA and RMNET modules and returns a failure when any build fails. At this checkpoint CNSS lacks the Canoe PCIe host interface and IOMMU fault callback. IPA lacks the Qualcomm IOMMU and ramdump interfaces. RMNET fails modpost on missing IPA exports. SIM registration and real audio playback also await hardware support. Individual passing tests do not establish these functions on the phone.

The device-tree check remerges all eight stock base DTBs with the retained stock DTBO and checks each result against the known SHA-256.

```sh
python3 tools/testing/myron-android/tests/check_boards.py \
    /path/to/vendor_boot.img /path/to/dtbo.img \
    tools/testing/myron-android/tests/known-boards.json
```
