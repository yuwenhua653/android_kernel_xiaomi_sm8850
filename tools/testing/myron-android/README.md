# Redmi K90 Pro Max Linux 6.18 driver checks

## Camera controller runtime dependencies (2026-12-09)

Comparison against the native 6.12 tree at
`23e07c3b630e3ebf252a55485d5eb49f6cb9fa66` found a missing runtime-PM
sequence in the 6.18 CAMCC port. Native `qcom_cc_runtime_resume()` votes
regulator level 1 (RETENTION on this tree), requests peak interconnect
bandwidth 1, then enables the interface clock. The port only used
`pm_clk_resume()`. A TITAN GDSC vote does not cover accesses before the
functional power domain is enabled, and clock Fmax votes do not represent
controller register access after handoff.

CAMCC now obtains the named `cam-to-ddr` path, keeps an independent
RETENTION floor on MM/MX/MXC while runtime-active, and explicitly prepares
and enables `iface` after voltage and bandwidth succeed. The access floor
is aggregated with functional/handoff votes, so it cannot lower a live
clock's corner. Resume unwinds in reverse order; failed suspend restores
the active prerequisites and returns the original failure. Explicit clock
acquisition also propagates supplier deferral instead of retaining an
error entry in the PM-clock list. PLL operation tables are initialized
before the voltage wrappers copy them.

CRM timeout output now records the failed request and its IRQ enable,
pending and in-progress snapshot before the full register dump. It leaves
the outstanding transaction protected; a timeout does not claim success
or permit unsafe slot reuse.

Validation: 75 host regression groups pass, including runtime access
ordering, partial rail failures, Fmax/handoff aggregation and suspend
rollback. ARM64 WERROR object compilation passes for CAMCC, GCC, DISPCC,
GPUCC, CAMBISTMCLKCC and CRM v2. These are object builds under the existing
qualification configuration, not full image/module-linkage validation.

The runtime sequence omission is confirmed in source; its causal role in
the original handset CRM timeout remains unconfirmed. Recovered v47
unblock captures were taken with the camera quarantined and do not contain
that original request/IRQ snapshot. Keep the deployed camera quarantine
until a matched kernel test establishes ACK and camera bring-up behavior.
Charging and fingerprint handset validation remain outstanding under the
native-wired profile; this change does not establish either as working.

## Wired teardown and camera enable rollback (2026-12-09)

Camera module pairing: `android_kernel_xiaomi_sm8850-modules` commit
`ebc03b6955a4b0b6184f67c31915c54ba5911e76` (`myron-6.18`).

The native buck policy now initializes all nine work items before publishing
callbacks, checks each registration, retains per-device callback data and
withdraws providers before draining work. All its queue paths share a stop
gate, including the dedicated MCA queue and monitor rescheduling. Detach
stable votables rather than freeing objects cached by consumers. Stop the
owned buck/ADC paths after the workers drain, attempt ADC cleanup even when
the charging stop fails, and permit a later cleanup call to retry failed
stops. A duplicate probe that never acquired controls cannot stop the owner.

The business-charger thread is retained and stoppable. Both shutdown and
remove close the event/work gates, unregister six notifier subscriptions,
withdraw sysfs/debugfs/log callbacks, join the thread, drain six delayed
works and free pending events. Failed probe stages use the same cleanup.
USB/wireless supplies have one explicit registration owner, avoiding the old
manual-unregister/devres double release. Battery notifications use temporary
references. Debugfs groups track their owner and release partial creations.

The matching camera module change restores the previous CESTA hardware votes
if a hardware vote, channel commit, subsequent software vote or CCF prepare
fails after hardware voting was attempted. It preserves the original error, reports failed
rollback and only advances the OPP level after successful clock enable.
Clock indices and negative vote levels are bounded before indexing arrays.
This does not identify the cause of the original CRM ACK timeout; camera
quarantine in the deployed profile is retained.

Validation: 73 host regression groups pass, including fault-injected buck and
business teardown, partial debugfs publication and camera-clock rollback.
ARM64 WERROR object builds pass for native MCA, mi_fp, CRM v2, Canoe CAMCC and
the changed camera utility. This is still compile-only qualification with
the configuration limits listed in the native-wired profile; final modpost,
matched partition images, power-cycle/charger tests and biometric operation
are not qualified by these results. No new flash package is included.

## Native wired, fingerprint and CRM candidate (2026-12-09)

The opt-in [native-wired profile](profiles/native-wired/README.md) replaces
the v48 telemetry owners with the native wired stack and restores Xiaomi's
mi_fp kernel interface. Its companion device-tree overlay removes the
wireless-policy readiness dependency while preserving wired and thermal
limits. Quick-charge removal now withdraws callbacks and drains its workers.
CRM active requests no longer panic on timeout or reuse an unacknowledged
slot, and asynchronous completions retire their slot correctly.

ARM64 object builds, 69 host regressions, wired Kconfig resolution and the
eight-base overlay property checks pass. No new matched boot/vendor_dlkm
image or handset result is included. See the profile for the remaining
charging lifecycle and camera qualification gates; deployed v48 is unchanged.

## v48 charging follow-up (2026-12-09)

The handset reaches Android and Health discovers the `usb` supply at the
native `mca_business_charger` parent. The six core MCA GETs receive successful
replies. The unclaimed owner `0x800a`, opcode `0x53` messages belong to
`PMIC_LOGS_SOCCP_APPS`, not the client's charging-query channel. These facts
qualify reporting and transport; they do not qualify fast charging.

The deployed v48 inventory retains `myron_mca_readonly` and the independent
`myron_bq27z561` gauge. It does not load `mca_adsp_glink`,
`mca_qcom_subpmic_proxy`, `qcom_adsp_pd_protocol`, `mca_strategy_buckchg`,
`mca_buckchg_jeita` or `mca_strategy_quickchg`. The corresponding MCA devices
have no bound driver in the capture. The native quick-charge source performs
adapter voltage/current requests and CP control; that code is not executing
in this profile. A reported 5–6 W measurement therefore must not be marked
as successful fast-charge adaptation merely because Android shows charging.
The capture does not establish the exact negotiated contract at the meter.

Native integration also requires replacing the independent gauge/readonly
clients, selecting the native shared-I2C path for the actual CP and boost
addresses, and bringing up JEITA/ADC/connector protection. Appending policy
modules to the current load list does not satisfy these dependencies. The
business-charger PMIC-ready worker also waits for wireless strategy readiness
when the board's `support-wls` is set; a wired-only trial must explicitly
account for that dependency. The existing native fragment remains a
qualification profile, not a qualified handset image.

