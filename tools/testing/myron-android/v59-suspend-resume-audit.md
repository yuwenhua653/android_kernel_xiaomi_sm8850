# v59: PCIe and WLAN suspend/resume error paths

Base kernel c0cf420719afa5e80429f76287de447ce005d3b0 (v58), module base
b5a9a8d928e80eee465d60e28409e87e09bb0c86. This is a source audit follow-up;
no v58 handset result has been received. Do not attribute the original reboot
to these additional failure paths without runtime evidence.

## Repairs

1. PCIe genpd GDSC enable used pm_runtime_get_sync without dropping the usage
   reference on error. Use pm_runtime_resume_and_get. The caller only unwinds
   a successfully enabled core domain; it must not retain the failed domain's
   reference. The existing always-on flag is still applied only after success.
2. Both genpd and regulator GDSC initializers overwrote a failed PHY enable
   with the core cleanup result. Successful cleanup falsely reported successful
   initialization and allowed clocks/register operations to proceed without
   the PHY power domain. Preserve the first failure and log cleanup errors.
3. A failed client-requested PCIe resume restored the endpoint's suspended
   list membership, but unconditionally cleared user_suspend and printed a
   success message. Keep ownership after failure; clear it only on successful
   resume, including the already-powered-on case. This preserves the existing
   distinction between client-managed and system fixup resume.
4. CNSS bus resume treated PCI_LINK_UP as completion. PCI enable, saved-config
   load, or MHI resume could fail after that flag was set; a retry then returned
   success without completing the remaining operations. Treat the link flag
   as physical link state only. Retry the remaining stages, avoid a duplicate
   PCI enable reference, and issue MHI resume only while its suspended bit is
   set. Reject another suspend while a prior MHI resume remains incomplete.
5. CNSS config saving ignored pci_save_state errors and NULL snapshots; loading
   ignored errors and freed the snapshot even when reload failed. Propagate
   these errors, retain the snapshot for a retry, and free replaced/discarded
   snapshots. All three save-and-disable callers now save successfully before
   clearing bus mastering, so save refusal leaves that hardware state intact.
6. CNSS bus suspend ignored failed PCI D-state transitions and its unwind
   could resume MHI after PCI enable/config restore failed. Return D-state
   errors, reuse the ordered bus-resume path for unwind, and stop before MHI
   on a failed PCI stage. Keep the original suspend error when unwind also
   fails; report the cleanup error separately. The no-D-state configuration
   retains its no-op behavior through an explicit successful return.

## Audit coverage and limits

| Path | Outcome |
| --- | --- |
| QRTR late suspend / early resume | v58 cached-state and paired-channel repair retained; powered-off MMIO test and 100-cycle/error tests pass |
| CNSS system/runtime bus suspend / resume | staged retry, configuration lifetime, D-state errors and unwind repaired as above |
| PCIe GDSC and client resume ownership | failed-reference and false-success paths repaired |
| CLKREQ/PDC/CESTA wake handoff | existing failed-vote/failed-wake rollback and resume-retry tests pass; physical wake not simulated |
| PCIe interconnect/CRM voting | existing bandwidth/power-state/error-propagation regression passes |
| RPMh sleep/wake batches and notifier teardown | v57 first-error/dirty-state behavior retained; batch/retry and teardown tests pass |
| ARM64 suspend context | idle/system task, abort and DAIF/context balancing regression passes |
| UFS lane clocks / ICE / auxiliary supply votes | reviewed current ordered enable and rollback paths; no new UFS change or new hardware validation in this revision |

This is not a proof that every sleep/wake issue is resolved. Firmware timeouts,
late MHI state transitions, SSR/link recovery and physical interrupt delivery
still require handset logs. Power-off/re-enumeration paths outside the ordinary
CNSS bus sleep cycle and optional external PCIe-switch paths are not claimed
fully qualified. No deep-sleep disable, permanent wake lock, watchdog bypass,
voltage adjustment, DTBO change or release configuration change is introduced.
CDSP diagnostic hold remains enabled as in v56-v58; camera is not newly qualified.

## Validation

New tests extract the production functions verbatim: pcie_power_retry,
pcie_resume_owner, cnss_pm_retry. They cover initial and cleanup failures,
endpoint-list/lock ownership, repeated active resumes, 100 full sleep cycles,
partial PCI enable/config/MHI resume with retries, allocation/save failures,
D-state rejection, link failure and unwind failure. Each old v58 implementation
fails a corresponding runtime assertion, not merely a textual expectation.

Nine targeted host suites pass locally. PCIe and CNSS objects compile for ARM64
with CFI using Clang 19; CNSS also compiles with CONFIG_NOT_SET_PCI_DSTATE. The
throwaway object config disables Rust/BTF/versioning/signing; release CI keeps
its original pinned Android toolchains, full config, signatures, 103-module
CRC graph and Canoe/CanoeP guest loads. Both production patches pass checkpatch
with 0 errors and 0 warnings. Full CI remains required after this local gate.

The runtime PM reference rule is documented in include/linux/pm_runtime.h and
https://www.kernel.org/doc/html/latest/power/runtime_pm.html . The v58 module
and kernel bases above are the exact sources reviewed, not an assumed upstream
fix. The retained v58 unplugged test plan (15 minutes, repeated wake, boot ID,
continuous uptime and Wi-Fi traffic) remains the physical acceptance gate.
