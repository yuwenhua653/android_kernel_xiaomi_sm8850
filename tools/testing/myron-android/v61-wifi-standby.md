# Myron v61 Wi-Fi standby

During connected standby on v59, the sampled complete WLAN system-suspend
cycles paired successful bus suspend with a PF (58) reason on resume.
The screen-off suspend fraction was about 6%. The user separately reported
about 2% overnight discharge with Wi-Fi switched off. The two intervals
are different and do not establish the new code's battery performance.

The QDF description of dynamic request voting explicitly covers firmware
paging without an AP wake. The v59/v60 kernels lack MHI_BUS_MISC. Advertising
DRV with that backend would call unsupported stubs. The new API handles only
the paired PM operations needed by the Peach CESTA path, inspired by the
Qualcomm MHI host misc fast PM flow in the native 6.12 tree at
23e07c3b630e3ebf252a55485d5eb49f6cb9fa66. No global MHI_MISC switch is needed.

* CNSS selects a matched device, host bridge and capability before advertising
  DRV. Retain the selected mode until the corresponding MHI resume completes.
  A failed downshift must not hand a Gen3 link to the sequencer.
* Preserve M0 or M2 in the per-controller host context. Enter host M3 without
  sending an endpoint M3 command. QRTR preserves IPCR channels in both M3
  states. An invalid execution environment cannot complete a normal wake.
* CESTA has no software DRV message object. Do not access it on this path.
  Handle clock, regulator and interconnect failures before granting AP access.
* Existing WLAN wake events, PF reporting, modem recovery policy, watchdog,
  v60 NFC changes and diagnostic CDSP hold remain in place.

Run tools/testing/myron-android/tests/run.py with the paired sources and run
modules/tools/testing/test_cnss_drv_capability.py. Check both DRV symbols
in the actual staged modules. The VM only tests module loading.

On hardware, verify the same boot ID and associated Wi-Fi traffic after
unplugged screen-off. Compare successful WoW entries with mode=DRV, the
firmware DRV WoW flag, PF58, PCIe wake and abort counts and screen-off
uptime vs elapsed duration. Check for failed handoffs even if PF58 falls.
Hardware timing, concurrent failures during rollback and discharge need
independent physical verification.
