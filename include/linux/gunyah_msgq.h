/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_GUNYAH_MSGQ_H
#define _LINUX_GUNYAH_MSGQ_H

#include <linux/gunyah.h>

struct gunyah_msgq_pair {
	u64 tx;
	u64 rx;
};

int gunyah_rm_get_msgq_pair(u16 vmid, u32 label, struct gunyah_msgq_pair *pair);

/* Single-extent loan to one or two remote VMs. The platform owner controls
 * SCM assignment separately. A lost LEND reply leaves ownership uncertain.
 */
int gunyah_rm_lend_range(phys_addr_t phys, size_t size,
			 const struct gunyah_rm_mem_acl_entry *acl,
			 unsigned int count, u32 *handle, bool *uncertain);
int gunyah_rm_reclaim_range(u32 handle);

#endif
