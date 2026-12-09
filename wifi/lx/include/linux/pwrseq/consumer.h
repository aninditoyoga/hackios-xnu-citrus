#ifndef _LX_LINUX_PWRSEQ_CONSUMER_H
#define _LX_LINUX_PWRSEQ_CONSUMER_H

#include <linux/types.h>
#include <linux/err.h>
#include <linux/device.h>

struct pwrseq_desc;

static inline struct pwrseq_desc *
devm_pwrseq_get(struct device *dev, const char *target)
{
	return (NULL);
}

static inline int pwrseq_enable(struct pwrseq_desc *desc) { return (0); }
static inline int pwrseq_disable(struct pwrseq_desc *desc) { return (0); }
static inline int pwrseq_power_on(struct pwrseq_desc *desc) { return (0); }
static inline int pwrseq_power_off(struct pwrseq_desc *desc) { return (0); }

#endif