The optional readonly PPS diagnostic table had three old generic-map IDs:

| GET | Previous ID | Myron native provider ID |
| --- | --- | --- |
| Maximum PPS current | `0x21013` | `0x21014` |
| Maximum APDO value | `0x21014` | `0x21015` |
| PPS status | `0x21019` | `0x2101a` |

The native map includes keep-PDO at `0x2100b`; `0x21019` is its fixed-voltage
selector. Correct the optional table to match the existing Myron native
provider. This is a GET-only diagnostics correction, not a voltage-setting
change or a fix for the missing native charging stack. Extra diagnostics
remain opt-in and are absent from the v48 module options.

The `pd_telemetry` regression compiles the actual native getters and fixed-PD
setter alongside the readonly allowlist. It fails on the old table, verifies
the three IDs and PPS unit decoding after correction, excludes voltage/PPS
selectors from the diagnostic GET list, and checks failed status reads leave
outputs unchanged. The existing telemetry and USB-parent regressions also
pass. This source follow-up has not undergone a new ARM64 build or handset
charge test.

## v46 firmware and kernel pairing (2026-12-08)

The target uses firmware extracted from `OS3.0.306.0.WPMCNXM` and a ROM-built
6.12 OSS `vendor_dlkm`. Use the ROM's module inventory and load rules as
porting inputs, then build the loadable modules and the boot kernel from the
same 6.18 build. Keep the ROM-generated partition properties. The OEM OTA
contains 419 6.12 modules in its vendor ramdisk and 206 in `system_dlkm`.
Check those locations in the actual candidate as well as `vendor_dlkm`.

* The native PMIC proxy now retains an unacknowledged stop request across
  link loss. The next live session must acknowledge it before configuration
  is published as ready. The retry tests cover a lost reply, another link
  reset during acknowledgement and an enable request while stop is pending.
  The ARM64 object and 61 host driver checks pass. Native MCA still requires
  charging and protection qualification on the handset.
* The `OS3.0.306.0.WPMCNXM` checks pin the BT patch and b3e NVM, Peach P11U
  board data and IPA 5.5 firmware to the verified OTA inputs. All six ADSP,
  CDSP and modem MDT entry points fit the retained 6.18 support trees and
  pass the split-firmware loader test with a mock secure monitor. The stock
  TFA container at `/odm/firmware/tfa98xx.cnt` has three amplifiers and ten
  profiles. Ten registrations in `/vendor/etc/audio/vendor_audio_interfaces.xml`
  resolve to ARM64 exports in the accompanying vendor libraries. The stock
  ADSP sensor services, sub-HALs and SoC 660 calibration files also pass.
* Stock `nicmd.rc` requests `rmnet_shs`, `rmnet_perf` and `rmnet_offload`
  through property triggers. Rebuild these three on-demand modules with the
  existing 6.18 RMNET core. The port updates IPv4/IPv6 socket lookup, hrtimer
  setup, and SHS receive callback and frequency-work teardown. SHS leaves
  shared network backlog reclamation to the kernel. The changed composite
  ARM64 objects build with warnings treated as errors. Keep the three modules
  indexed in `modules.dep` and let the ROM's triggers load them.
* The release check resolves import CRCs against the same build's vmlinux
  and the packaged provider order. Its additional module roots reject the
  original 6.12 vendor ramdisk and `system_dlkm` modules in a 6.18 candidate.
  `--audio-profile vendor` accepts the ROM-generated properties and checks
  that the Image has no desktop HAL binds. Build this candidate with
  `MYRON_DESKTOP_TEST=n`. The original QEMU profiles remain available.

Check the retained support trees against the new firmware input set. Set
`SUPPORT` to the retained support validation directory and `STOCK` to the
verified OTA extraction. The combined firmware directory includes files
from `modem` and `modemfirmware`.

```sh
d=tools/testing/myron-android/tests
python3 "$d/check_hardware.py" "$MERGED_BOARDS" --known "$SUPPORT/charge-boards.json" \
    --firmware-rom OS3.0.306.0.WPMCNXM --firmware "$FIRMWARE" --bluetooth "$BT_FIRMWARE" \
    --tfa "$STOCK/odm/firmware/tfa98xx.cnt" --rmt-storage "$STOCK/vendor/bin/rmt_storage" \
    --pm-service "$STOCK/vendor/bin/pm-service" --options "$CANDIDATE/lib/modules/modules.options"
python3 "$d/check_audio_interfaces.py" --native \
    "$STOCK/vendor/etc/audio/vendor_audio_interfaces.xml" "$STOCK/vendor/lib64"
python3 "$d/check_hardware_release.py" --out "$KERNEL_BUILD" --image "$CANDIDATE_IMAGE" \
    --signed-dir "$CANDIDATE/lib/modules" --properties "$CANDIDATE/etc/build.prop" \
    --audio-profile vendor --additional-module-root "$VENDOR_RAMDISK" \
    --additional-module-root "$SYSTEM_DLKM" \
    --on-demand rmnet_shs --on-demand rmnet_perf --on-demand rmnet_offload
```

Pass the on-demand options when the target vendor retains the `nicmd.rc`
rules. The release check includes those modules in the symbol graph after
their boot-loaded providers. They require a load and unload test in the
same-build guest before a handset trial.

The OTA's unmodified DTBs use `qcom,qsmmu-v500` for the application SMMU.
Two of its CanoeP bases lack external symbols needed by the single stock
overlay. The retained merged 6.18 support set is separately checked against
its eight hashes. A new partition set still needs same-build image and
module qualification and the target ROM's actual HAL configuration.

## v45 board/provider completion checkpoint (2026-12-07)

This checkpoint preserves the v40 desktop kernel configuration and the
retained v42 support images. The v40 handset capture establishes desktop,
ADSP/PDR/GLINK activity, FastRPC and four SoundWire controller probes, not a
registered physical ALSA card or working radio, camera or charging. No new
phone image is being released from this checkpoint.

### Source changes

* ASoC no longer mutates template DAI arrays or retains a disabled codec's
  phandle on a deferred probe. Copy CPU, codec and platform components for
  each card instance, retain the parsed phandles for that instance, keep
  named BTFM/display components and select only enabled DT codec variants.
  Prepare the real pin, clock and common-data providers before registering
  the card. All eight board trees select a disabled WCD939x alternative,
  no internal WSA speakers, the existing three TFA amplifiers, Bluetooth
  SoundWire and the PMIH010x haptics provider. The master event framework
  must wait for GPR, LPI, LPASS CDC and LPASS BT-SWR. The paired audio
  changes make failure and partial-provider removal retryable, balance
  core/MCLK votes and keep the SoundWire slave alive across probe deferral.
  SPF accepts only the matching real APM response and releases the DSP
  lock between retries; child devices are not published before APM ready.
