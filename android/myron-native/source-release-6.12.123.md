# SM8850 shared kernel on Linux 6.12.123

This update applies to Myron and Nezha. The initial import combined
android16-6.12-lts through 6.12.122 with Linux stable v6.12.123.
The follow-up integrates the remaining Android common 6.12.123 changes.

| Source | Revision |
| --- | --- |
| SM8850 with Nezha wired charging updates | dfb0f835309557405b675f355312ccac36e0d31c |
| Android common 6.12.117 | c5e3d3a3d3b60eb95c36e3c49dbfe7a34c220c5a |
| Android common 6.12.118 | 350148f56b4e729578a3b7361c24efe80fb265cc |
| Android common 6.12.122 | e8f0748eedc3c7ed262c04ed4bb4d6610d5c2f56 |
| Linux v6.12.118 | b869a5313cbfe7102873d3de318ddb68675146d0 |
| Linux v6.12.122 | d55bde4653692400e0cbb40c5400b295da34bf82 |
| Linux v6.12.123 | 013075f5de70b3c9e3d12bd3fd15e18faad91552 |
| Android common sync before the stable merge | 6348980c5e337babe9a7f7aa604166eeaf611d1e |
| Android common 6.12.123 | c3107f4a076a1f825f2e38c89df5769144ad493a |

The previous import had no upstream parents. Reconstruct the common base
from Android 6.12.117 and stable 6.12.118, using the Android 6.12.118
resolutions where those lines overlap. Integrate the Android changes
first and then apply the Linux v6.12.122 to v6.12.123 delta.

## Android integration

- Keep the Qualcomm UFS PHY power accounting, Xiaomi gauge reporting,
  voltage step tables, product fragments and Myron release suffix.
- Preserve the local block queue and DWC3 structure layouts. The ACK
  driver has no connect_mutex or error recovery worker to initialize.
- Use the ACK network namespace field and Bluetooth BIS flags. Match the
  PA sync handle only for the PA sync traversal.
- Keep Android's SELinux mmap and mprotect permission checks. The stacked
  backing-file helpers required for the upstream remap change are absent
  from this Android branch. Retain the applicable socket and policy fixes.
- Apply the idle accounting guard at the Android deadline server update
  site and pass the event attributes required by Android perf hooks.

## Android common 6.12.123 follow-up

Apply the common changes from e8f0748eedc3 through 6348980c5e33 on top
of 410cb858f82d. The stable delta is already present. Check the result
against c3107f4a076a, retaining the SM8850 UFS WLUN registration,
CoreSight extensions, Qualcomm ADC objects and external module paths.
Keep the kernel release and security patch level unchanged.

The shared UFS suspend and poweroff callback must clear system_suspending
before releasing host_sem on failure. No matching resume will do this for
a failed callback. Otherwise a later SCSI timeout can trigger UFS link
recovery outside the suspend operation.

## Validation scope

Run `python3 android/myron-native/tests/test_ack_ufs_pm.py` with a host C
compiler and UBSan. This exercises the checked-out UFS, SCSI and block
callbacks with simulated hardware and injected failures.

Run android/myron-native/tests/test_release_label.py,
android/myron-native/tests/test_ufs_phy_balance.py and
tools/test-nezha-vstep.py with Python 3 from the kernel checkout.
Build the selected product with matching in-tree and external modules.
Verify module loading, UFS suspend and resume, Wi-Fi reconnect, fingerprint
unlock and charging on hardware. Earlier test reports cover older builds.
This source update carries no device test or binary compatibility claim.
