# v50 CAMNOC parent propagation

v49 physical-device capture confirms build #49, camera.ko loaded, and boot completed.
CPAS bind fails before sensor enumeration: CAMNOC RT AXI prepare returns -ETIMEDOUT.
CRM's active BW vote is 0xe00000c8 (200 MHz), IRQ enable=1, pending=0,
in_progress=1. CameraService reports zero cameras. These observations do not
show a lost pending interrupt or a camera application permission failure.

The port's cam_determine() returned the LUT frequency without best_parent_hw
and best_parent_rate. The native Qualcomm clk_rcg2_crmc_determine_rate() also
runs clk_rcg2_determine_rate(), which selects and rounds the LUT parent. At the
CPAS initial LOW_SVS_D1 setting both AHB sources use PLL6, whereas CAMNOC uses
PLL0. The explicit PLL0 entry in CPAS's clock list comes after CAMNOC. Omitting
CCF parent selection can therefore submit a CRM vote before its PLL is prepared.

Preserve the parent and pre-divider input rate while scanning the LUT, and
return the rounded parent rate to CCF. Leave hardware mux programming with CRM;
retain the existing timeout error and fail-closed module binding behavior.

Validation: all host regression groups pass (including CAMNOC 200 MHz selecting
its 600 MHz parent, maximum LUT request, parent errors, rate bounds and balanced
runtime PM); removing parent propagation makes the new test fail. The ARM64
camcc-canoe.o target builds. Full signed build and physical-device validation
remain separate gates; this source fix does not yet prove camera recovery.

Additional observed issue: cam_smmu calls iommu_set_fault_handler() on the
existing DMA domain, which is rejected by Linux 6.18's cookie ownership check.
It is distinct from the CPAS timeout. The follow-up v50 revision replaces it
with the existing ARM SMMU DMA-safe observer API. IRQ delivery only saves a
syndrome snapshot and queues work; the worker drains all coalesced arrivals.
Observers start after all camera components bind, and stop/drain before any
component teardown. Tests cover callback holes, OOM, fault budgets, partial
registration rollback, snapshot ordering and stop/restart; camera objects build.
Fast charge and fingerprint enablement are unchanged by this patch.

Final CCF contract correction: Linux 6.18 clk_hw_round_rate() returns an
unsigned rate and folds provider errors into zero. Use an initialized parent
request with __clk_determine_rate() instead, preserve its error, reject a zero
parent rate and retain controller runtime access through the parent query.
The regression now uses the actual int-returning API contract, checks that
failed/zero-rate queries leave the caller's parent selection untouched and
requires active runtime PM throughout the query. The earlier host stub's
negative return from clk_hw_round_rate() was not a valid 6.18 API model.
