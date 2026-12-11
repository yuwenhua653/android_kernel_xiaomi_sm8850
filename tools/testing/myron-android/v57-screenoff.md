# v57: Canoe wake interrupt configuration and RPMh error propagation

Base: 07d85f39e703f56f12661a7478cffeb2f4e98f3c (v56).
The handset report is stable screen-on operation, then reset about one minute
following unplug and screen-off. The supplied v56 capture covers one boot for
about two minutes with 204 successful commands, no captured reset or suspend,
and an effective CDSP diagnostic hold. Readable archived crash data is older
than v56. This is not evidence establishing a particular fatal instruction.

## Source fixes

1. The retained Canoe DT supplies the PDC GIC SPI type bank as resource 1,
   0x179600f0, size 0xf4. All eight final merged board DTBs agree, have no
   qcom,scm-spi-cfg flag, and all 24 mapping ranges fit the resource. The generic
   6.18 PDC driver ignored this bank. Restore the native edge/level programming
   for qcom,canoe-pdc, using the described resource and GIC hwirq minus 32.
   Serialize shared-word updates with the PDC lock, preserve neighboring bits
   and IRQ enable bits, check the end-exclusive range before MMIO, and drain
   writes. GIC type rejection leaves both PDC banks unchanged. Unrelated PDCs
   retain the no-extra-bank path. Reject secure-bank DTs rather than mapping a
   secure register directly; secure access is outside this board integration.
   Missing/malformed required Canoe resources fail initialization visibly.
2. RPMh flush_batch() previously broke only the inner loop after a failed TCS
   write. A succeeding later batch could overwrite the error, allowing
   rpmh_flush() to clear dirty with an incomplete sleep/wake set. Return the
   first failure immediately. Existing rpmh_flush() then preserves dirty and
   the next idle attempt invalidates and rewrites the full set.

These fixes do not disable suspend, bypass RPMh errors, change rail values,
remove watchdog protection, or prove the handset reboot has been solved.
CDSP remains held as in v56; camera/fast-charge/fingerprint qualification has
not advanced in this revision. No DTB/DTBO or release configuration change.

## References

Native Canoe SPI layout/semantics:
https://github.com/yuwenhua653/android_kernel_xiaomi_sm8850/blob/23e07c3b630e3ebf252a55485d5eb49f6cb9fa66/drivers/irqchip/qcom-pdc.c

Android's binding explains the optional GIC interface bank and secure flag:
https://android.googlesource.com/kernel/common/+/170fc3254c0e30240369d3bb6c88ffe6d1bf86d5/Documentation/devicetree/bindings/interrupt-controller/qcom,pdc.txt

Reviewed pinned Android Common 6.18.67 and Qualcomm 6.18.63 PDC/RPMh sources:
https://android.googlesource.com/kernel/common/+/3a182c7628ca5d85d08438b5772e0033a5a6b35a/
https://github.com/qualcomm-linux/kernel/tree/8f01eb6284fd6a3accfac8cbc6e7522df72fbf38
Neither inspected PDC file implements this retained native resource contract.
The RPMh fix is a local correction, not represented as an upstream backport.

## Validation and limits

* Production-function extraction tests cover five IRQ trigger types, converted
  parent IRQ numbering, boundary/invalid IRQs, shared-word preservation, GIC
  rejection, generic no-bank behavior, secure-property rejection and mapping
  failures. No guessed register offsets or hardware accesses in host tests.
* RPMh fault injection fails each of six messages over three separate batches.
  It checks immediate failure, dirty preservation, no next-wakeup commit,
  complete successful retry, clean-cache and contended-lock paths. The v56
  function fails the same runtime assertion by returning false success.
* 91 PASS groups in the complete host driver suite, including these two tests.
* Both changed production objects compile for ARM64, retaining local CFI.
  Local object testing omits Rust/BTF/module signing; release CI retains them.
* All eight retained merged DTBs pass the bank and mapping bounds audit.
* Diff checkpatch: zero errors/warnings/checks excluding commit metadata checks.

Full signed Image/modules and Canoe/CanoeP guest-load CI is separate. QEMU
cannot verify physical PDC wake routing, SoC power collapse or handset reset.
The next physical test must include unplugged screen-off and repeated wake,
then a fresh retained v57 record if reset remains.
