#ifndef _LX_LINUX_OF_DEVICE_H
#define _LX_LINUX_OF_DEVICE_H

#include <linux/of.h>
#include <linux/device.h>

static inline const struct of_device_id *
of_match_device(const struct of_device_id *matches, const struct device *dev)
{
	return (NULL);
}

static inline const void *
of_device_get_match_data(const struct device *dev)
{
	return (NULL);
}

static inline int
of_dma_configure(struct device *dev, struct device_node *np, bool force_dma)
{
	return (0);
}

#endif

