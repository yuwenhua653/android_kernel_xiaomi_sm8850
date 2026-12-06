/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_QCOM_SMMU_CONTEXT_H
#define _LINUX_QCOM_SMMU_CONTEXT_H

#include <linux/bits.h>
#include <linux/types.h>

/* Additional fault reasons for the downstream Adreno context banks. */
#define IOMMU_FAULT_TRANSLATION		BIT(2)
#define IOMMU_FAULT_PERMISSION		BIT(3)
#define IOMMU_FAULT_EXTERNAL		BIT(4)
#define IOMMU_FAULT_TRANSACTION_STALLED	BIT(5)

struct iommu_domain;

int qcom_iommu_get_context_bank_nr(struct iommu_domain *domain);
int qcom_iommu_get_asid_nr(struct iommu_domain *domain);

struct qcom_kgsl_csw;
struct qcom_kgsl_csw *qcom_kgsl_csw_alloc(struct iommu_domain *domain,
					  unsigned long iova, size_t size);
void qcom_kgsl_csw_free(struct qcom_kgsl_csw *csw);

struct notifier_block;
int qcom_smmu_register_fault_notifier(struct iommu_domain *domain,
				     struct notifier_block *notifier);
void qcom_smmu_unregister_fault_notifier(struct iommu_domain *domain,
					struct notifier_block *notifier);
#endif
