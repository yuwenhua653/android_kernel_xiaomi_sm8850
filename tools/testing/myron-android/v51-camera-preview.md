# v51 camera preview follow-up

The v50 handset capture (2026-12-09 20:57 local) confirms build #50 and five
CameraService devices, instead of v49's zero devices. The previous CAMNOC
startup timeout and legacy iommu_set_fault_handler warnings are absent.
The main OVX9500 sensor is acquired, but the first IFE2 start fails:

- cam_cpas_start_drv_for_dev: 9545000.rsc:drv@2, rc=-19.
- cam_vfe_enable_soc_resources: CPAS start failed; ISP cannot start.
- Repeated Lucid PLL latch failed messages accompany camera start/stop.
- Subsequent attempts include CESTA channel-switch -16 and cleanup errors.

The RSC device was returned by rpmh_get_device and used to cache its votes.
The camera helper adds an exact generic major-version==3 gate that the
native hw-channel implementation does not have. The native driver chooses
its fixed hw-channel register table from qcom,hw-channel after checking
TCS capacity, independently of the generic revision. Follow that contract
only in the existing Canoe/Canoep, cam_rsc, hw-channel path, whose probe
already verifies three DRVs, two channels and exact DT offsets/strides.
Match the native per-channel capacity check (one wake plus one sleep TCS),
while the mapped-resource bound still covers both banks/four slots. Keep
command capacity, bank limits and all completion errors.
Print raw revision/capacity once per DRV, and on capacity errors, so a further
failure is distinguishable. The capture does not reveal the raw revision;
do not infer a particular revision value or claim physical recovery yet.

The Lucid/Taycan set-rate helper also lacks the native RESET-state handling.
RESET disables the latch interface, so waiting for its ACK is invalid;
L/ALPHA are latched when the PLL leaves RESET. Skip that handshake only for
Lucid/Taycan in RESET, preserve RUN/STANDBY ACK and lock failures, and retain
the existing Trion behavior. Propagate MMIO errors instead of operating on
an unchecked mode value or claiming that failed rate writes succeeded.

Primary comparison source: this repository's myron/native-kbuild commit
23e07c3b630e3ebf252a55485d5eb49f6cb9fa66:
- drivers/soc/qcom/rpmh-rsc.c: rpmh_rsc_probe and hw-channel table selection.
- drivers/clk/qcom/clk-alpha-pll.c: __alpha_pll_lucid_5lpe_set_rate
  (blob 51a64ed9aa5a3abf5e52005ec1d87dfb8af515d8).

Host tests exercise all three DRVs and generic revisions with valid/invalid
capacity, existing timeout/late-ACK handling, RESET vs RUN/STANDBY, original
Trion behavior, rate margins, calibration-bit preservation and every MMIO
error return in the rate update. ARM64 objects and the full host suite pass.
Final signed build, image readback and handset preview are separate gates.

No timeout is treated as success and no camera, thermal or charging bypass
is enabled. The v48 configuration and v50 camera module source are retained;
these changes do not enable native fast charging or fingerprint. CESTA and
sensor/firmware errors must be reassessed after the first hardware-start
failure is removed; no claim is made that they are all secondary.
