# v52 standby foundation, based on v51

The v50 handset report was approximately 60 percentage points lost during nine
hours of unplugged standby with a warm enclosure. The existing v50 boot/camera
capture is not an overnight suspend trace. v51 camera behavior is retained.

This revision fixes five source-level gaps:

* All Canoe clock voltage handoff callbacks now release CCF's separate boot
  enable/prepare references before lowering the handoff voltage floor. GCC no
  longer releases those references twice. This preserves live consumer refs.
* MCA GET and notification delayed work uses system_freezable_wq on every queue
  and rearm path. BOOTTIME expiry and stopping/GLINK generation checks remain.
* A new downstream qcom,cpucp-v2 mailbox implements the native named tx/rx
  register layout, all eight channels, and disjoint shared PDP RX masks.
  The ISR acknowledges only its owned pending bits and drains callbacks against
  channel shutdown. The existing x1e80100 driver is unchanged.
* SCMI mailbox setup publishes initialized callback context before requesting
  a channel and frees partial allocations/channels on failure. The 104-byte
  payload limit is retained so the 128-byte PDP shmem region remains valid.
* QTI OCP/alarm notification support is imported from native-kbuild commit
  23e07c3b630e3ebf252a55485d5eb49f6cb9fa66. NVMEM records are bounded; IRQ handlers
  hold regulator consumer references; boot records are not replayed as runtime
  faults. No voltage/enable votes or dummy success paths are introduced.

The CPUCP v2 layout and payload ABI come from that native branch's
`drivers/soc/qcom/qcom_cpucp.c`. As with the native provider, data's first u32
is written to the send register and NULL sends do not ring a doorbell. SCMI
headers/payloads remain in the shmem transport. The source/host tests cannot
establish that this platform firmware accepts the complete SCMI/OPP exchange.

Apply `arch/arm64/configs/vendor/myron-standby.config` over the exact v51 config.
Only QCOM_CPUCP_V2=y and REGULATOR_QTI_OCP_NOTIFIER=y are new enabled options.
The paired devicetrees change replaces the performance default with schedutil
in canoe.dtsi and canoe-v2.dtsi. Image assembly must update and inspect every
retained merged DTB: this source DT change alone does not modify stock/private
DTBs carried in existing packages. No direct firmware frequency writes are used.

Validation:

* 85 host regression programs pass, including five new suites for CCF handoff,
  shared CPUCP IRQ isolation, early SCMI callbacks/allocation rollback, OCP
  record handling and charging queue/expiry semantics.
* Nine affected provider objects compile as ARM64 with v51's pinned Android
  clang 22.0.1, Rust 1.93.1, bindgen 0.71.1 and pahole 1.30. The final generated
  config passes the exact v51-plus-two-options guard; rustavailable and prepare
  pass with Rust/CFI/BTF/signing retained. This is not a full-image/ABI result.
* The build recipe preserves v51 Rust/CFI/BTF/signing and allows only the two
  reviewed config additions. It rebuilds the complete kernel and 102 matching
  module providers, and requires signed Canoe/CanoeP guest loads before export.
  These full-build/load checks are separate from the completed host/C checks.

Known remaining gaps:

* OCP was only one source of sync_state waits. SPSS, CVP/VIDC and clock suppliers,
  DP, selected unsupported QUP instances, DCVS/cooling and fingerprint still
  require driver/board integration. No global fw_devlink bypass or premature
  regulator/interconnect vote release was added.
* Factory cluster policy and CPUSS/RPMh v6/v4 statistics bindings still require
  adaptation. Existing PSCI OSI topology and RSC sleep/wake paths are retained.
* Physical CPU policies, OCP IRQ delivery, runtime clock gating, display and
  camera regression, suspend/resume and overnight energy use remain unverified.
  This revision is not a claim that all standby drain is fixed.
* Native fast charging and fingerprint are not enabled by this profile.
