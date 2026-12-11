# v55: EVACC, CDSP metadata and persistent suspend traces

Baseline: a6709fd397203a04fa0dd503f9f302136c9df220 (the v54 release kernel).
Modules remain b5a9a8d928e80eee465d60e28409e87e09bb0c86.

## Observations and limits

EVA cannot attach its first power domain (-110). The retained DT references
qcom,canoe-evacc at 0x24f0000, but v54 has no matching provider. CDSP DTB
firmware is found but PAS metadata initialization returns -12. ADSP's
separate early metadata reserves work. The old logs cannot distinguish a
coherent allocation failure from a secure-world -12 response.

The user reports full-device resets both with and without opening camera.
An archived v54 last-kmsg reaches s2idle at about 315 seconds, completes task
freezing, then stops at console suspension. It has neither a retained panic
nor a completed resume. The record contains corrupted characters and its
wall clock is unreliable. This narrows the unobserved interval to the sleep
transition, but does not identify a failing callback or prove suspend caused
the reset. NFC and time service retries are not proof of the reset cause.
No user logs or private identifiers are included in this source checkpoint.

## EVACC

Reference driver and binding:
https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/drivers/clk/qcom/evacc-canoe.c
https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/include/dt-bindings/clock/qcom,evacc-canoe.h

Port the Canoe layout, PLL configuration, Fmax/voltage requirements, two GDSCs
and four resets to existing 6.18 clock APIs. Keep the downstream memory-enable
inversion (bit 3 clear means on) and require both acknowledgment bits 11:10,
with bounded polling. Reset-aware PLL and shared RCG ops retain reset/parking
semantics. Support clocks remain always-on in hardware as downstream requires,
while their exported clock IDs permit consumers to resolve them without a
CLK_IS_CRITICAL runtime-PM reference. All 16 binding clock IDs are exported.

Runtime callbacks order rail access and interface clocks, release access votes
on idle, and restore the clock if a voltage release fails. Sync-state releases
the boot handoff vote. No generic clock ABI or DT topology is changed.

## SCM metadata

Extend the existing early ADSP reserve policy to four independent 64 KiB slots:
ADSP image/DTB (1/0x24), CDSP image/DTB (18/0x25). Claim each slot atomically for
one metadata context and release it only through the existing ownership path.
Do not share the GPU slot or change the modem's DMA32 policy. Oversized payloads
and missing reserves keep the dynamic allocation path. Existing occupied
contexts are rejected. Stage logs distinguish allocation, clock, bandwidth,
transport and PAS status; secure failures are never converted into success.
This removes a late-allocation dependency, not a proven secure-world failure.

## Sleep diagnostics

The built-in Myron pstore subscribes to existing system-PM phase and device
callback tracepoints, writing bounded records directly to the ramoops console
zone. It does not keep hardware consoles alive, add a wake lock, change sleep
states or disable a watchdog. No allocation or printk recursion in callbacks.
Only ramoops is eligible because other pstore backends may sleep or depend on
suspended devices. Partial registration unwinds and synchronizes callbacks;
backend unregister drains them before freeing storage. Modular pstore and
other target profiles retain the original behavior. Added writes affect timing,
so this build is diagnostic and cannot establish final standby power use.

Interpret begin/end pairs by device and phase; asynchronous callbacks mean the
last begin line alone does not identify the culprit. A hard power/firmware
reset can still prevent the final record from reaching retained memory.

## Local validation and remaining gates

- EVACC extracted-production fixtures: inverted control, partial/full ACK,
  timeout, I/O failure, enable unwind and runtime rail/clock recovery.
- SCM fixtures: four concurrent metadata lifetimes, busy refusal, size bounds,
  release/reuse, allocation/clock/bandwidth/transport/PAS failures.
- PM trace fixtures: bounded record formatting, NULL ops, non-ramoops refusal,
  each registration failure, teardown synchronization and repeated cleanup.
- Existing host driver, CDSP, EVA lifecycle/memory and CNSS capability suites.
- EVACC, SCM and pstore objects compile as AArch64 with Clang 19. Local object
  config disables Rust/BTF/MODVERSIONS/sign-all only to qualify C objects;
  release CI retains the pinned Android Clang/Rust, CFI, BTF and signatures.

Full CI must pass the complete kernel, all 103 modules, CRCs/signatures and
Canoe/CanoeP guest checks. Handset EVACC probe, firmware authentication, camera
preview and repeated sleep/wake remain unverified. These changes do not prove
that the periodic reset, camera, charging or fingerprint issues are resolved.
