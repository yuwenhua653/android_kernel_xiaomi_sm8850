# Native wired integration candidate

Merge `arch/arm64/configs/vendor/myron_6_18_native-wired.config` after the
hardware fragment. Rebuild the kernel, **all** hardware modules and recovery
modules with the same configuration and signing key. In particular rebuild
`i2c_msm_geni` and `msm_gpi`; the old gauge-only QUP1 provider rejects CP
transactions even if the native policy modules are added.

Build the separate `qcom/myron-native-wired.dtbo` target with
`MYRON_NATIVE_WIRED=y`, and apply it after the existing Myron board overlay.
It withdraws wireless policy nodes and their readiness prerequisite without
changing wired limits, JEITA tables, ADC or connector protection. Keep the
r5 WLAN reservations. The ordinary board overlay is unchanged.

Remove the two telemetry owners in `modules.remove` from both the staged
modules and load/options metadata. Add the names in `modules.add` through
modprobe/depmod dependency resolution, retaining the remaining hardware
providers, including `myron_adc5_gen4` and `qti_pmic_glink`. The readonly
client cannot coexist with the native PMIC GLink owner, and the independent
gauge cannot coexist with native BQ27Z561 on the same I2C address.

This source profile is not a flash package. Current validation covers ARM64
objects and host regressions, not a final image/module ABI/signature graph
or a phone. Camera remains quarantined in the deployed v48 images until its
clock/CRM path can be tested with a matched kernel. mi_fp restores the kernel
ABI; trusted-app initialization, enrollment and authentication still need a
handset test. No driver reports fabricated biometric success.

The mi_fp source is ported from this repository's `myron/native-kbuild`
commit `23e07c3b630e3ebf252a55485d5eb49f6cb9fa66`, rather than a driver with
a different userspace ABI. The port checks power/IPC setup failures, reserves
all three character-device minors, fixes the IPC read byte count and bounds
netlink messages. It keeps Myron's touch-IC INTR2 routing.

Validation on 2026-12-09:

* Clang 19 ARM64 compilation with warnings treated as errors: mi_fp, CRM v2,
  and all 49 MCA module compilation units in the full native profile.
  These are object builds, without final modpost or image linkage. The
  qualification configuration disables Rust, CFI, modversions, BTF and
  module signatures; it must not be substituted for the handset configuration.
* All 69 host driver regression groups pass, including charge-interface
  ownership, quick-charge worker shutdown, fingerprint power/read errors,
  and CRM timeout, asynchronous ACK, late ACK and wrong-IRQ handling.
* All 19 explicit wired configuration choices survive olddefconfig (hidden
  disabled options may be omitted from the generated config).
* The wired overlay applies to all eight Canoe/Canoep base variants after
  a source-composed Myron/SDE/panel overlay. The checker compares every node
  and property and permits only the four wireless-property changes. This is
  not a validation of a packaged r5 DTBO image or all peripheral overlays.

To check the overlay against prepared board inputs:

```sh
python3 tools/testing/myron-android/tests/check_native_wired_boards.py \
  --board-overlay "$BOARD_DTBO" --wired-overlay "$WIRED_DTBO" "$BASE_DIR"/*.dtb
```

The follow-up adds buck/business teardown, stoppable event processing,
queue exclusion during teardown, checked callback publication, single-owner
power-supply lifetimes and camera HW-vote rollback. The expanded host suite
has 73 groups, and the changed MCA and camera objects build for ARM64.

Remaining gates: final module linkage and matched-image checks, followed by
handset charging/thermal tests and teardown under real PMIC link loss. Reverse
charging and the wireless paths are not qualified by this wired profile.
The CRM change returns a real error instead of panicking and does not recycle
an unacknowledged request; it does not establish why the handset's original
camera transaction lacked an ACK. Keep camera quarantine until a matched
kernel test supplies that result. The 5–6 W report is not resolved by a host
test: adapter authentication, PPS requests, CP enable and thermal limiting
must be observed on the phone with the newly built native stack.

CAMCC runtime follow-up: the port now restores the native MM/MX/MXC
RETENTION floor and cam-to-DDR access bandwidth before enabling the
interface clock. The expanded suite has 75 passing groups; five affected
clock-controller objects plus CRM v2 compile for ARM64. This fixes a
source-level omission, not a proven handset ACK failure. Timeout logs now
put request/IRQ state ahead of the larger dump for the next matched test.