* The eight support-image merges describe four `qcom,canoe` and four
  `qcom,canoep` roots. Admit both on the exact QUP4 touch SPI/DMA binding,
  retaining the fixed touch GPII 0. SC96281 is on the dedicated QUP4 SE3
  I2C controller, and previously had no admitted DMA pair. The independent
  native qualification configuration admits only its board-described
  dynamic GPI pair, keeping touch ownership separate. Validate transaction
  shape, GSI completion status and the SC96281's aligned normal-register
  transfers. Wait for both completion events on a receive; failed or
  uncertain DMA stop never releases a potentially active private buffer
  or reports data as fresh. Preserve adjacent register bytes on a partial
  write. Do not enable raw I2C, IC firmware programming or native MCA in
  the desktop configuration, and do not change power/thermal limits.
* Rebuild the current camera composite and its actual MMRM, secure SMMU,
  SYNX and hardware-fence providers. The staged graph requires the new
  camera, touch and audio revisions as well as the previous Wi-Fi,
  QUP2-camera and LPASS revisions; the machine driver has explicit BTFM
  soft prerequisites. No old camera binary can silently satisfy this
  revision check.

The matching audio/camera source commit is
`8f19608db59872180ff932a68da5246dbf068b2e` in the modules repository.

### Offline qualification

* The #45 ARM64 Image and module build completed using Android Clang
  r584948c and the exact v40 config, with only the original four new
  disabled optional-power symbols. Merging the separate native fragment
  and running `olddefconfig` enables SC96281's new I2C path without the
  independent gauge, readonly MCA, raw I2C or firmware-programming options.
* 61 extracted-driver host regression groups pass. New tests exercise
  ASoC allocation/ref ownership and codec selection, partial SSR detach,
  SoundWire clock vote rollback, APM response matching, QUP4 channel
  isolation and SC96281 boundary/failed-DMA behavior. All 8 retained
  board hashes and actual supplier bindings pass, including SC96281 and
  the four ASoC SSR dependencies.
* The first 99-module dependency graph has 25 rebuilt replacements or
  additions and 8,909 verified import CRCs. QEMU loads all 99 with local
  temporary signatures and the existing enforcement policy, verifies the
  QRTR/shared-memory controls and checks radio, camera, Bluetooth and
  other driver registration on its fixture board. It also detects five
  BTF name-offset mismatches in modules retained from the older build;
  this graph is **not** a release candidate. The exploratory mode can
  reproduce this result with `--allow-mixed-btf`. The default guest gate
  now rejects such mismatches, even if the modules happened to load.
* `FRESH_ALL=1` then rebuilt **all 99 providers**, including the complete
  Peach WLAN, IPA/RMNET, display, KGSL, FastRPC and readonly charging
  modules. All 8,909 imported-symbol CRCs pass again, without retaining
  an old module binary. Two full fixture runs select Canoe and CanoeP
  respectively. Both insert 99/99 signed modules, reject the unsigned
  control, and finish without BTF mismatch diagnostics, an Oops, panic or
  CPU warning. Both exercise FocalTech touch/fault recovery, the virtual
  fuel gauge/read-loss recovery, WCN's four DAIs and card bind/remove/rebind,
  12 camera interconnect routes and 18 BCM vote groups, PCIe supplier
  deferral, IPA dump setup, QRTR, gralloc and camera memory ownership.
  These are actual kernel driver/fixture executions, not Android UI or
  physical radio tests.
* All 49 native MCA modules and the separate native GENI/GPI providers
  build and link. The combined hardware/native graph resolves 148 modules
  and 10,974 import CRCs, with no duplicate providers or cycles, on both
  the initial graph and the fully rebuilt normal graph. It is a source/ABI
  check only, not an actual charge operation. All entries in the retained
  v42 archive's `SHA256SUMS` still verify.

To rebuild all providers without silently reusing the old v42 binaries,
first run `qualify-charging.sh` and then set `FRESH_ALL=1` and `CHARGE_QUAL`
for `qualify-hardware.sh`. The baseline directory supplies just the
expected inventory, load order, options and ABI identity in this mode.
The graph contains the full network, audio, GPU/display and camera builds
and the separate read-only charge providers. It does not contain the
native charge controller. An absent or ambiguous rebuilt object is fatal.

```sh
export KERNEL_BUILD=/path/to/completed/kernel-build MODULES_DIR=/path/to/modules
CHARGE_OUT=/path/to/charge-qualification
DRIVER_OUT=/path/to/external-build
GRAPH=/path/to/new-offline-graph
OUT_DIR="$CHARGE_OUT" bash tools/testing/myron-android/qualify-charging.sh
BASE_MODULES=/path/to/v42/lib/modules OUT_DIR="$DRIVER_OUT" \
    FRESH_ALL=1 CHARGE_QUAL="$CHARGE_OUT" GRAPH_STAGE="$GRAPH" \
    bash tools/testing/myron-android/qualify-hardware.sh
d=tools/testing/myron-android/tests
FIXTURES=/path/to/vm-fixtures
make -C "$KERNEL_BUILD" ARCH=arm64 LLVM=1 MYRON_DESKTOP_TEST=y \
    M="$(realpath "$d/fixtures")" MO="$FIXTURES" modules
python3 "$d/test_vm.py" --out "$KERNEL_BUILD" --ext "$DRIVER_OUT" \
    --modules "$GRAPH/modules.load" --candidate-graph "$GRAPH" --fixtures "$FIXTURES" \
    --boot-dtb /path/to/merged/boards/0.dtb --log /path/to/load.log
python3 "$d/test_vm.py" --out "$KERNEL_BUILD" --ext "$DRIVER_OUT" \
    --modules "$GRAPH/modules.load" --candidate-graph "$GRAPH" --fixtures "$FIXTURES" \
    --fixture-soc canoep --boot-dtb /path/to/merged/boards/4.dtb --log /path/to/load-canoep.log
python3 "$d/check_charge_modules.py" "$KERNEL_BUILD" "$GRAPH" \
    "$CHARGE_OUT/adc" "$CHARGE_OUT/i2c-native" "$CHARGE_OUT/miev" "$CHARGE_OUT/mca" \
    --combined --qup4-i2c "$CHARGE_OUT/qup4-i2c/i2c-qcom-geni.ko" \
    --replace "$CHARGE_OUT/qup4-gpi/gpi.ko" \
    --replace "$CHARGE_OUT/transport/qti_pmic_glink.ko"
```

