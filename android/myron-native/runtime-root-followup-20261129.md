# Myron root-capture follow-up, 2026-11-29

## Reproduced BTF defect

The submitted root capture runs b5ed8bcc4a5a, before the CPUSS timeout
correction d0815ed0 and module BTF correction 900fb856. It must not be used as
a failed hardware retest of those changes.

The captured raw base BTF has SHA-256
`2c58a77850b333701daecd13458ff290a302bc84f9b2f9eac5edc3c0fc71f5a5`.
It contains 174447 types, including equal-name/equal-size composite pairs.
The raw capture and vendor executable are not included in this repository.

`tests/test_btf_captured.c` constructs split BTF references to all occurrences
of ten selected structures in a supplied raw base: file, dentry, device,
kernfs_open_file, kobject, page, address_space, class, device_node and
attribute_group. It distills, serializes, reparses and relocates the result.
For this capture it exercises 20 composites and checks names, sizes, info,
member names, offsets and resolved member sizes. It is not an exhaustive
semantic comparison of every transitive type or a kernel module-load test.

Results using the same captured base and host UBSan:

| libbpf source | Distilled base / split bytes | Result |
| --- | --- | --- |
| d0815ed0, before fix | 362 / 264 | Relocation returns EINVAL for ambiguous address_space IDs 97465/97464. |
| 900fb856 | 7542 / 128907 | All 20 composite checks pass. |

Example after building tools/bpf/resolve_btfids with OUTPUT=/tmp/btf-host/:

```sh
gcc -g -O1 -fsanitize=undefined -I tools/lib/bpf -I tools/include/uapi \
  android/myron-native/tests/test_btf_captured.c /tmp/btf-host/libbpf/libbpf.a \
  -lelf -lz -o /tmp/test-btf-captured
/tmp/test-btf-captured /path/to/vmlinux.btf
```

Use `--expect-ambiguity` only for the negative-control executable linked
against the preceding libbpf, not as a way to accept a failed fixed build.

The CPUSS production probe harness and BTF Kbuild-prerequisite checks also
pass. Production ARM64 qualification was launched in the requested oppo
repository, run [46231844415](https://github.com/yuwenhua653/oppo_oplus_realme_sm8850/actions/runs/46231844415),
using source 900fb856 and the pinned known configuration/toolchains. Its
scope is Image plus matched in-tree modules, with official KernelSU Next.
Run 46231844415 completed successfully: 355 in-tree modules and 17943 symbol
version records pass the provider/dependency/vermagic audit. KernelSU did not
change any baseline exported CRC. The downloaded archive hash matches the
GitHub artifact digest. `check_module_btf.c` also parses all 355 modules against
the matching built vmlinux successfully with host libbpf.

The new read-only BTF checker rejects absent base/module BTF and rejects an
ELF fixture containing the captured base's ambiguous pre-fix distilled data.
The equivalent post-fix ELF fixture passes. These are host parse/relocation
checks, not kernel loading tests.

Crucially, scripts/Makefile.btf enables --distill_base for external modules.
The in-tree build therefore does not exercise production external-module
distillation. A subsequent full qualification,
[46233687872](https://github.com/yuwenhua653/oppo_oplus_realme_sm8850/actions/runs/46233687872),
builds all 25 external groups from the actual device BoardConfigKernel.mk,
including SPU and video. It completes successfully with 355 in-tree and 73
external modules: 428 total. All 25753 symbol-version records pass the
provider/dependency/vermagic audit, and all 428 modules pass host BTF
parse/relocation against the matched vmlinux. All 18260 baseline exported
symbol CRCs remain unchanged after KernelSU integration. This comparison is
within the qualification build; it does not establish compatibility with the
older kernel currently running on the phone.

The downloaded diagnostics archive matches its GitHub SHA-256 digest
`aa008f45b78c5dc84accf6b4909f55b604cd312010939753970763b10466cab1`.
The complete 544993272-byte qualification archive exceeds the connector's
512-MiB limit and was not independently downloaded or hashed locally. Its
contents were checked by the successful CI job. The archive is not flashable;
final partition assembly, signatures and device loading remain unverified.

## Battery-detect pin and complete DT compositions

The root capture also reports `invalid function gpio` for the PMH0101 battery
detect pin. The SPMI GPIO driver uses `normal`, unlike the separate TLMM GPIO
function spelling. Device-tree commit fdd55b436c4d25d88092e5b1ce7e525cc2af6a7c
changes only that function string in myron-charger-common.dtsi. Pin number,
pull-up, input enable and active-low polarity are unchanged. The BMD driver
later reported successful probing even before this correction; this was a
pin configuration failure, not evidence of an entirely absent BMD device.

Host CPP/DTC 1.7.2 qualification compiles all 32 Makefile.myron targets. It
then applies the complete base/platform/board overlay profiles from device
repository commit 83bb1e170ff8755205bb436ca21ca4967002fc41,
kernel/dt-profile.json. All eight compositions pass: the four canoe variants
use 20 overlays each, and the four canoep variants use 17 each. Each before/
after flattened-tree comparison changes exactly the expected function
property; required compatible strings remain present. Existing DTC warnings
are retained. This host qualification does not validate dtb.img/dtbo.img
container tables, firmware selection or boot. It does not replace the normal
ROM build rules. An Image-only update retaining the old DT cannot deliver
this pin fix.

The source pins, per-target warning counts and per-composition property counts
are recorded in `pmic-dt-composition-validation-20261129.json`.

## Board-temperature evidence and limits

The root read still returns ENODATA for board_sensor_temp. The source marks
the value valid on a successful integer store and does not reset that flag
until reinitialization; no successful store has occurred since this instance
was loaded. The daemon is running with 96 threads and no open board-temperature
descriptor in the captured snapshot. Thread wait channels do not prove a
deadlock. Its start time is approximately 3.41 seconds after boot; the capture
does not establish when the board-temperature node first became available.

Reference executable SHA-256:
`95cad1487b0c9de8a81522392252e8ced4844af4b1cc4e27e357778d47b2df41`.
Static inspection of this repository executable shows:

- The board publisher initializer at ELF virtual address 0xad0e8 skips thread
  creation if the virtual-sensor list is empty. Its path arguments are fixed,
  nonempty strings at the observed caller 0xad628.
- The publisher at 0xad228 opens the two optional other/charge nodes, then
  opens board_sensor_temp read/write at 0xad2dc. Failure of the latter exits
  the thread. Failure of either preceding optional open does not itself exit.
- Therefore adding empty successful other/charge-node stubs would not resolve
  the established missing publisher. No such stubs are added.
- Diagnostic output is gated by the daemon's `-d` option. The supplied init
  service does not enable that option. Absence of matching log messages is
  not evidence that these initialization branches succeeded.

The captured thermal-normal.conf hash matches the repository ODM file:
`934a42f71e858ce408812658a212bc4f2ade64e739901cbee9666b8c5a129361`.
An offline check following the reference executable's AES-128-CBC call path
does not produce a valid padded/text configuration with that file. Treat
this as a pairing lead, not a proven phone diagnosis: the capture lacks a
hash of /proc/PID/exe, the live file-selection flags and resolved vendor
configuration paths. Empty decrypt/report files alone do not prove decryption
failure. Do not replace policy or copy another device's configuration based
on this observation.

SPMI type-register EIO at slaves 4/13 and the cluster-1 hardware-trip EACCES
remain open. No PMIC node is disabled, firmware error converted to success,
thermal sample fabricated or trip threshold weakened. The existing ROM
SELinux/property corrections require a ROM rebuild and cannot be supplied
by changing Image alone.
