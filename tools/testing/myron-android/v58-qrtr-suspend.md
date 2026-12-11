# v58: QRTR MHI late suspend on a powered-off CNSS PCIe link

Base kernel: d8475f6bca6e052270b762d5495af7c87f8f0b34 (v57).
External modules remain b5a9a8d928e80eee465d60e28409e87e09bb0c86.

## Evidence and limits

The two supplied v57 captures cover a boot and a later reboot. The second
capture crosses a real boot-ID change, with several commands timing out before
uptime resets. Its subsequent archived kernel log contains the v57 build
identity and persistent MYRON55 PM markers. The last readable callback start
is mhi0_IPCR / qcom_mhi_qrtr in late suspend; no corresponding completion is
present. The archive contains corrupted bytes, so it is not a reliable fault-PC
trace or a precise timing record. No readable panic stack establishes the
final reset mechanism. The user's approximately 4.5 minute unplugged delay
must not be interpreted as the suspend entry timestamp or a proven watchdog
period.

The code establishes an unsafe access at that callback:

* CNSS cnss_pci_suspend() -> cnss_pci_suspend_bus() suspends MHI and takes the
  PCIe link down during normal device suspend.
* MHI records dev_state=MHI_STATE_M3 under pm_lock before mhi_pm_suspend()
  completes. In this build CONFIG_MHI_BUS_MISC is not enabled; the ordinary
  mhi_pm_suspend() path is the applicable successful suspend path.
* QRTR suspend_late calls mhi_get_mhi_state(), which reads MHISTATUS through
  cnss_mhi_read_reg(). That callback performs readl_relaxed() before checking
  whether the read value is invalid. The link is already unavailable.
* QRTR resume_early repeats the same read before CNSS normal resume can bring
  the link back up. Fixing only the suspend side would leave this defect.

This is a source-proven integration defect and the leading explanation for
this capture's missing callback completion. Handset validation is still required.

## Changes

Use MHI's cached dev_state under pm_lock in late suspend. Preserve channels
when the controller has completed M3. Track whether QRTR actually unprepared
channels and restore only those channels in early resume. Do not read a device
register in either PM callback to decide whether restoration is needed.

If channel preparation fails, preserve the restore obligation for retry. If
receive-buffer population fails, unprepare to return the buffers already
queued. Free the newly allocated buffer immediately when its queue operation
fails: ownership never transferred to MHI. Repeated suspend after a failed
resume must not reset already stopped channels again.

No release configuration, DTB, DTBO, regulator voltage, watchdog, autosuspend
policy, or Wi-Fi keep-awake change. v56 CDSP diagnostic hold remains enabled;
this revision does not qualify camera, fingerprint or fast charge.

## Validation

The host test extracts the production queue and PM functions verbatim. It
checks powered-off parent access, suspend abort/state change, 100 repeated
cycles, duplicate PM entry, prepare failure, each of three allocation/queue
failure positions, cleanup, and a successful retry after every failure.
The unchanged v57 implementation fails the same powered-off MMIO assertion.
The test is added to the existing complete host-regression CI entry point.

Local ARM64 object qualification uses Clang 19 with CFI retained. Rust, BTF,
module versioning and automatic module signing are disabled only in the
throwaway object-build configuration. Release CI keeps the pinned Android
compilers, exact production configuration, Rust/CFI, signatures and 103-module
CRC graph, followed by Canoe/CanoeP guest loading. Host mocks and QEMU cannot
qualify physical PCIe suspend/resume.

Physical acceptance: unplug, leave screen off past the previously reported
4.5 minute interval (at least 15 minutes), wake and reconnect, verify the same
boot ID/continuous uptime and that Wi-Fi still passes traffic; repeat sleep
and wake. If reset remains, retain the new pstore callback tail before further
flashes. This is an acceptance plan, not a claim that it has passed.

## Primary source comparisons

* v57 production QRTR and MHI core:
  https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/tree/d8475f6bca6e052270b762d5495af7c87f8f0b34
* Matching CNSS PCI suspend/read callbacks:
  https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850-modules/blob/b5a9a8d928e80eee465d60e28409e87e09bb0c86/qcom/opensource/wlan/platform/cnss2/pci.c
* Native 6.12 QRTR gates these callbacks on CONFIG_QRTR_MHI_SUSPEND:
  https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/net/qrtr/mhi.c
* Original upstream suspend/hibernation contract keeps M3 channels intact:
  https://git.zx2c4.com/laptop-kernel/commit/net/qrtr?id=e0cd1185900e638d41d9cccb4c259051e05f69e9
* ACK 6.18.67 and Qualcomm 6.18.63 QRTR were also compared. Both retain the
  register-based state decision; importing them alone does not fix this CNSS
  integration. This patch is a local repair, not an attributed upstream fix.
