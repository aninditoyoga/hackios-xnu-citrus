#ifndef _LX_LINUX_IOMMU_H
#define _LX_LINUX_IOMMU_H

#include <linux/types.h>
#include <linux/err.h>
#include <linux/device.h>

#define IOMMU_READ	(1 << 0)
#define IOMMU_WRITE	(1 << 1)
#define IOMMU_CACHE	(1 << 2)
#define IOMMU_NOEXEC	(1 << 3)
#define IOMMU_MMIO	(1 << 4)

struct iommu_domain {
	unsigned type;
};

static inline struct iommu_domain *
iommu_paging_domain_alloc(struct device *dev)
{
	return (ERR_PTR(-ENODEV));
}

static inline struct iommu_domain *
iommu_get_domain_for_dev(struct device *dev)
{
	return (NULL);
}

static inline void iommu_domain_free(struct iommu_domain *domain) { }
static inline int iommu_attach_device(struct iommu_domain *domain, struct device *dev) { return (-ENODEV); }
static inline void iommu_detach_device(struct iommu_domain *domain, struct device *dev) { }
static inline int iommu_map(struct iommu_domain *domain, unsigned long iova, phys_addr_t paddr, size_t size, int prot, gfp_t gfp) { return (-ENODEV); }
static inline size_t iommu_unmap(struct iommu_domain *domain, unsigned long iova, size_t size) { return (0); }
static inline phys_addr_t iommu_iova_to_phys(struct iommu_domain *domain, dma_addr_t iova) { return (0); }

#endif

