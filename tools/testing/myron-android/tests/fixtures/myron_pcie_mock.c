// SPDX-License-Identifier: GPL-2.0-only
/* Verify the Canoe PCIe consumer API in a guest with a generic Root Port. */
#include <linux/module.h>
#include <linux/msm_pcie.h>
#include <linux/of.h>
#include <linux/pci.h>

static int __init myron_pcie_mock_init(void)
{
	struct pci_dev *port = NULL;
	bool found = false;

	if (!of_machine_is_compatible("linux,dummy-virt"))
		return -ENODEV;

	for_each_pci_dev(port) {
		if (!pci_is_pcie(port) || pci_pcie_type(port) != PCI_EXP_TYPE_ROOT_PORT)
			continue;
		device_lock(&port->dev);
		found = !port->dev.driver || strcmp(port->dev.driver->name, "pci-msm-rc");
		device_unlock(&port->dev);
		pci_dev_put(port);
		break;
	}
	if (!found)
		return -ENODEV;

	if (msm_pcie_enumerate(0) != -EPROBE_DEFER ||
	    msm_pcie_deenumerate(0) != -EPROBE_DEFER ||
	    msm_pcie_set_target_link_speed(0, 0, false) != -EPROBE_DEFER)
		return -EIO;
	if (msm_pcie_enumerate(U32_MAX) != -EINVAL ||
	    msm_pcie_deenumerate(U32_MAX) != -EINVAL ||
	    msm_pcie_set_target_link_speed(U32_MAX, 0, false) != -EINVAL)
		return -EINVAL;

	pr_info("MYRON_VM_PCIE_CLIENT_OK generic root port, absent Canoe supplier, invalid index\n");
	return 0;
}
module_init(myron_pcie_mock_init);
MODULE_DESCRIPTION("Myron PCIe consumer API test on QEMU virt");
MODULE_LICENSE("GPL");