The virtual board has no physical Canoe PCIe endpoint, RF, DSP, panel,
camera sensor, battery charger or PMIC. Before a new full partition set
can be released, qualify the final signed, assembled images and reconcile
the matching stock vendor HAL/firmware inputs. Physical MHI Mission mode,
Bluetooth enable, native ALSA/PCM and capture, modem/SIM and mobile data,
camera sensor identification and streaming, and real PMIC/thermal/stop
paths remain device tests. The native charge profile stays separate from
the retained desktop policy until those charging/protection gates pass.

## v44 hardware provider source checkpoint (2026-12-07)

Rechecked the real v40 handset capture and the retained v42 EROFS. The
blocking camera supplier is QUP2 at `0x800000`: the package still contained an
older `msm_gpi.ko` identifying its probe as “MYRON28 QUP1 GPI probe”, even
though the current source admitted the camera controller. The two enabled
camera I2C children use the original 5-cell DMA binding, SE0/SE1, 1024 TREs,
and separate GPI/wrapper stream IDs. The new module validates those exact
board properties, allocates only owned channels and unwinds DMA registration
on failure. It identifies successful QUP2 probe/adapter registration and
includes a module revision. QUP4 touchscreen and the existing QUP1/QUP3
profiles retain their original transports.

Peach's PCI endpoint enumerates and requests the correct firmware, but the
recorded MHI start never completed SBL/Mission mode. The original BHI wait
could misinterpret a register-read failure or a noncompletion state as
success. Require the actual BHI completion and the matching BHIE vector
sequence, bound the wait, and service only genuine pending software-control
events during synchronous TME boot. Keep the OEM SBL/AMSS split and MSI
routing; do not synthesize an execution environment. CNSS also checks every
Linux IRQ mapping. The real endpoint references the two reserved IOVA
intervals, leaving 0x88000000–0xafffffff. The 6.18 DMA mask now respects an
explicit 32-bit translated window, and TME firmware buffers and control
rings are checked against the actual DMA aperture before programming device
registers. Errors propagate rather than proceeding with inaccessible buffers.

The audio clock framework clears `clk_hw.init` during registration. The
downstream codec driver must not dereference it in get-parent; use the
existing persistent parent names instead. The codec pinctrl client keeps a
matched device reference, publishes only initialized providers and updates
its active/sleep cache only after the selected state succeeds. Clock
provider removal and partial PRM-vote rollback are accounted for. The
retained desktop image does not contain `btfmcodec`, `bt_fm_swr` or
`leds_qcom_flash`; a hardware candidate must include them and the rebuilt
LPASS, CNSS/MHI and camera bus providers. `tests/check_hardware_revisions.py`
rejects the stale module set. Do not claim physical audio with the desktop
stub policy (`vendor.audio.hal.stubmode=1`).

The optional native wireless receiver class now protects all 80 callback
dispatches with SRCU and requires matching registration ownership. The
SC96281 provider detaches and drains its registered callbacks before
releasing IRQs, work and GPIOs. This changes lifetime management, not the
board's electrical limits, and does not enable firmware programming or
native charge control in the desktop profile.

The previous modem capture already shows the modem remoteproc up, QRTR/QMI
DMS connected and both radio HAL types registered. Android reports
ABSENT,ABSENT. This does not prove a physical SIM or mobile data is working.
The GSI node has a legacy GIC IRQ rather than qcom,num-msi, so the “No MSIs
configured” diagnostic alone is not a reason to change radio initialization.

Qualification performed for this source checkpoint:

* The exact v40 kernel configuration was extracted from the retained boot
  image. `olddefconfig` adds only the four new disabled charging symbols.
* All eight actual vendor_boot/DTBO merges match their recorded hashes;
  QUP ownership, LPASS pin/clock suppliers and the CNSS IOVA reservation
  were checked along with the previous board and charge-sensor checks.
* 55 extracted-driver host tests pass. Updated MHI, QUP, CNSS, LPASS, codec
  and Bluetooth composite objects and the two native wireless sources
  compile with Android Clang r584948c against the actual configuration.
* The old v42 module set fails the new hardware preflight as intended; its
  original image bytes have not been modified.
* The full ARM64 `Image` and modules build completed with the extracted
  configuration. A final incremental build rebuilt MHI and ran modpost.
  The external audio, display, SMEM mailbox, WLAN platform and Bluetooth
  builds linked against the resulting kernel `Module.symvers`.
* `qualify-hardware.sh` passed with 99 modules, 12 freshly built module
  replacements/additions and 8,889 imported symbol CRCs. The graph uses
  the retained v42 modules for unchanged providers; it checks module ABI,
  revision markers and dependency order, not a load/signature test.
* `qualify-charging.sh` also linked all 49 optional native MCA modules,
  without enabling them in the desktop configuration. The independent
  native graph in `check_charge_modules.py` resolved 144 modules and
  10,745 import CRCs, with no duplicate exports or cycles. Its v41 base
  omits the independent gauge and readonly clients and replaces MHI,
  QRTR-MHI, CNSS, the three revised LPASS providers, btpower and PMIC GLink
  with this build's modules. Neither candidate has been loaded on a phone.

The tested code inputs were kernel commit
`e92cd56568708be7751dc1be4f8d92fbabf16a75` and modules commit
`b3e0472d491fa160d62c73d7e31af565ac77a291`. For the native alternative,
use the `restore-v41/vendor_dlkm.img` in the retained v42 archive as the
base, not the desktop candidate's 99-module graph. The charging check
remains a separate source/ABI qualification, not an enabled feature.

The object-level check is reproducible with `qualify-objects.sh`. To
reproduce the kernel/module linking and alternative ABI graph,
run `bash qualify-hardware.sh` with the completed kernel, external modules
tree, and extracted base module directory. It rebuilds the required
providers, checks the new revisions, dependencies and imported symbol CRCs
without writing partition images. A new kernel signing key requires a
matched newly signed release, not mixing old signed files into a new boot.

