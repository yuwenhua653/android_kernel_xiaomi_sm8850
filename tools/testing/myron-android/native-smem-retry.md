# Native MCA SMEM acquisition retry

The full native configuration qualification run 48266208442 compiled and linked
all kernel modules and passed 2634 import CRC checks for 60 staged providers. Its
first QEMU module-load pass stopped at mca_qcom_smem with errno 517: the virtual
board has no Qualcomm SMEM provider.

This also exposed a real initialization defect: returning -EPROBE_DEFER from
module_init unloads the module rather than placing a device on the deferred
probe list. Therefore an early native module load could permanently strand
MCA dependents even after SMEM became available.

Load the helper independently of optional boot-state telemetry. Acquire the
36-byte vendor item on demand under a mutex and retry failed acquisition on the
next read. Preserve the original allocation/get errors and reject short items;
never report unavailable state as a successful value. Cache only the validated,
borrowed mapping and read its live field on each call. Do not free that mapping.

All current callers are sleepable: buck vote callbacks already run under the
voter mutex; thermal calls originate in work/sysfs/cooling-device policy paths;
the fuel-gauge call runs in its monitoring work. They already retain ordinary
thermal/current policy when the getter returns a negative result. This change
does not alter those policies or synthesize the zero-speed boot flag.

Validation: verbatim-function host tests cover absent supplier, ENOMEM/EIO,
NULL/short item, existing allocation, retry after supplier availability, live
cached reads, and borrowed mapping release. ARM64 object compilation and the
full existing host regression suite pass. Full production-config signing and
QEMU loading must be rerun. No physical charging result is claimed.
