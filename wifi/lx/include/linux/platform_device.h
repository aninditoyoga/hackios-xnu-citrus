#ifndef _LX_LINUX_PLATFORM_DEVICE_H
#define _LX_LINUX_PLATFORM_DEVICE_H
#define _LINUXKPI_LINUX_PLATFORM_DEVICE_H

#include <linux/kernel.h>
#include <linux/err.h>
#include <linux/device.h>
#include <linux/fwnode.h>
#include <linux/ioport.h>

struct platform_device {
	const char			*name;
	int				id;
	bool				id_auto;
	struct device			dev;
};

struct platform_device_info {
	struct device			*parent;
	struct fwnode_handle		*fwnode;
	const char			*name;
	int				id;
	const struct resource		*res;
	unsigned int			num_res;
	const void			*data;
	size_t				size_data;
	u64				dma_mask;
};

struct platform_driver {
	int				(*probe)(struct platform_device *);
	void				(*remove)(struct platform_device *);
	void				(*shutdown)(struct platform_device *);
	struct device_driver		driver;
};

#define dev_is_platform(dev)		(false)
#define to_platform_device(d)		container_of(d, struct platform_device, dev)

static inline struct platform_device *
platform_device_register_full(const struct platform_device_info *pdevinfo)
{
	return (ERR_PTR(-ENODEV));
}

static inline void *
platform_get_drvdata(const struct platform_device *pdev)
{
	return (dev_get_drvdata(&pdev->dev));
}

static inline void
platform_set_drvdata(struct platform_device *pdev, void *data)
{
	dev_set_drvdata(&pdev->dev, data);
}

static inline struct resource *
platform_get_resource_byname(struct platform_device *dev, unsigned int type, const char *name)
{
	return (NULL);
}

static inline int
platform_get_irq(struct platform_device *dev, unsigned int num)
{
	return (-ENXIO);
}

static inline int
platform_driver_register(struct platform_driver *pdrv)
{
	return (-ENXIO);
}

static inline void
platform_driver_unregister(struct platform_driver *pdrv)
{
}

static inline int
platform_driver_probe(struct platform_driver *pdrv,
    int (*pd_probe_f)(struct platform_device *))
{
	return (-ENODEV);
}

static inline void *
dev_get_platdata(struct device *dev)
{
	return (NULL);
}

static inline int
platform_device_register(struct platform_device *pdev)
{
	return (0);
}

static inline void
platform_device_unregister(struct platform_device *pdev)
{
}

#define module_platform_driver(__platform_driver)

#endif
