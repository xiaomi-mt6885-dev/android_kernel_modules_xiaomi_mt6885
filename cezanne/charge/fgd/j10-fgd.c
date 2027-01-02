// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne GM30 read path. Standalone diagnostics, no algorithm handoff. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/timekeeping.h>
#include <net/net_namespace.h>
#include <net/netlink.h>
#include "j10-fgd.h"

static_assert(sizeof(struct j10_fgd) == 28);
static_assert(sizeof(struct j10_fgd_reply) == 44);
static struct sock *fgd;
static DEFINE_MUTEX(fgd_mutex);
static struct j10_session session;

static int fgd_notify(struct notifier_block *nb, unsigned long action, void *data)
{
	struct netlink_notify *n = data;

	if (action != NETLINK_URELEASE || n->protocol != J10_NL_FGD ||
	    !net_eq(n->net, &init_net))
		return NOTIFY_DONE;
	mutex_lock(&fgd_mutex);
	j10_release(&session, n->portid);
	mutex_unlock(&fgd_mutex);
	return NOTIFY_OK;
}

static struct notifier_block fgd_release = { .notifier_call = fgd_notify };

static int get_value(unsigned int cmd, int *out)
{
	struct power_supply *psy;
	enum power_supply_property prop;
	union power_supply_propval val = {};
	int ret;

	switch (cmd) {
	case J10_KPOC:
	case J10_PTIM_VBAT:
	case J10_PTIM_I: {
		const char *propname = cmd == J10_KPOC ? "atag,boot" :
			cmd == J10_PTIM_VBAT ? "atag,fg_swocv_v" : "atag,fg_swocv_i";
		const void *data;
		int len = 0;

		if (!of_chosen)
			return -ENODEV;
		data = of_get_property(of_chosen, propname, &len);
		return j10_boot_value(cmd, data, len, out);
	}
	case J10_PRESENT:
		prop = POWER_SUPPLY_PROP_PRESENT;
		break;
	case J10_TEMP:
		prop = POWER_SUPPLY_PROP_TEMP;
		break;
	case J10_PLUG:
		prop = POWER_SUPPLY_PROP_ONLINE;
		break;
	case J10_CHARGING:
		prop = POWER_SUPPLY_PROP_CURRENT_NOW;
		break;
	case J10_STATUS:
		prop = POWER_SUPPLY_PROP_STATUS;
		break;
	case J10_IAVG:
		prop = POWER_SUPPLY_PROP_CURRENT_AVG;
		break;
	case J10_TIME:
		*out = div_u64(ktime_get_boottime_ns(), NSEC_PER_SEC);
		return 0;
	case J10_VBAT:
		prop = POWER_SUPPLY_PROP_VOLTAGE_NOW;
		break;
	default:
		return j10_gauge_read(cmd, out);
	}
	psy = power_supply_get_by_name(cmd == J10_PLUG ? "usb" : "battery");
	if (!psy)
		return -ENODEV;
	ret = power_supply_get_property(psy, prop, &val);
	power_supply_put(psy);
	if (!ret)
		*out = val.intval;
	return ret;
}

static void receive(struct sk_buff *skb)
{
	struct nlmsghdr *req, *hdr;
	struct sk_buff *reply;
	struct j10_fgd_reply body;
	struct nlmsgerr err = {};
	u32 pid = NETLINK_CB(skb).portid;
	unsigned int size;
	int ret;

	if (!pid || pid != NETLINK_CREDS(skb)->pid || !READ_ONCE(fgd) ||
	    (!uid_eq(NETLINK_CREDS(skb)->uid, GLOBAL_ROOT_UID) &&
	     !uid_eq(NETLINK_CREDS(skb)->uid, KUIDT_INIT(1000))) ||
	    !pskb_may_pull(skb, NLMSG_HDRLEN))
		return;
	req = nlmsg_hdr(skb);
	if (!nlmsg_ok(req, skb->len) || nlmsg_len(req) > sizeof(body.hdr) + J10_FGD_LIMIT ||
	    skb->len > nlmsg_total_size(nlmsg_len(req)) ||
	    !pskb_may_pull(skb, req->nlmsg_len))
		return;
	req = nlmsg_hdr(skb);
	mutex_lock(&fgd_mutex);
	ret = j10_fgd_dispatch(nlmsg_data(req), nlmsg_len(req), pid, &session, get_value, &body);
	mutex_unlock(&fgd_mutex);
	if (ret) {
		err.error = ret;
		err.msg = *req;
		size = sizeof(err);
	} else {
		size = sizeof(body.hdr) + body.hdr.len;
	}
	reply = nlmsg_new(size, GFP_KERNEL);
	if (!reply)
		return;
	hdr = nlmsg_put(reply, pid, req->nlmsg_seq, ret ? NLMSG_ERROR : 0,
			size, ret ? NLM_F_CAPPED : 0);
	if (!hdr) {
		kfree_skb(reply);
		return;
	}
	memcpy(nlmsg_data(hdr), ret ? (void *)&err : (void *)&body, size);
	nlmsg_unicast(fgd, reply, pid);
}

static int __init j10_fgd_init(void)
{
	struct netlink_kernel_cfg cfg = { .input = receive };
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	ret = netlink_register_notifier(&fgd_release);
	if (ret)
		return ret;
	fgd = netlink_kernel_create(&init_net, J10_NL_FGD, &cfg);
	if (!fgd) {
		netlink_unregister_notifier(&fgd_release);
		return -EADDRINUSE;
	}
	return 0;
}

static void __exit j10_fgd_exit(void)
{
	netlink_kernel_release(fgd);
	netlink_unregister_notifier(&fgd_release);
}
module_init(j10_fgd_init);
module_exit(j10_fgd_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("J10 GM30 battery telemetry (partial 4.14 ABI, manual testing only)");
