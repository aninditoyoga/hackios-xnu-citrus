#ifndef _LX_LINUX_REGULATOR_CONSUMER_H
#define _LX_LINUX_REGULATOR_CONSUMER_H

#include <linux/types.h>
#include <linux/err.h>
#include <linux/device.h>

struct regulator;

struct regulator_bulk_data {
	const char *supply;
	struct regulator *consumer;
	int init_load_uA;
	int ret;
};

static inline struct regulator *devm_regulator_get_optional(struct device *dev, const char *id) { return (NULL); }
static inline int regulator_enable(struct regulator *r) { return (0); }
static inline int regulator_disable(struct regulator *r) { return (0); }
static inline int devm_regulator_bulk_get(struct device *dev, int num, struct regulator_bulk_data *consumers) { return (0); }
static inline int regulator_bulk_get(struct device *dev, int num, struct regulator_bulk_data *consumers) { return (0); }
static inline int regulator_bulk_enable(int num, struct regulator_bulk_data *consumers) { return (0); }
static inline int regulator_bulk_disable(int num, struct regulator_bulk_data *consumers) { return (0); }
static inline void regulator_bulk_free(int num, struct regulator_bulk_data *consumers) { }

#endif

