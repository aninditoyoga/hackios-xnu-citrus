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
#define LX_QMI_AS_IT_IS
#include <sys/param.h>
#include <sys/systm.h>

#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/ieee80211.h>
#include <linux/io.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <net/cfg80211.h>
#include <net/mac80211.h>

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

/* ---- FreeBSD runtime & LinuxKPI glue needed by ath10k ----------------------------------------- */

const uint8_t rfc1042_header[6] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00 };

void
DELAY(int usec)
{
	unsigned long long deadline;

	if (usec <= 0) {
		return;
	}
	deadline = lx_os_nanoseconds() + (unsigned long long)usec * 1000ULL;
	while ((long long)(deadline - lx_os_nanoseconds()) > 0)
		;
}

void
nanouptime(struct timespec *tsp)
{
	unsigned long long ns;

	if (tsp == NULL) {
		return;
	}
	ns = lx_os_nanoseconds();
	tsp->tv_sec = (time_t)(ns / 1000000000ULL);
	tsp->tv_nsec = (long)(ns % 1000000000ULL);
}

int
pause_sbt(const char *wmesg, sbintime_t sbt, sbintime_t pr, int flags)
{
	unsigned long long ms;

	if (sbt <= 0) {
		return (0);
	}
	ms = ((unsigned long long)(sbt >> 32) * 1000ULL) +
	    (((unsigned long long)(uint32_t)sbt * 1000ULL) >> 32);
	if (ms == 0) {
		ms = 1;
	}
	lx_pause_ms((unsigned)(ms > 0xffffffffULL ? 0xffffffffU : ms));
	return (0);
}

int
lx_qmi_send_request(struct qmi_handle *qmi, struct sockaddr_qrtr *sq,
    struct qmi_txn *txn, int msg_id, size_t largest,
    const struct qmi_elem_info *ei, const void *structure)
{
	return (qmi_send_request(qmi, sq, txn, msg_id, largest, ei, structure));
}

const struct property *
of_find_property(const struct device_node *np, const char *name, int *lenp)
{
	if (np == NULL || name == NULL) {
		return (NULL);
	}
	for (int i = 0; i < np->nproperties; i++) {
		if (np->properties[i].name != NULL &&
		    strcmp(np->properties[i].name, name) == 0) {
			if (lenp != NULL) {
				*lenp = np->properties[i].length;
			}
			return (&np->properties[i]);
		}
	}
	return (NULL);
}

const void *
of_get_property(const struct device_node *np, const char *name, int *lenp)
{
	const struct property *prop = of_find_property(np, name, lenp);

	return (prop != NULL ? prop->value : NULL);
}

int
of_property_read_string(const struct device_node *np, const char *name,
    const char **out)
{
	int len = 0;
	const char *val = of_get_property(np, name, &len);

	if (val == NULL || len <= 0) {
		return (-EINVAL);
	}
	if (out != NULL) {
		*out = val;
	}
	return (0);
}

int
linuxkpi_device_get_mac_address(struct device *dev, char *address)
{
	return (lx_os_radio_address((unsigned char *)address) ? 0 : -ENOENT);
}

void *
lkpi_devres_alloc(void (*release)(struct device *, void *), size_t size,
    gfp_t gfp)
{
	return (kzalloc(size, gfp));
}

void
lkpi_devres_add(struct device *dev, void *res)
{
}

void
lkpi_devm_kmalloc_release(struct device *dev, void *res)
{
	kfree(res);
}

struct net_device *
linuxkpi_alloc_netdev(size_t sizeof_priv, const char *name,
    uint32_t name_assign_type, void (*setup)(struct net_device *))
{
	struct net_device *ndev;

	ndev = kzalloc(sizeof(*ndev) + sizeof_priv, GFP_KERNEL);
	if (ndev == NULL) {
		return (NULL);
	}
	if (name != NULL) {
		strlcpy(ndev->name, name, sizeof(ndev->name));
	}
	ndev->name_assign_type = (int)name_assign_type;
	if (setup != NULL) {
		setup(ndev);
	}
	return (ndev);
}

