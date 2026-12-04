/*
 * WCN3980 (SNOC) bus glue for ath10k under HackiOS / LinuxKPI.
 *
 * Exposes the four entry points expected by XNU (bsd/sys/redwood_lx.h):
 *   lx_prepare(), lx_start(), lx_stop(), lx_transmit()
 *
 * Unlike ath11k's lx_bus.c (which targets WCN6750), ath10k on SM6115 (citrus)
 * uses SNOC + QMI WLFW (snoc.c / qmi.c). This file provides the initial
 * platform/SNOC scaffolding and ties lx_80211 into ath10k_mac_ops.
 */
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/skbuff.h>

#include "core.h"
#include "ce.h"
#include "debug.h"
#include "hif.h"
#include "htc.h"
#include "qmi.h"
#include "snoc.h"

#include <lx_os.h>
#include "lx.h"

static struct ath10k *volatile g_ar;
static bool g_prepared;

int
lx_prepare(void)
{
	int err;

	if (g_prepared)
		return 0;
	err = lx_base_init();
	if (err)
		return err;
	err = lx_pool_init();
	if (err)
		return err;
	lx_tell("ath10k-lx: prepare (WCN3980 SNOC scaffolding)\n");
	g_prepared = true;
	return 0;
}

int
lx_start(void)
{
	int err;

	err = lx_prepare();
	if (err)
		return err;
	if (!g_ar) {
		lx_tell("ath10k-lx: start deferred -- WCN3980 SNOC probe not yet bound\n");
		return -ENODEV;
	}
	return lx_station_offer();
}

void
lx_stop(void)
{
	if (!g_prepared)
		return;
	if (g_ar)
		lx_station_withdraw();
	g_prepared = false;
}

int
lx_transmit(const unsigned char *frame, unsigned long length)
{
	if (!g_ar)
		return -ENETDOWN;
	return lx_station_send(frame, length);
}
