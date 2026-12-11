# v60 NFC dependency and power lifecycle repair

The v59 six-image build had no nxp-nci module although its merged DT enables qcom,sn-nci. NFC repeatedly times out waiting for its HAL while the character device is missing. The main standby blocker remains repeated WLAN firmware PF58/PCIe wakeups; this NFC change does not claim to solve it.

Changes: a native QTEE client only queries the hardware-state service (UID 0x108), operation 1, peripheral 0x506, through implicit kernel VM credentials. Secure ownership is preserved; malformed responses and transport errors never become non-secure. Feature absence is accepted only at the documented service/query stages. Output sizes, state values and all object references are checked.

NXP code selects this API on CONFIG_QCOM_CANOE_SMCINVOKE, uses controller-relative TLMM CLKREQ wake setup, and retains legacy interfaces on older kernels. GPIO ownership is per device, post-init failures propagate and roll back, deferred BOB1 providers are retried, error pointers are not dereferenced, and IRQ wake setup/teardown errors retain retry state. The module is built from source and added to the signed dependency graph (104 modules).

Validation: native NFC QTEE object, five NXP source objects and linked ARM64 nxp-nci.o; full host driver regression output has 100 PASS groups including three new NFC groups. The only new external dependency is qcom_qtee_nfc_get_state, provided by this kernel. CI must still validate full release signatures, BTF, CRCs and Canoe/CanoeP loading. Real NFC operation, secure-world response, suspend/wake and standby consumption remain hardware gates.

WLAN: PF58 maps to firmware page fault, not packet filtering. Current MHI lacks the vendor fast-PM implementation required for DRV; do not advertise DRV or suppress genuine wake events to hide the observed storm. Firmware behavior and the non-DRV/DRV path need separate validation. Preserve v59 PCIe/CNSS/QRTR fixes and the existing CDSP diagnostic hold.
