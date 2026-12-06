// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/of.h>

/* Linked with the same ipa_elf_dump.o as ipam, using a separate dump table. */
struct ipa3_context;
struct gsi_ctx;
extern struct gsi_ctx *gsi_ctx;
struct ipa3_context *ipa3_get_ctx(void);
void *ipa3_get_ipc_logbuf(void);
void ipa_ssr_driver_dump_init(struct ipa3_context *ipa, struct gsi_ctx *gsi);
int ipa_ssr_driver_dump_deinit(void);
int ipa_ipc_logs_register_each_page(char *name);
int ipa_ssr_driver_dump_unregister_region(char *name);

static int __init myron_ipa_dump_test_init(void)
{
	struct ipa3_context *ipa = ipa3_get_ctx();
	int ret;

	if (!of_machine_is_compatible("linux,dummy-virt"))
		return -ENODEV;
	if (!ipa || !gsi_ctx || ipa3_get_ipc_logbuf())
		return -EINVAL;

	ipa_ssr_driver_dump_init(ipa, gsi_ctx);
	ret = ipa_ipc_logs_register_each_page("ipc_logs");
	if (!ret)
		ret = ipa_ssr_driver_dump_unregister_region("ipa_ctx");
	if (!ret)
		ret = ipa_ssr_driver_dump_unregister_region("gsi_ctx");
	ipa_ssr_driver_dump_deinit();
	if (!ret)
		pr_info("MYRON_VM_IPA_DUMP_OK registered IPA and GSI with no IPC logger\n");
	return ret;
}
module_init(myron_ipa_dump_test_init);
MODULE_DESCRIPTION("Exercise IPA post-firmware dump setup on the QEMU virt machine");
MODULE_LICENSE("GPL");
