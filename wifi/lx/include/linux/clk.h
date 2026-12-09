#ifndef _LX_LINUX_CLK_H
#define _LX_LINUX_CLK_H

#include <linux/types.h>
#include <linux/err.h>
#include <linux/device.h>

struct clk {
	const char *name;
};

struct clk_bulk_data {
	const char *id;
	struct clk *clk;
};

static inline struct clk *clk_get(struct device *dev, const char *id) { return (NULL); }
static inline struct clk *devm_clk_get(struct device *dev, const char *id) { return (NULL); }
static inline struct clk *devm_clk_get_optional(struct device *dev, const char *id) { return (NULL); }
static inline void clk_put(struct clk *clk) { }
static inline int clk_prepare_enable(struct clk *clk) { return (0); }
static inline void clk_disable_unprepare(struct clk *clk) { }
static inline int clk_set_rate(struct clk *clk, unsigned long rate) { return (0); }
static inline unsigned long clk_get_rate(struct clk *clk) { return (0); }

static inline int devm_clk_bulk_get(struct device *dev, int num_clks, struct clk_bulk_data *clks) { return (0); }
static inline int devm_clk_bulk_get_optional(struct device *dev, int num_clks, struct clk_bulk_data *clks) { return (0); }
static inline int clk_bulk_prepare_enable(int num_clks, const struct clk_bulk_data *clks) { return (0); }
static inline void clk_bulk_disable_unprepare(int num_clks, const struct clk_bulk_data *clks) { }

#endif

