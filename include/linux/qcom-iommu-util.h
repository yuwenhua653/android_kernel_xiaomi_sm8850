/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_IOMMU_UTIL_H
#define _LINUX_QCOM_IOMMU_UTIL_H

#include <linux/types.h>

struct iommu_domain;

struct qcom_iommu_fault_ids {
	u32 bid;
	u32 pid;
	u32 mid;
};

/* Call from the context fault handler, before bank status is acknowledged. */
int qcom_iommu_get_fault_ids(struct iommu_domain *domain,
			     struct qcom_iommu_fault_ids *ids);

#endif