void
linuxkpi_free_netdev(struct net_device *ndev)
{
	if (ndev == NULL) {
		return;
	}
	if (ndev->priv_destructor != NULL) {
		ndev->priv_destructor(ndev);
	}
	kfree(ndev);
}

void
linuxkpi_napi_enable(struct napi_struct *napi)
{
}

void
linuxkpi_napi_disable(struct napi_struct *napi)
{
}

void
linuxkpi_napi_synchronize(struct napi_struct *napi)
{
}

struct sk_buff *
linuxkpi_skb_copy(const struct sk_buff *skb, gfp_t gfp)
{
	struct sk_buff *copy;
	size_t headroom, extra_head;

	if (skb == NULL) {
		return (NULL);
	}
	headroom = (size_t)(skb->data - skb->head);
	extra_head = headroom > NET_SKB_PAD ? headroom - NET_SKB_PAD : 0;
	copy = linuxkpi_dev_alloc_skb(extra_head + skb->len, gfp);
	if (copy == NULL) {
		return (NULL);
	}
	if (extra_head > 0) {
		skb_reserve(copy, extra_head);
	}
	skb_put_data(copy, skb->data, skb->len);
	copy->protocol = skb->protocol;
	copy->priority = skb->priority;
	copy->qmap = skb->qmap;
	copy->ip_summed = skb->ip_summed;
	copy->l3hdroff = skb->l3hdroff;
	copy->l4hdroff = skb->l4hdroff;
	copy->mac_header = skb->mac_header;
	copy->mac_len = skb->mac_len;
	memcpy(copy->cb, skb->cb, sizeof(copy->cb));
	return (copy);
}

uint32_t
linuxkpi_cfg80211_calculate_bitrate(struct rate_info *rate)
{
	if (rate == NULL) {
		return (0);
	}
	if (rate->legacy != 0) {
		return (rate->legacy);
	}
	return ((uint32_t)(rate->mcs + 1) * (rate->nss ? rate->nss : 1U) * 65U);
}

struct linuxkpi_ieee80211_regdomain *
lkpi_get_linuxkpi_ieee80211_regdomain(size_t n_rules)
{
	struct linuxkpi_ieee80211_regdomain *regd;

	regd = kzalloc(sizeof(*regd) + n_rules * sizeof(regd->reg_rules[0]),
	    GFP_KERNEL);
	if (regd != NULL) {
		regd->n_reg_rules = (int)n_rules;
	}
	return (regd);
}

uint8_t
linuxkpi_ieee80211_get_tid(struct ieee80211_hdr *hdr, bool is_qos)
{
	if (hdr == NULL || (!is_qos && !ieee80211_is_data_qos(hdr->frame_control))) {
		return (0);
	}
	return (*ieee80211_get_qos_ctl(hdr) & IEEE80211_QOS_CTL_TID_MASK);
}

struct sk_buff *
linuxkpi_ieee80211_tx_dequeue(struct ieee80211_hw *hw, struct ieee80211_txq *txq)
{
	return (NULL);
}

void
linuxkpi_ieee80211_txq_get_depth(struct ieee80211_txq *txq,
    unsigned long *frame_cnt, unsigned long *byte_cnt)
{
	if (frame_cnt != NULL) {
		*frame_cnt = 0;
	}
	if (byte_cnt != NULL) {
		*byte_cnt = 0;
	}
}

void
linuxkpi_ieee80211_stop_queue(struct ieee80211_hw *hw, int queue)
{
}

void
linuxkpi_ieee80211_wake_queue(struct ieee80211_hw *hw, int queue)
{
}

void
linuxkpi_ieee80211_txq_schedule_start(struct ieee80211_hw *hw, uint8_t ac)
{
}

struct ieee80211_txq *
linuxkpi_ieee80211_next_txq(struct ieee80211_hw *hw, uint8_t ac)
{
	return (NULL);
}

void
linuxkpi_ieee80211_schedule_txq(struct ieee80211_hw *hw,
    struct ieee80211_txq *txq, bool force)
{
}
