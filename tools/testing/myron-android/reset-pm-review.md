# Canoe EVA reset access and DSP boot diagnostics

Base kernel: 489245d009d81aac5676c9b1b1cefbbbe18bd364 (v55).

## Evidence and limits

The v55 handset capture has successful shell/logcat responses through uptime
36.25 seconds, followed by simultaneous command timeouts and transport loss.
CDSP is registered with a 36-second delayed boot after probe. This correlation
prioritizes CDSP startup for investigation but does not establish causation.
The current log also shows EVA firmware startup and a subsequent power collapse.
The readable archived last-kmsg identifies build 54; other archived entries
report invalid gzip streams. None provides a confirmed v55 fatal stack.
No private logs, device identifiers or wireless network details are committed.

## Reset adaptation

Downstream reference:
https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/drivers/clk/qcom/reset.c

The downstream reset path resumes its provider before register access and
waits for reset propagation. The current upstream-style reset operations lack
runtime protection and discard register I/O errors. Canoe EVACC has a gated
interface clock and runtime voltage votes, making that omission relevant.

Add explicit per-controller reset operations selection. Only Canoe EVACC opts
in. Its assert/deassert/pulse operations acquire a runtime reference before
MMIO, propagate resume/write/read failures, retain the reference through an
entire pulse, wait the downstream default 4 microseconds after each completed
write/readback, then release the reference. Existing controller operations
remain unchanged. Full signed module rebuild is required because internal
qcom_cc_desc changes; these object files are not flashable artifacts.

## Diagnostics

Add entry markers before deferred remoteproc boot, DTB firmware request,
DSP PAS metadata invocation, and DTB/main authentication, with authentication
return markers. Existing post-call SCM results remain intact. These markers
do not introduce retries, change firmware selection, disable CDSP, change
watchdog settings or claim to repair the observed reset. A hard reset may
still prevent persistence of the last message.

## Validation

- Extracted production reset functions: reference lifetime, pulse ordering,
  resume refusal, assert/deassert write/read failures, delays and bitmask.
- Existing EVACC handshake/runtime fixtures and SCM metadata failure fixtures.
- AArch64 compilation: reset, common, EVACC, qcom_q6v5_pas and qcom_scm.
- Checkpatch: no errors with commit/signoff checks excluded; forward struct
  declaration triggers a const-struct heuristic warning (pointer is const).

Recovery pstore was reported empty. A diagnostic hold is therefore selected
for the next build: CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD, off by default in
Kconfig and explicitly enabled in the v56 recipe. Only Canoe CDSP is held.
Automatic scheduling is suppressed, its worker is guarded, and prepare rejects
explicit startup before resource assignment, bandwidth voting, or PAS access.
ADSP, modem and other platforms retain their startup policies. CDSP clients
remain unavailable in this diagnostic build; it is not a camera repair.

If the handset still freezes with the hold active, the deferred CDSP boot is
not necessary for that failure. If stable, that narrows the next investigation
to CDSP startup or its interaction with other devices; it does not prove which
operation was wrong. No watchdog or system suspend suppression is introduced.
Full CI and physical hardware verification are separate gates.
