# Native wired integration candidate

Merge `arch/arm64/configs/vendor/myron_6_18_native-wired.config` after the
hardware fragment. Rebuild the kernel, all hardware modules and recovery
modules with the same configuration and signing key. In particular rebuild
`i2c_msm_geni` and `msm_gpi`; the old gauge-only QUP1 provider rejects CP
transactions even if native policy modules are added.

Build the separate `qcom/myron-native-wired.dtbo` target with
`MYRON_NATIVE_WIRED=y`, and apply it after the existing Myron board overlay.
It withdraws wireless policy nodes and their readiness prerequisite without
changing wired limits, JEITA tables, ADC or connector protection. Keep the
r5 WLAN reservations. The ordinary board overlay is unchanged.

Remove the telemetry owners in `modules.remove` from staged modules and
load/options metadata. Add `modules.add` through dependency resolution,
retaining other hardware providers including `myron_adc5_gen4` and
`qti_pmic_glink`. The readonly client cannot coexist with the native PMIC
GLink owner; the independent gauge cannot coexist with native BQ27Z561 at
the same I2C address. Firmware programming remains disabled.

## Completed qualification, 2026-12-09

Source: `ab45d04ed1ba760ac1afbe1d2be8ca9832da8798`.
Build recipe: `39bd7b88020e63feaa7ad2b8fb1770b8ab148ab3` in
`yuwenhua653/oppo_oplus_realme_sm8850`, branch `codex/myron-native-qual`.
Run: https://github.com/yuwenhua653/oppo_oplus_realme_sm8850/actions/runs/48272375976

* Complete kernel and native in-tree modules compiled and linked with the
  production Clang 22 toolchain. Explicit wired choices and unchanged
  baseline configuration passed, including Rust, CFI, modversions, BTF and
  module signing. Earlier Clang 19 object-only checks are superseded for
  this native graph by the full production-configuration result.
* All host driver regressions passed, including error-preserving SMEM
  acquisition retries after provider readiness. Returning EPROBE_DEFER from
  module_init had failed the preceding run because it has no probe retry.
* Sixty native providers and dependencies passed 2635 imported symbol CRC
  checks and signed insertion in both Canoe and Canoep QEMU fixtures, with
  the unsigned negative control rejected. This validates registration and
  linkage, not physical PMIC/CP/biometric operation.
* Applying the wired overlay after the actual retained r5 overlay to all
  eight base DTBs passed every-node/property comparison. Only support-wls
  and the three wireless policy status properties changed. The enabled
  BQ27Z561 0x55, SC8585 0x6e and HL7603 0x77 share the guarded QUP1 bus.
  Fingerprint remains on GPIO99/INTR2, netlink25 and the L9B 3.3-V supply.

Retained r5 DTBO SHA256:
`2948e7c3765ba0b792dcb1fa93f1f1dd6bf9a9fccd05418263e5ad713f843046`.
Vendor boot SHA256:
`9b98a31c4165f52037f278afe92cc87acbb61d9585ff2d407048d5888fdd1512`.
Wired overlay source: devicetrees commit
`f2ab3d6779fdd14b5719e041005460577dc0cd4f`.

To reproduce the retained-board property checks:

```sh
python3 tools/testing/myron-android/tests/check_native_wired_boards.py \
  --board-overlay "$R5_OVERLAY" --wired-overlay "$WIRED_DTBO" "$BASE_DIR"/*.dtb
```

## Remaining integration and physical gates

This profile and its qualification artifact are not a flash package. The
qualification build does not export kernel images or standalone replacement
modules. Rebuild the complete external hardware provider graph against this
configuration, then assemble and read back matched boot, recovery and DLKM
images plus the retained r5/wired DTBO combination. Check dependency ordering,
module options, signatures, AVB/FEC, capacity, metadata and final-image loads.

The v50 camera test package uses the v48 charging configuration and does not
enable this native stack or mi_fp. Its CAMNOC parent and SMMU observer fixes
still require a camera handset result. Do not mix v50 modules with a native
configuration build or treat the native qualification archive as an update.

The mi_fp source was ported from this repository's `myron/native-kbuild`
commit `23e07c3b630e3ebf252a55485d5eb49f6cb9fa66`. It checks power/IPC setup
failures, reserves all three character-device minors, fixes the IPC read
byte count and bounds netlink messages while retaining Myron's touch-IC
INTR2 routing. Trusted-app startup, enrollment and authentication require a
handset test; no fabricated biometric success is reported.

A successful native graph load does not resolve the reported 5-6 W charging
rate. Observe adapter authentication, PPS requests, CP enable, current and
thermal limits on the handset after matched-image qualification. Verify
shutdown and PMIC link-loss teardown under real conditions. Reverse charging
and wireless charging are not qualified by this wired profile.
