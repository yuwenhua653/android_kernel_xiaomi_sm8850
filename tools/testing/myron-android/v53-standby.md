# v53: selected 6.18 stable PM fixes after v52

Baseline: kernel 5716a5373be0599fb8b6ce744ce0559285a2fde0 (v52), itself based
on v51. The v51 camera changes and v52 CPUCP/OCP/clock/charging changes remain.
No configuration, DT, firmware, voltage limit or public structure layout changes.

## Reference review

Compared 13 files from each pinned tree, including PSCI domains, genpd, CCF,
interconnect, RPMh RSC, remoteproc, cpufreq, suspend and statistics:

* Qualcomm qcom-6.18.y, 6.18.63:
  https://github.com/qualcomm-linux/kernel/tree/8f01eb6284fd6a3accfac8cbc6e7522df72fbf38
* Android Common android17-6.18-lts, 6.18.67:
  https://android.googlesource.com/kernel/common/+/3a182c7628ca5d85d08438b5772e0033a5a6b35a

The applied hunks use the Android Common 6.18 implementations. This is a selected
backport, not a full 6.18.67 merge or a claim that the kernel version changed.
Existing PSCI domain and genpd core files already match that reference. Existing
Canoe CRM voters, camera RSC and reserved DCVS TCS slot must not be overwritten
with generic upstream files.

## Changes and provenance

1. ARM64 suspend distinguishes the idle task from a task initiating system
   suspend. Only idle tasks enter/exit cpuidle context tracking. DAIF helpers
   handle interrupt priority masking without redundant cpuidle IRQ helpers.
   Upstream commits: ad3fc05c7e65009355effeea06aa629a687acef2 and
   630ca6c58fcfeaddd96dd46e7b11826013977955.
   https://github.com/torvalds/linux/commit/ad3fc05c7e65009355effeea06aa629a687acef2
   https://github.com/torvalds/linux/commit/630ca6c58fcfeaddd96dd46e7b11826013977955
2. CPU frequency resolution caches the resolved frequency only on the governor
   resolution path. Policy limit resolution and slow target changes cannot
   overwrite the fast-switch frequency/index; governor replacement resets the
   cache after stopping the old governor. Android hooks remain intact.
   Upstream commits: 166207cac45191637c47a457a5c16ca6b6773a16 and
   75120f31aed010c326b28d7c80d22314df34d9a8; use their 6.18 implementation, not
   mainline's newer force_target/suspend-policy structure changes. Mainline
   342d3a73c5db was reviewed but is not included or claimed as fixed here.
   https://github.com/torvalds/linux/commit/166207cac45191637c47a457a5c16ca6b6773a16
   https://github.com/torvalds/linux/commit/75120f31aed010c326b28d7c80d22314df34d9a8
3. RPMh CPU-PM/genpd notifiers and runtime-PM enablement have devres cleanup.
   Child-population failure no longer leaves the CPU-PM callback registered;
   genpd teardown removes the callback before disabling runtime PM. Registration
   failures propagate. Canoe-specific camera and TCS handling remain unchanged.
   https://github.com/torvalds/linux/commit/75e918aa876440d8ad559a11d6ab87bddb1ed79a
4. Failed ICC path naming uses icc_put(), removing requests and provider refs,
   instead of freeing a still-linked path. The name-based API unlocks icc_lock
   before teardown to avoid recursive locking. This is an error-path UAF fix,
   not a forced release of boot bandwidth votes.
   https://github.com/torvalds/linux/commit/25c7e242aca084fdc1098248194032317dca625d

## Validation

* 89 PASS results from the existing host suite plus four new source-extraction
  tests, compiled with warnings-as-errors and undefined-behavior sanitization.
* New checks cover idle/non-idle resume and failing finishers; frequency rounding,
  limits/fast-switch interleaving and governor-stop ordering; PM registration and
  devres allocation failures; ICC naming failure and lock/reference cleanup.
* v52 fails the new cpufreq and ICC tests at runtime. A rounding-only cpufreq
  control still fails the cache-preservation test, demonstrating the separate
  limits-update defect.
* All four changed kernel objects compile as ARM64 using the full v52 generated
  config and pinned Android clang/Rust/bindgen/pahole environment, retaining
  Rust, CFI, BTF and signing configuration. Core diff checkpatch: zero errors,
  warnings or checks. Full Image/module/signature/guest-load CI is separate.
* No handset suspend/resume or power measurement has been performed for v53.
  These source fixes do not establish the cause or size of the overnight drain.
  The SCMI driver does not consume cached_resolved_idx like qcom-cpufreq-hw;
  the latter is disabled in this profile. The cache fix is preventive core
  correctness, not evidence of a measured SCMI power regression.

## Remaining device integration

* Native qcom_spss.c matches canoe-spss-pas but also needs the SPSS GLINK
  transport and spss_utils firmware-selection contract. Generic q6v5 PAS cannot
  simply substitute for its mailbox/register layout and authentication flow.
* Native VIDEOCC/EVACC need their Canoe PLL, voltage and GDSC/runtime-PM
  implementation together with consumers. The native VIDEOCC probe itself has
  an unbalanced runtime reference on fixup failure; importing it unreviewed is
  inappropriate. These providers remain unimplemented in this profile.
* Unsupported QUP instances remain deliberately gated by ownership/DMA review.
  An enabled node in the retained DT is not proof that the host owns its engine.
* cpuss-sleep-stats-v6 uses get_telemetry_counter_value() and telemetry IDs;
  it cannot be implemented by reading the older v4 direct MMIO offsets.
  Qualcomm 6.18.63 qcom_stats also has no rpmh-stats-v4 match. No guessed MMIO
  counter layout or fake successful bind was added.
* Global fw_devlink/sync_state bypasses and the December 2026 unmerged shared
  sync-state series are not applied. Remaining dependency waits still need
  real provider/consumer integration; suppressing warnings would not prove
  that clocks, fabric or rails entered low power.
* v52's retained merged DTB governor update remains an image-assembly requirement.
