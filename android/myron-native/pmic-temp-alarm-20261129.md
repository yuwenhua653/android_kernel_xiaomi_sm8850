# PMIC temperature-alarm subtype support

This branch backports upstream Linux GEN2 revision 2 and LITE temperature-alarm support to the existing 6.12 driver. GEN1 and earlier GEN2 operation retain their existing paths, including stage-2 shutdown erratum protection. Device-tree trip temperatures are unchanged.

## Upstream source

| Upstream commit | Change |
| --- | --- |
| 703f13285a6c | Per-subtype data and callbacks |
| 1f835c6a4c84 | Threshold synchronization/configuration callbacks |
| 348e10471574 | GEN2 revision 2 independent DAC thresholds |
| 97d4d7742d09 | LITE warning/shutdown registers and interrupt status |
| 51c262cf2aa9 | Correct temperature-map row indexing in both memcpy calls |

Source:
https://github.com/torvalds/linux/commit/97d4d7742d0986426cc48f58b6baae04953eae04
https://github.com/torvalds/linux/commit/51c262cf2aa9dfd97591e570d4e82af493ad1689

The indexing correction is required alongside the subtype refactor.

## Public build validation

[GitHub Actions run 46235265358](https://github.com/yuwenhua653/oppo_oplus_realme_sm8850/actions/runs/46235265358) completed successfully using production source c440c7a4a18b9e9a2063d63e8130b8eeec204873. Later branch commits change only tests and documentation.

- ARM64 Image with official KernelSU Next compiled through standard Kbuild.
- All 25 native external module groups compiled.
- 355 in-tree plus 73 external modules passed the provider/dependency/vermagic audit: 428 modules and 25754 symbol-version records.
- All 428 module BTF records passed host parse/relocation with zero failures.
- All 18260 baseline exported CRCs remained unchanged after KernelSU integration. This comparison does not establish compatibility with an older installed kernel.
- CI passed the original 268922 production-helper threshold/status cases plus invalid-input and injected register-I/O checks.

The branch adds 80 more legacy stage-2 protection regression cases, passing locally against the identical driver: 269002 cases total. The tests use host register simulation and UBSan/bounds instrumentation. A negative control restoring the incorrect map indexing is rejected.

## Qualification limits

The CI archives are explicitly NOT-FLASHABLE. They do not validate final ROM partition assembly, DT image container tables, kernel module loading/signatures, PMIC silicon or interrupt delivery. Normal ROM build rules remain unchanged.

After a matched build and boot, verify registration of the PMIH010x LITE thermal zone and inspect probe errors. Do not deliberately heat the device to test shutdown. Separate firmware/SPMI transport and userspace temperature-publication issues are not resolved by this driver change.
