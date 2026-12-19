// SPDX-License-Identifier: GPL-2.0
/*
 * k419-hybrid: compatibility shim for the ASUS "Motopia" port-event hook.
 *
 * Vendor 4.19.183 bcm_enet.ko calls mtpa_port_event(dev, -1, 1/2) from
 * phy_link_change_cb() on link down/up and ignores the return value.  The
 * vendor Motopia driver keeps a per-net_device event list and broadcasts a
 * netlink notification to the userspace motopia daemon.  It does not touch
 * packet paths, DMA, PHY or RDMA state.
 *
 * The Motopia driver is not part of the GPL/merlin kernel tree and no
 * motopia userspace daemon is present in our initrd.  Provide a no-op
 * notification sink so bcm_enet.ko can load; link state itself is still
 * handled normally by netif_carrier_on/off and the phy callbacks around it.
 */
#include <linux/export.h>
#include <linux/netdevice.h>

int mtpa_port_event(struct net_device *dev, int event, int flags)
{
	if (dev)
		netdev_dbg(dev, "mtpa_port_event(event=%d flags=0x%x) ignored\n",
			   event, flags);
	return 0;
}
EXPORT_SYMBOL(mtpa_port_event);
