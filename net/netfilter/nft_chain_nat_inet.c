// SPDX-License-Identifier: GPL-2.0-only
/*
 * nf_tables "nat" chain type for the inet family on Linux 4.19.183.
 *
 * Registers the base chain ops into both the IPv4 and IPv6 NAT hook
 * lists (each with the matching pf) and dispatches packet parsing
 * according to the actual packet family.
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/skbuff.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netfilter_ipv6.h>
#include <linux/netfilter/nf_tables.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_nat.h>
#include <net/netfilter/nf_nat_core.h>
#include <net/netfilter/nf_tables.h>
#include <net/netfilter/nf_tables_ipv4.h>
#include <net/netfilter/nf_tables_ipv6.h>
#include <net/netfilter/nf_nat_l3proto.h>
#include <net/ip.h>
#include <net/ipv6.h>

struct nft_nat_inet_hook {
	struct list_head		list;
	struct net			*net;
	const struct nf_hook_ops	*orig;
	struct nf_hook_ops		ops4;
	struct nf_hook_ops		ops6;
};

static LIST_HEAD(nft_nat_inet_hooks);
static DEFINE_MUTEX(nft_nat_inet_hooks_mutex);

static unsigned int nft_nat_inet_do_chain(void *priv,
					  struct sk_buff *skb,
					  const struct nf_hook_state *state)
{
	struct nft_pktinfo pkt;

	nft_set_pktinfo(&pkt, skb, state);

	switch (state->pf) {
	case NFPROTO_IPV4:
		nft_set_pktinfo_ipv4(&pkt, skb);
		break;
	case NFPROTO_IPV6:
		nft_set_pktinfo_ipv6(&pkt, skb);
		break;
	default:
		WARN_ON_ONCE(1);
		return NF_DROP;
	}

	return nft_do_chain(&pkt, priv);
}

static int nft_nat_inet_reg(struct net *net, const struct nf_hook_ops *ops)
{
	struct nft_nat_inet_hook *h;
	int err;

	h = kzalloc(sizeof(*h), GFP_KERNEL);
	if (!h)
		return -ENOMEM;

	h->net = net;
	h->orig = ops;
	h->ops4 = *ops;
	h->ops4.pf = NFPROTO_IPV4;
	h->ops6 = *ops;
	h->ops6.pf = NFPROTO_IPV6;

	err = nf_nat_l3proto_ipv4_register_fn(net, &h->ops4);
	if (err < 0) {
		kfree(h);
		return err;
	}

	err = nf_nat_l3proto_ipv6_register_fn(net, &h->ops6);
	if (err < 0) {
		nf_nat_l3proto_ipv4_unregister_fn(net, &h->ops4);
		kfree(h);
		return err;
	}

	mutex_lock(&nft_nat_inet_hooks_mutex);
	list_add(&h->list, &nft_nat_inet_hooks);
	mutex_unlock(&nft_nat_inet_hooks_mutex);

	return 0;
}

static void nft_nat_inet_unreg(struct net *net, const struct nf_hook_ops *ops)
{
	struct nft_nat_inet_hook *h, *tmp;

	mutex_lock(&nft_nat_inet_hooks_mutex);
	list_for_each_entry_safe(h, tmp, &nft_nat_inet_hooks, list) {
		if (h->net == net && h->orig == ops) {
			list_del(&h->list);
			mutex_unlock(&nft_nat_inet_hooks_mutex);
			nf_nat_l3proto_ipv6_unregister_fn(net, &h->ops6);
			nf_nat_l3proto_ipv4_unregister_fn(net, &h->ops4);
			kfree(h);
			return;
		}
	}
	mutex_unlock(&nft_nat_inet_hooks_mutex);
	WARN_ON_ONCE(1);
}

static const struct nft_chain_type nft_chain_nat_inet = {
	.name		= "nat",
	.type		= NFT_CHAIN_T_NAT,
	.family		= NFPROTO_INET,
	.owner		= THIS_MODULE,
	.hook_mask	= (1 << NF_INET_PRE_ROUTING) |
			  (1 << NF_INET_POST_ROUTING) |
			  (1 << NF_INET_LOCAL_OUT) |
			  (1 << NF_INET_LOCAL_IN),
	.hooks		= {
		[NF_INET_PRE_ROUTING]	= nft_nat_inet_do_chain,
		[NF_INET_POST_ROUTING]	= nft_nat_inet_do_chain,
		[NF_INET_LOCAL_OUT]	= nft_nat_inet_do_chain,
		[NF_INET_LOCAL_IN]	= nft_nat_inet_do_chain,
	},
	.ops_register		= nft_nat_inet_reg,
	.ops_unregister		= nft_nat_inet_unreg,
};

static int __init nft_chain_nat_inet_init(void)
{
	nft_register_chain_type(&nft_chain_nat_inet);

	return 0;
}

static void __exit nft_chain_nat_inet_exit(void)
{
	nft_unregister_chain_type(&nft_chain_nat_inet);
}

module_init(nft_chain_nat_inet_init);
module_exit(nft_chain_nat_inet_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Backport for BGW320-505 Linux 4.19.183");
MODULE_DESCRIPTION("nf_tables nat chain type for inet family");
MODULE_ALIAS_NFT_CHAIN(1, "nat");