For rebuilding the environment, the official toolchain archives can be
restored from Android's `platform/prebuilts/clang/host/linux-x86` commit
`4a7d0a5e443c27d8f68fbd46abfab464e1355a69` directory
`clang-r584948c`, and `platform/prebuilts/rust-toolchain/linux-x86` commit
`16d555e47baf081415bdae348e9c86e7f63e57d7` directory `1.93.1`.
The checked compiler is 22.0.1, Android build 15323222; Rust is
1.93.1-dev, build 14933020. See the earlier rebuild instructions.

This is not a new flash package. Real WLAN association, Bluetooth enable,
ALSA card/PCM registration, camera preview, SIM/data and charging remain
hardware qualification gates. Preserve the last desktop baseline and do
not enable the compile-only MCA controller.

## v43 native-provider qualification (2026-12-07)

This is a source qualification checkpoint, not a new flash package.
The v42 image set and configuration have not been replaced; the hashes in
its `SHA256SUMS` still match. Desktop and battery observations on the handset
are from v40, not a handset test of v41, v42 or this candidate.

The native MCA transport now registers the original PMIC and QBG owners
separately, checks response lengths, ownership, opcodes and transaction
sequences, invalidates in-flight requests on a link loss and drains its
callbacks and work before teardown. Native operations no longer report
success solely because a cached USB status or a stale reply exists.
The sub-PMIC client requires a current cable-status reply and coherent
measurements in the current transport session. A failed charge enable
attempts rollback, and failures of sensor/JEITA prerequisites do not block
stop requests. No new firmware programming or charging-limit overrides are
introduced.

The single-pack JEITA path selects the OEM policy from valid temperature
and voltage samples, preserves current hysteresis, applies current and
voltage votes before enabling, and expires readiness when no new qualified
sample arrives. The charge-pump and fuel-gauge changes propagate hardware
errors instead of manufacturing successful samples, unregister their
callbacks and drain work at teardown. Failed voter callbacks remain
retryable. The CP, QC, smart-charging, logger and strategy registries have
matched lifetime handling for these clients. This does not yet qualify all
other native MCA policy providers, multi-pack or wireless charging.

The paired modules tree also changes the LPASS pin controller: declared
clock suppliers must exist before probe completes; runtime-PM errors are
propagated before register access; failed mux changes are not cached; the
configuration loop no longer overwrites its iteration index when setting
the slew register. Existing GPIO register definitions and board clock
bindings are retained. The new unit test covers missing suppliers, an
unsuccessful runtime-PM get and write, and unsigned slew-register values.

Offline results against the #40 kernel:

* 49 native MCA policy/IC modules and the selected transport, ADC/I2C and
  LPASS pin-controller sources build and link.
* 144 modules, 10,727 imported symbol CRCs, no duplicate exports, missing
  declared providers or dependency cycle. This graph includes the rebuilt
  `qti_pmic_glink` and `pinctrl_lpi_dlkm` providers using
  `tests/check_charge_modules.py --replace`.
* 49 host-test groups pass, including native transport, gauge conversion,
  JEITA selection/expiry, the charge-enable gate and LPASS pin control.
* The previously packaged images are unchanged, and no native controller
  has been loaded. These source and ABI checks cannot establish successful
  physical probe or safe charging on the handset.

Remaining integration gates, based on the v40 handset evidence:

| Subsystem | Remaining issue |
| --- | --- |
| Wired charging | Real SOCCP PMIC/QBG replies, fresh thermal and gauge measurements, original stop/protection paths and all active policy-provider lifetimes; then real USB and charging behavior. |
| Wireless charging | Separate native charger/receiver lifecycle and protection validation. |
| Wi-Fi | PCI enumeration and firmware lookup occur, but MHI waits for SBL/Mission mode and times out; verify the OEM firmware transition and transport prerequisites. |
| Bluetooth/audio | LPASS pin-state lookup and actual clock-provider/ADSP/SoundWire binding; physical headset or speaker audio is unverified. |
| Camera | CRM still defers because `qcom,eeprom2` is absent; check the QUP2 bus and EEPROM supplier chain. |
| SIM/data | Actual modem/rpmsg/QRTR services and radio HAL registration. |

Keep the known desktop baseline and original charging ROM available. Do
not activate native MCA or add these unqualified providers to the normal
boot load list merely because the offline compile succeeded.

## v42 charging sensor and native-source qualification (2026-12-07)

