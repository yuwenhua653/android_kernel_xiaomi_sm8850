# PMIC temperature-alarm subtype support

The supplied Myron root capture reports, at 1.733910 seconds:
`spmi-temp-alarm ... pmih010x-temp-alarm-lite@c00: invalid type 0x09 or subtype 0xc0`.
The pre-change driver accepts only GEN1 (0x08) and GEN2 (0x09), so it rejects
the LITE peripheral even though the paired device tree enables its thermal zone.
This is distinct from the SPMI bus errors at slaves 4/13, the cluster-1 hardware
trip permission failure, and the userspace board-temperature publisher.

## Upstream backport

The following upstream Linux changes apply to the existing 6.12 driver without
hand editing their implementation. The earlier stage-2 shutdown erratum fix
is already present and is retained.

| Commit in torvalds/linux | Purpose |
| --- | --- |
| 703f13285a6c5d94e67e5fe2a8c15ee51e1d76ca | Per-subtype data and callbacks |
| 1f835c6a4c844d7667ba0f8e47e685549719f0d6 | Threshold synchronization/configuration callbacks |
| 348e104715744f4c97fb3408ee91b543eedc8af1 | GEN2 revision 2 independent DAC thresholds |
| 97d4d7742d0986426cc48f58b6baae04953eae04 | LITE warning/shutdown registers and interrupt status |
| 51c262cf2aa9dfd97591e570d4e82af493ad1689 | Correct temperature-map row indexing in both memcpy calls |

The last fix is required: the original refactor indexes a pointer to the
complete temperature map rather than dereferencing it before selecting a row.
Do not import the subtype series without this correction.

Authors and upstream review/provenance are recorded in the linked commits:
https://github.com/torvalds/linux/commit/97d4d7742d0986426cc48f58b6baae04953eae04
https://github.com/torvalds/linux/commit/51c262cf2aa9dfd97591e570d4e82af493ad1689

No DT thermal trip is edited. The existing PMIH010x LITE zone supplies 125000,
135000 and 145000 mC. The middle trip is software-only; the warning and shutdown
registers use the existing first and third trips. This backport enables the
upstream hardware-specific programming path; it is not a new temperature policy.

## Validation

`python3 android/myron-native/tests/test_spmi_temp_alarm.py --kernel-root .`
extracts and executes the production helpers with simulated register I/O and
UBSan/bounds instrumentation. It passes 269002 threshold/status combinations
plus invalid-input and injected I/O-error checks. Coverage includes all legacy
threshold rows, all status-byte encodings, all integer-millidegree LITE/DAC
ranges, preservation of unrelated LITE register bits, unchanged cached values
after failed writes, and the existing LITE DT trip values. The final 80 cases
exercise the legacy stage-2 shutdown-protection path across both temperature
maps, protection settings, ADC availability and ten requested temperatures.

A negative control restoring the pre-fix temperature-map indexing is rejected.
`git diff --check` passes. Full ARM64 production qualification is running in
[46235265358](https://github.com/yuwenhua653/oppo_oplus_realme_sm8850/actions/runs/46235265358)
against production source c440c7a4a18b9e9a2063d63e8130b8eeec204873. That run
contains the original 268922 helper cases; the 80 additional legacy-protection
cases pass locally against the identical production driver. Subsequent changes
only extend tests and documentation. Host tests do not emulate PMIC silicon,
interrupt delivery, thermal-framework integration or a physical over-temperature
event.

After a matched build and boot, verify that the LITE invalid-subtype error has
disappeared and the PMIH010x LITE thermal zone is registered. Do not deliberately
heat the device to test shutdown. The separate SPMI, hardware-trip and userspace
board-temperature issues remain open.
