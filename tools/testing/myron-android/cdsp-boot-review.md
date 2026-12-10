# Canoe CDSP startup review

## Confirmed source mismatch

The original Xiaomi 6.12 PAS driver at
[23e07c3b630e3ebf252a55485d5eb49f6cb9fa66](https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/drivers/remoteproc/qcom_q6v5_pas.c)
sets `canoe_cdsp_resource.auto_boot = true` with PAS 18 and DTB PAS 0x25.
The 6.18 Myron CDSP profile instead forced `auto_boot = false` and a zero
boot delay. Registration alone therefore did not start firmware.

The retained handset boot snapshot confirms CDSP was registered with
`delay=0 auto=0`. Later snapshots show no CDSP ready/fatal/stop interrupts,
and cdsprpcd repeatedly reports that its domain is not up. Those observations
support the missing-start diagnosis, but do not test firmware boot success.

The in-tree FastRPC RPMSG driver only calls rproc_boot in its SSR recovery
worker, after a channel already exists. Its initial channel is created by
RPMSG after the DSP boots. Canoe has no qcom,cdsp-loader DT node. The reviewed
PM-service/mdmdetect combination does not classify CDSP as a supported
peripheral. The previous assumption that a client would start CDSP has no
established startup path in this configuration.

## Vendor-client comparison

Public comparison repository:
[android_vendor_xiaomi_sm8850-common at 61b4b9d316a24b00284695cd84a86c36f5dfeb14](https://github.com/yuwenhua653/android_vendor_xiaomi_sm8850-common/tree/61b4b9d316a24b00284695cd84a86c36f5dfeb14).
Verified Git blobs:

| Path below proprietary/vendor | Git blob |
| --- | --- |
| lib64/libcdsprpc.so | a0007fe860aab02dc7aee48f5d9ccae77e9921b8 |
| bin/cdsprpcd | f6c53cf54be1d993cf4e39d411c522012ec203cb |
| bin/dspservice | eea38c0816efbd622de389132afe74a843e7c9eb |

The libcdsprpc remoteproc presence routine reads successive remoteproc
name files and performs substring matching against the domain names
adsp/mss/spss/cdsp/cdsp1. For the CDSP query, both `cdsp` and an
address-prefixed `remoteproc-cdsp` name satisfy that check. This routine
only detects presence; it does not boot the remote processor. The reviewed
DSP service exposes FastRPC device descriptors, not a remoteproc startup
operation. Installed handset binary hashes have not been matched, so this
is comparison evidence rather than a claim of exact installed identity.
No proprietary binaries or disassembly are included.

## Change and qualification

Restore automatic CDSP boot through the already-existing single-shot
36-second delayed worker. Keep the ADSP delay, normal remoteproc name,
PAS IDs and firmware pair unchanged. This restores the original automatic
startup policy while retaining the platform's existing firmware-mount/GPU
startup separation. No retry loop or forced recurring reset is added.

`python3 tools/testing/myron-android/tests/test_cdsp_boot.py` compiles the
actual descriptor and delayed worker, checks both profile macro settings,
and exercises one boot attempt on success and failure. The actual
qcom_q6v5_pas.o builds for ARM64 with the pinned r584948c compiler and the
local prepared kernel config. This is object qualification, not modpost,
module CRC/signature or handset qualification.

For the next complete image build, verify the same-build PAS module and
matching cdsp/cdsp_dtb firmware, then check the delayed boot result, CDSP
ready interrupt, FastRPC CDSP channel and disappearance of the 25-ms
not-up loop. Camera preview and standby still need on-device validation.
A missing firmware file or a firmware authentication/start error remains
possible and must be distinguished by the existing boot-result message.
