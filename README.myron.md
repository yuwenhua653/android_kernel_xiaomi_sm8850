# Redmi K90 Pro Max (myron) · Android common kernel 6.18

This branch targets the SM8850/Canoe phone running Evolution X. The source root uses Android common tag `android17-6.18-2026-09_r17` (Linux 6.18.32, `b1e96f99cc54fce82ed2e4f3ddc909e5e25fa5a3`). The board data and calibration tables come from the myron 6.12.118 kernel at `fdd7d9b99d979fc26e762525ab99f8992f0dd4dd`.

| Companion source | Revision tested with this port |
| --- | --- |
| [Kernel modules](https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850-modules/tree/myron-6.18) | `ce2318ff8afd45a42c28686986062e192375febf` |
| [Device trees](https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850-devicetrees/tree/myron-6.18) | `2e8cc326c8979e37aee357527a0b7d630fb0b5f9` |

## Check out the three repositories

The Android kernel makefiles use these sibling directory names. Run the build commands below from `sm8850`.

```bash
git clone --depth=1 --branch myron-6.18 https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850.git sm8850
git clone --depth=1 --branch myron-6.18 https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850-modules.git sm8850-modules
git clone --depth=1 --branch myron-6.18 https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850-devicetrees.git sm8850-devicetrees
cd sm8850
```

## Build the initial drivers

Use the Android Clang `r584948c` `bin/` directory on `PATH`. The tested compiler identifies itself as Android Clang 22.0.1. Run the following from the kernel root on Linux with normal arm64 kernel host build dependencies installed. Use an absolute output directory outside the source tree.

```bash
export ARCH=arm64 LLVM=1
out="$PWD/../out-myron-gki"
mkdir -p "$out"
make O="$out" gki_defconfig
scripts/kconfig/merge_config.sh -m -O "$out" "$out/.config" arch/arm64/configs/vendor/myron-early.config
make O="$out" olddefconfig
make -j"$(nproc)" O="$out" drivers/clk/qcom/tcsrcc-canoe.o \
    drivers/pinctrl/qcom/pinctrl-canoe.o drivers/phy/qualcomm/phy-qcom-ufs.o \
    drivers/phy/qualcomm/phy-qcom-ufs-qmp-v4-canoe.o
make -j"$(nproc)" O="$out" dtbs
```

For a complete arm64 link and module symbol check under a reduced configuration, use a separate directory. Set `modules` to the absolute path to the companion modules checkout.

```bash
export ARCH=arm64 LLVM=1
out="$PWD/../out-myron-smoke"
modules="$PWD/../sm8850-modules"
mkdir -p "$out"
cat arch/arm64/configs/vendor/myron-{smoke,early}.config > "$out/bringup.config"
make O="$out" KCONFIG_ALLCONFIG="$out/bringup.config" allnoconfig
make -j"$(nproc)" O="$out" Image modules
make O="$out" M="$modules/qcom/opensource/data-kernel/drivers/smem-mailbox" modules
```

## Recovery bring-up status

The initial four in-tree drivers cover TCSR reference clock gates, basic TLMM pin mux/GPIO/interrupts, the downstream UFS PHY support module and Canoe QMP v4 PHY calibration for HS gears 4 and 5. The generic host passes actual gear numbers at `phy_set_mode_ext()`. The PHY acquires the reset during initialization because the UFS host provides that reset. The device tree retains the fifteen reserved GPIO lines through `gpio-reserved-ranges`.

The reduced kernel links `Image`, all four modules and the companion SMEM mailbox module. The GKI configuration with the board fragment compiles the four board driver objects. Native Kbuild with the two sibling checkouts compiles the 8 base trees and 24 overlays. All 32 outputs match the independent reference build using the 6.12 binding headers byte for byte. The ROM’s existing `kernel/source_dt.py` and `dt-profile.json` at device revision `83bb1e170ff8755205bb436ca21ca4967002fc41` assembled both `dtb.img` and `dtbo.img` and passed all eight merged-variant structural checks. Each final variant retains all fifteen reserved GPIOs and the enabled Canoe UFS PHY with its nine input clocks. These are host build checks. The first phone milestone is a recovery cold boot with USB ADB, a 6.18 release string and read access to the `super` partition. The main GCC clock controller, its UFS power domains, the remaining RPMh/interconnect providers and the UFS host/ICE path still need integration before a device test. Downstream TLMM wake extensions and daily-use GPU, radio and camera support also need device qualification.

The RPMh RSC layout is an early storage dependency. The board describes the apps accelerator in `drv@2/channel@0` with a fifth transaction command set (`FAST_PATH_TCS`), while the stock ACK parser reads a four-type table on the controller node. The Canoe layout and register stride must be handled before relying on RPMh clock and voltage votes.
