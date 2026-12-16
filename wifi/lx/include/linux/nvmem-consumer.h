#ifndef _LX_LINUX_NVMEM_CONSUMER_H
#define _LX_LINUX_NVMEM_CONSUMER_H

#include <linux/types.h>
#include <linux/err.h>
#include <linux/device.h>

struct nvmem_cell;

static inline struct nvmem_cell *
devm_nvmem_cell_get(struct device *dev, const char *id)
{
	return (ERR_PTR(-EOPNOTSUPP));
}

static inline void *
nvmem_cell_read(struct nvmem_cell *cell, size_t *len)
{
	return (ERR_PTR(-EOPNOTSUPP));
}

#endif