The PMK8850 Gen4 ADC port is isolated in `drivers/iio/adc/myron-adc5`.
It is based on Qualcomm's downstream ADC/TM implementation in
[`peiyuesheng666/android_kernel_xiaomi_sheng` at
`cc34f856021fe857c2fd7568fec7291e51e3c7f3`](https://github.com/peiyuesheng666/android_kernel_xiaomi_sheng/tree/cc34f856021fe857c2fd7568fec7291e51e3c7f3/sources/k618/soc/drivers/iio/adc).
The vendor channel selectors, thermistor table and trip semantics are retained.
Gen4 ratio handling uses its own full-scale code. Immediate conversion
completion is separated from SDAM1's threshold-monitor channel zero, ambiguous
timeouts cannot be reported as a new sample, and invalid thermistor values
return errors. The independent provider exposes fresh battery, both connector
and charger temperatures, or an error, never synthetic temperatures.

`tests/check_charge_boards.py` verifies the SHA-256 identities of the actual
v41 vendor_boot/DTBO support images and merges all eight bases. Every merge
has 39 ADC channels, 15 hardware thermal monitors on two SDAMs, the four
original protection-zone mappings and exactly the three shared-QUP1 clients.
Four v1 bases omit a wrapper IOMMU property present on the v2 bases; that
existing variation is recorded, not overwritten with an assumed mapping.

The native qualification profile now admits the OEM gauge/charge-pump/boost
kernel transactions on the matching shared controller only. It retains the
existing GSI lock/unlock transfers, rejects other device/address/transfer
shapes, and stops native use if bus ownership is uncertain. The independent
gauge and read-only MCA module remain mutually exclusive with this native
profile. No userspace raw I2C interface or IC firmware programming is enabled.
The native MCA probes require native sensor availability, the PMIC proxy
requires a real USB-online reply, and enables require live connector readings
and the original protection state. Disable paths are not blocked by sensor
failure. Failed temperature reads stop the active charging paths; user/debug
temperature substitutions and direct protection override are not supported.

Both the separate sensor profile and the compile-only native profile pass
`olddefconfig`. The 49 native MCA modules, native I2C/GPI and ADC build
successfully. `tests/check_charge_modules.py` checks their full alternative
symbol/dependency graph against the #40 kernel without loading native MCA.
The existing signed #40 kernel and all 95 v41 module bytes, arguments and
Android configuration remain intact in the independent sensor checkpoint.
Only `myron_adc5_gen4.ko` is added. The final EROFS/AVB/FEC image passes
ordered and parallel ARM64 module loading with enforcement (96 of 96).
This is an offline recovery/development checkpoint, not a handset-tested
charging release. The guest does not emulate PMK8850 or the real SoCCP path.

Still required before shipping native charging: real PMIC reply and cable
status, thermal/gauge measurements, native provider and workqueue teardown,
JEITA and disconnect/stop-path validation, safe charge-current observation,
and separate wireless charge path qualification. Preserve the desktop,
touchscreen, display, suspend and existing battery reporting until these
gates pass. Wi-Fi, Bluetooth, camera, radio and audio are not claimed fixed
by the charging changes.

## v41 power bring-up checkpoint (2026-12-07)

The v40 handset capture established desktop boot, a real BQ27Z561 battery
sample (6%, 3264 mV, 38.3 C) and discharging status. There was no USB power
supply. The Canoe board uses the vendor `PMIC_RTR_SOCCP_APPS` RPMSG service,
`qcom,qti-pmic-glink` and `mca,adsp_glink`; the mainline PMIC battery-charger
messages are not a substitute for MCA's property protocol. The SOCCP
attachment itself was recorded as successful. Its PMIC channel and successful
GET replies must still be observed on the real board.

The transport profile keeps the exact #40 Image, all 92 original signed
module files and the original Android configuration. It adds only the vendor
PMIC transport, the 6.18 UCSI adaptation (48/528-byte buffers, checked status,
real link-loss handling) and the opt-in fixed-GET MCA USB reporting driver.
The last driver publishes only coherent, fresh firmware measurements, while
the existing independent battery driver continues to report actual gauge
current. It does not issue MCA charging writes or claim charging success.
The packaged modules load in both ordered and parallel ARM64 virtual boots
with signature enforcement; all 8,699 symbol imports match their providers.
The final EROFS image, metadata, AVB tree and FEC were verified. UCSI 1.2 and
2.1 frame compatibility and remote error handling pass the host test.

The MCA native-source adaptation is derived from this repository's
`myron/native-kbuild` commit `23e07c3b630e3ebf252a55485d5eb49f6cb9fa66`.
It compiles 49 native drivers with the 6.18 API, plus MIEV and PMIC transport.
Both new Kconfig fragments survive `olddefconfig`; the native fuel gauge is
mutually exclusive with independent BQ27Z561 telemetry. The native profile
also keeps external IC firmware programming disabled. The MCA modules are
**qualification-only, not loaded or shipped in the transport profile**.
Native charge-pump/boost/gauge I2C transactions are not yet admitted by the
shared-QUP1 telemetry driver. Board-correct ownership/transfer handling,
the original thermal and charge-protection dependencies, and real firmware
responses are required before activating the native controller. This is not
a fast-charge or daily-use release. See `qualify-charging.sh` for the offline
build. The existing Wi-Fi MHI startup timeout, Bluetooth audio provider,
camera QUP2 suppliers, physical audio and SIM remain open.

The corresponding complete A-slot checkpoint includes `boot` (#40),
`vendor_boot` / `recovery` (the validated v12 support images), `dtbo` (v20
panel overlay), and `vendor_dlkm` (95 modules). The original v40 vendor_dlkm
is supplied as a matched rollback. It assumes the tested Evolution X ROM and
OS4.0.0.15.XPMCNXM vendor base, not a different ROM converted by five images.

## v40 signed A-slot images

The default image pairs the #40 kernel with the 92-entry v38 desktop load
list. It preserves the v38 configuration files and the complete ELF contents
of 89 modules before signing. The three replaced drivers are `mhi`,
`cnss2` and `qrtr_mhi`. With only the first two replaced, the original
`qrtr_mhi` disagreed with the new MHI provider on eight symbol versions and
the guest rejected it. The signed-image check in `tests/test_vm.py` resolves
imports against the kernel and the preceding module files from the package.

For each image, an ARM64 guest booted the kernel extracted from `boot.img`
and mounted the shipped EROFS. The default image loaded all 92 modules in
order and again in concurrent groups of up to six, with 8,552 symbol versions
verified. The separate 95-module hardware image passed both load tests with
8,677 symbol versions verified. The hardware image contains the camera power
and component binding fixes and the Bluetooth audio interface configuration.
Handset cold boot, wireless connectivity, camera preview and physical
audio remain to be confirmed for these images.

## Myron hardware status after v39

The v38 combination reached the Android desktop on the P11U handset. The v39
combination stopped at the kernel console during an observed boot. Its virtual
boot results cover module loading and software interfaces. The physical halt
is still unlocalized. The paired v38 images in the v39 archive's `restore/`
directory have the following SHA-256 digests.

| A-slot partition | v38 image SHA-256 |
| --- | --- |
| `boot_a` | `0e6384d1b3618d2dc55e501a7a53de824df29e857bcd4c54ffb2e6f2a7f5a9a0` |
| `vendor_dlkm_a` | `47affd969d5e80d580847b5ace2a29090343bb8687eeee55d6a20f67c9897224` |

Wi-Fi firmware startup, Bluetooth discovery, camera preview, SIM registration
and physical audio still need successful handset results. The camera host
tests in `tests/run.py` exercise QUP transfers with and without a client power
vote, clock deferral, V4L2 subdevice registration, and component bind rollback.

The v37 and v38 `boot.img` files have the same SHA-256. Relative to v38,
both v37 and v39 change executable sections in `camera`, `i2c_msm_geni`,
`msm_gpi` and `machine_dlkm`, and add `btfmcodec` and `bt_fm_swr`.
The v39 comparison also found changes in `cnss2` and `mhi` and the addition
of `leds_qcom_flash`. The console photos do not identify which code stalled.

Kernel `e7bfaa12b` and vendor modules `cdd6e3203` were rebuilt with the
configuration extracted from the v39 kernel. The four comparative tests for
bus power, clock deferral, failed power acquisition and partial component
binding failed on v39 and passed after the repairs. The complete host suite
reported 40 passes. Both Canoe and CanoeP QEMU guests loaded the 95 newly
signed modules in the order extracted from the v39 image, using the PCIe
option recorded on the handset. All 8,677 module imports matched their
providers' symbol CRCs. These results cover the software interfaces. Cold boot,
firmware startup on the wireless chip and capture from a physical sensor still
require handset confirmation.

The two companion repositories use the `myron-6.18` branch. The hardware profile targets the AOSP vendor stack for SM8850/Canoe. The v30 desktop baseline paired the v29 `#29` kernel with the [v30 profile](profiles/v30/vendor_dlkm). It displayed the desktop and battery level, stayed on for two minutes, and woke after about 40 seconds with the display off.

On the K90 Pro Max, the v32 package stayed on the text console and ADB did not appear. The last active driver on the handset is unknown. The PCIe changes after v32 have been tested offline. The v34 handset capture showed Wi-Fi disabled before and after toggling it. The v36 handset reached the sensor service, then repeatedly waited for Android audio policy. Its audio HAL process was running and its three amps probed, while ALSA exposed only the timer. The v36 PCIe controller enumerated 17cb:110e, but CNSS timed out on MHI POWER_ON and WLAN did not expose a station interface. Its camera request manager deferred for qcom,eeprom2. The v37 package includes the matched v30 rollback images in `restore/`.

## Hardware profile

The [hardware profile](profiles/hardware/vendor_dlkm) selects the original vendor audio and sensor services and enables all three TFA98xx speaker links. Its v37 94-module load list includes all 27 v30 modules, the Peach CNSS/qcacld station driver and its QRTR/MHI transport, IPA/RMNET, the modem, ADSP and CDSP transports, the three speaker links, Bluetooth high-speed UART and power, and the camera request manager and its suppliers. Keep both images from one build together. Wi-Fi association, SIM registration/mobile data, and actual speaker output still require a phone.

The kernel uses the stock PCIe ITS/MSI and SMMU mappings. The WLAN client binds after its CNSS supplier. The modem uses a 4 MiB RMTFS UIO mapping and a dedicated below-4-GiB allocation for PAS metadata. The kernel starts the ADSP and exposes the modem through remoteproc to the vendor power-management service. The I²C controller admits the three speaker addresses on QUP3 and keeps the QUP1 fuel gauge read-only. The two camera I²C controllers on QUP2 use their board stream IDs and expose one sensor and a read-only calibration EEPROM each.

The complete camera module links 145 objects. Its clock provider uses the Canoe CRM frequency table, distinct average and peak bandwidth votes, three software power states, and dedicated PLL calibration voltage. The trusted-camera path uses the CSF 2.5.0/2.5.1 protocol, the board's Gunyah queue, and 64-bit SCM ownership masks for VMIDs 45 and 49. Stock gralloc allocates on `qcom,system` or `qcom,display`, then lends the fd through `/dev/membuf`. The heaps preserve ordinary CPU and DMA access. A loan requires a fresh buffer with no prior host access. Legacy firmware uses camera VMID 13, CDSP VMID 42 and the EVA non-pixel context bank at VMID 11. The secure display preview grant for VMID 29 is read-only. The CSF 2.5 path lends to the board's trusted VM and optional OEM VM. A failed reclaim keeps the pages reserved until firmware returns ownership.

The ROM starts `sscrpcd sensorspd adsp` with the original QSH, dynamic and touch detection HALs. Its modem partition describes both ADSP protection domains at QMI instance 74. The FastRPC driver waits for the root IOMMU context bank before exposing the service and unwinds partially registered listeners on a retry. The original LSM6DSV, QMC6309, STK6B9X and GLS6151 registry records explicitly list SoC 660. Sensor enumeration and samples on a 661 device need handset verification. [myron mainline sensor service](https://github.com/Freak21227/myron-linux-mainline/blob/85b7f0134583019027da2d18a2fd16ba6ac49f45/myron-setup/files/systemd/myron-sensors.service)

The mainline myron port documents tested WCN7860 Wi-Fi, b3e Bluetooth NVM, modem calls, two speakers and three microphones. Its camera and third speaker are listed as unfinished. Android uses the stock Peach qcacld and vendor HALs. The comparison used the same-board firmware list, the sheng 6.18.39 driver port, and Qualcomm's 6.18.63 CAMSS and power-domain implementations. [myron board firmware](https://github.com/Freak21227/myron-linux-mainline/blob/85b7f0134583019027da2d18a2fd16ba6ac49f45/firmware/README.md) · [sheng kernel](https://github.com/peiyuesheng666/android_kernel_xiaomi_sheng/tree/af73671210501b4c66765e1e0551af81e40a6e34) · [Qualcomm kernel](https://github.com/qualcomm-linux/kernel/tree/446058cd9f670b3e4650cef81dbe209c5d1c474c)

The default v37 image uses the [desktop audio profile](profiles/desktop-audio/vendor_dlkm/etc/build.prop). It pairs the v30 audio policy with the original sensor configuration. The alternate native-audio image uses the same 94 drivers and load options with the original vendor audio policy. Test the primary audio route after ALSA registers a card. The QEMU SoundWire test binds the physical endpoint driver to an emulated bus, registers a test card with four matching DAIs, removes it, and repeats.

## Desktop startup on the release images

On the phone, v37 stopped showing new console text before a visible Android boot animation and ADB was unavailable. The last printed driver does not identify the cause. In a previous v36 boot the display driver began taking over the console at 1.106 seconds and registered the SDE display at 2.714 seconds.

The v38 startup image keeps the original v37 boot image and uses all 92 signed modules, loading metadata and options from the v36 image that reached the animation. Within the v36 EROFS tree, the only changed file is `etc/build.prop`, copied from the desktop audio profile. This enables the desktop audio policy and retains the stock sensor configuration. The image temporarily omits the v37 camera I²C changes and the two Bluetooth audio modules. It cannot validate the physical speaker route.

To exercise the desktop configuration, use a static arm64 BusyBox, erofs-utils, dtc, QEMU for AArch64, Python 3.9 or newer and the matching vendor audio XML and sensor configuration. Run from the kernel checkout. Logs are written separately for each boot.

```sh
d=tools/testing/myron-android/tests
cc -O2 usr/gen_init_cpio.c -o /tmp/myron-gen-init-cpio
aarch64-linux-gnu-gcc -Os -static -nostdlib -fno-builtin -fno-stack-protector \
    -Wl,-e,_start "$d/vm-init.c" -o /tmp/myron-vm-init
python3 "$d/test_desktop_image.py" \
    --boot /path/to/v37/boot.img --vendor-dlkm /path/to/v38/vendor_dlkm.img \
    --baseline-vendor-dlkm /path/to/v36/vendor_dlkm.img \
    --stock-audio /path/to/vendor/etc/audio/sku_canoe/audio_policy_configuration.xml \
    --stock-sensors /path/to/vendor/etc/sensors/hals.conf --busybox /path/to/arm64/busybox \
    --vm-init /tmp/myron-vm-init --cpio-generator /tmp/myron-gen-init-cpio \
    --pcie-option pcie_sm_regs=0x1D07000,0x1040,0x1048,0x3000,0x1 --log-dir /tmp/myron-guest-logs
```

The guest runs the release kernel, mounts the release vendor_dlkm and a small vendor fixture read-only, and executes the PID 1 transition to `/system/bin/init`. It checks the actual file seen after the bind and verifies that the sensor configuration stays unchanged. The first boot inserts the signed modules in image order. A separate boot inserts independent modules concurrently and checks their live state. The final boot alters the original audio XML and checks that the kernel rejects the bind. The virtual machine has no physical Canoe peripherals and does not run Android's init or framework. For comparison, the v37 desktop image also passes all three guest boots when tested without the baseline comparison option, although it failed to reach the desktop on the phone.

## v47 r4/r5 handset checkpoint and charging follow-up (2026-12-08)

The r4 board uses the existing `swr-haptics-unsupported` machine-driver
option and removes its `HAP_IN` route. The required `qcom,hv-haptics`
regulator provider has not been ported, so its absent SWR codec must not
prevent the speaker/microphone card from registering. The handset now
completes Android boot; ALSA and the default audio HAL register, and the
user reports Bluetooth working. This does not qualify every audio path.

The r5 board reserves the WLAN IOVA exclusions on the PCIe Root Port as
well as the endpoint. Both enter group 29, with the Root Port first;
this kernel initializes the shared DMA allocator's reservations only on
the first device. The endpoint-only description left MHI rings outside
its allowed aperture. The user confirms WLAN association on r5. The
endpoint window, MHI bounds checks and r4 audio fix are unchanged.
WLAN suspend still logs `-EOPNOTSUPP`; standby power is not qualified.

Charging remains unresolved. The read-only MCA driver and UCSI are
loaded, and the USB power supply exists. Its GLink-child publication
path is outside the ROM's native MCA labels. Health also logs denied
reads of a power-supply `type`; that audit record alone does not identify
the specific supply. The follow-up publishes USB under the existing
`mca_business_charger` parent, matching the ROM's `vendor_sysfs_xm_power`
rule, while the GLink child still owns polling and teardown. No SELinux
permissions or charging setpoints are changed. Initial/terminal GET
snapshots and channel-qualified, rate-limited unmatched-message logs
provide the missing runtime evidence without additional transactions.

The two changed charging objects compiled with the exact v47 enabled
configuration and Android Clang r584948c. Host tests cover USB-parent
lookup, registration failure and balanced references, plus the real DMA
initialization function's first-device behavior. These checks are not
module linking, signing or a physical charging test. A matched image/module
build and handset verification are still required. Keep the known-working
r5 DTBO, r2 camera quarantine and recovery baseline during that test.

## Rebuild and run

Use Android Clang r584948c (22.0.1), Android Rust 1.93.1 with library sources, bindgen, pahole, QEMU AArch64, dtc/fdtoverlay, kmod and a host C compiler. The build used pahole 1.30 and bindgen 0.71.1. Set `LIBCLANG_PATH` and `RUST_LIB_SRC` for these toolchains. From the kernel checkout, point `MODULES_DIR` at the matching external modules and `OUT_DIR` at a separate build directory.

```sh
export KERNEL_DIR="$PWD"
export MODULES_DIR="$(realpath ../android_kernel_xiaomi_sm8850-modules)"
export OUT_DIR="$PWD/../out-myron-618"
export RUSTC_BOOTSTRAP=1 KBUILD_BUILD_VERSION=37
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
python3 "$d/check_sensor_runtime.py" /path/to/extracted/android-root
```

The board directory holds all eight numbered merged DTBs. The firmware directory combines the matching ROM's modem and modemfirmware image directories. The checks verify board hashes and suppliers, the Peach P11U board file, IPA 5.5 firmware, TFA container and the userspace device interfaces. The real MDT loader runs against split ADSP, modem and CDSP images with a mock secure monitor. On-device authentication and radio or audio behavior require the actual hardware.

The group test boots seven configurations on the same Image. They cover desktop, WLAN, Bluetooth, camera, sensors, modem and audio. The camera guest selects CanoeP and the full guest selects Canoe. Each includes the v30 module names rebuilt for the current kernel. The WLAN group pulls in IPA through qcacld. The modem and audio groups share the PAS driver. The test verifies that the union covers the signed image and keeps the original load order for each subset. The camera group checks 12 IFE-to-DDR paths, 18 BCM vote groups, and registration of CAMCC, MMRM, the trusted-camera sender and the request manager. The guest also exercises both gralloc heaps, enforces a read-only preview grant, and rejects an invalid VM fd and a loan after host access. The host tests cover firmware ownership transfer, refused reclamation, lookup failures, and sensor domain restart. The extracted Android root supplies the real sensor binaries, PD mapper descriptors and calibration records.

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

Before packaging a candidate for all six hardware functions, run the full
hardware inventory on the Image and files extracted from vendor_dlkm:

```sh
python3 "$d/check_hardware_release.py" --out "$OUT_DIR/kernel" --image /path/to/extracted/Image \
    --signed-dir /path/to/extracted/lib/modules --properties /path/to/extracted/etc/build.prop
```

For the desktop image, add `--audio-profile desktop` to check its audio policy and original sensor configuration. The audit also checks ordering of pre-dependencies declared by packaged modules. A nonzero exit lists missing hardware dependencies. Run this check together
with the eight board and firmware checks and signed guest tests above. QEMU
exercises module loading and driver registration. Real RF, the secure DSPs,
audio playback and camera streaming require the phone.

The Bluetooth desktop profile adds the AIDL provider factory required by the
stock Bluetooth process. Check the configured entry points against the target
vendor libraries before assembling an image.

```sh
python3 "$d/check_audio_interfaces.py" \
    "$d/../profiles/bluetooth-audio/vendor_dlkm/etc/myron_audio_interfaces.xml" /path/to/vendor/lib64
```

Use `--audio-profile bluetooth` with `check_hardware_release.py`. For this
profile, pass the stock `vendor_audio_interfaces.xml` to
`test_desktop_image.py --bluetooth-interfaces`, along with `--original-effects`
and `--stub-effects` from the stock audio SKU directory. The mounted-image
test also boots with an altered audio policy, changed interface file,
higher-priority SKU interface file, changed effects and changed stub effects.
Each case checks the property selection seen by second-stage init.
