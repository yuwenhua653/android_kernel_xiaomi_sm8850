# SM8850 shared kernel on Linux 6.12.123

This update applies to Myron and Nezha. The Android common kernel track
is android16-6.12-lts through 6.12.122. The last step uses Linux stable
v6.12.123. The upstream revisions are recorded here for reproducibility.

| Source | Revision |
| --- | --- |
| SM8850 with Nezha wired charging updates | dfb0f835309557405b675f355312ccac36e0d31c |
| Android common 6.12.117 | c5e3d3a3d3b60eb95c36e3c49dbfe7a34c220c5a |
| Android common 6.12.118 | 350148f56b4e729578a3b7361c24efe80fb265cc |
| Android common 6.12.122 | e8f0748eedc3c7ed262c04ed4bb4d6610d5c2f56 |
| Linux v6.12.118 | b869a5313cbfe7102873d3de318ddb68675146d0 |
| Linux v6.12.122 | d55bde4653692400e0cbb40c5400b295da34bf82 |
| Linux v6.12.123 | 013075f5de70b3c9e3d12bd3fd15e18faad91552 |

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

## Validation scope

Run android/myron-native/tests/test_release_label.py,
android/myron-native/tests/test_ufs_phy_balance.py and
tools/test-nezha-vstep.py with Python 3 from the kernel checkout.
Build the selected product with matching in-tree and external modules.
Verify module loading, UFS suspend and resume, Wi-Fi reconnect, fingerprint
unlock and charging on hardware. Earlier test reports cover older builds.
This source update carries no device test or binary compatibility claim.
