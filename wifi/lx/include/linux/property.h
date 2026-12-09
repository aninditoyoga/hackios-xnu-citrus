#ifndef _LX_LINUX_PROPERTY_H
#define _LX_LINUX_PROPERTY_H

#include_next <linux/property.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/device.h>

static inline int
device_property_read_u32(const struct device *dev, const char *propname, u32 *val)
{
	return (-EINVAL);
}

static inline bool
device_property_read_bool(const struct device *dev, const char *propname)
{
	return (false);
}

static inline bool
device_property_present(const struct device *dev, const char *propname)
{
	return (false);
}

static inline const void *
device_get_match_data(const struct device *dev)
{
	return (NULL);
}

#endif

