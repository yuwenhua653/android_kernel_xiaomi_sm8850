#include "fp_driver.h"
/* -------------------------------------------------------------------- */
/* netlink functions                                                    */
/* -------------------------------------------------------------------- */

/* for netlink use */
#define MAX_NL_MSG_LEN 16
static DEFINE_MUTEX(fp_nl_lock);
static struct sock __rcu *nl_sk;
static u32 fp_portid;

bool fp_netlink_send(struct fp_device *fp_dev, const int command)
{
	struct nlmsghdr *nlh;
	struct sk_buff *skb;
	struct sock *sk;
	u32 port;
	bool queued = false;

	/* IRQ and panel callbacks can overlap EXIT or a HAL restart. */
	rcu_read_lock();
	sk = rcu_dereference(nl_sk);
	port = READ_ONCE(fp_portid);
	if (!sk || !port)
		goto out;
	skb = nlmsg_new(MAX_NL_MSG_LEN, GFP_ATOMIC);
	if (!skb)
		goto out;
	nlh = nlmsg_put(skb, 0, 0, 0, MAX_NL_MSG_LEN, 0);
	if (!nlh) {
		kfree_skb(skb);
		goto out;
	}
	NETLINK_CB(skb).portid = 0;
	NETLINK_CB(skb).dst_group = 0;
	memset(nlmsg_data(nlh), 0, MAX_NL_MSG_LEN);
	*(char *)nlmsg_data(nlh) = command;
	queued = netlink_unicast(sk, skb, port, MSG_DONTWAIT) > 0;
out:
	rcu_read_unlock();
	return queued;
}

void fp_netlink_recv(struct sk_buff *skb)
{
	struct nlmsghdr *nlh;

	if (skb->len < NLMSG_HDRLEN)
		return;
	nlh = nlmsg_hdr(skb);
	if (!nlmsg_ok(nlh, skb->len))
		return;
	/* Discard callbacks from a previous socket during reinitialization. */
	rcu_read_lock();
	if (skb->sk && skb->sk == rcu_dereference(nl_sk))
		WRITE_ONCE(fp_portid, NETLINK_CB(skb).portid);
	rcu_read_unlock();
}

int fp_netlink_init(struct fp_device *fp_dev)
{
	struct netlink_kernel_cfg cfg = { .input = fp_netlink_recv };
	struct sock *sk;

	mutex_lock(&fp_nl_lock);
	if (rcu_access_pointer(nl_sk)) {
		mutex_unlock(&fp_nl_lock);
		return 0;
	}
	WRITE_ONCE(fp_portid, 0);
	sk = netlink_kernel_create(&init_net, fp_dev->fp_netlink_num, &cfg);
	rcu_assign_pointer(nl_sk, sk);
	mutex_unlock(&fp_nl_lock);
	return sk ? 0 : -ENODEV;
}

int fp_netlink_destroy(struct fp_device *fp_dev)
{
	struct sock *sk;

	mutex_lock(&fp_nl_lock);
	sk = rcu_replace_pointer(nl_sk, NULL, lockdep_is_held(&fp_nl_lock));
	if (sk) {
		synchronize_rcu();
		WRITE_ONCE(fp_portid, 0);
		netlink_kernel_release(sk);
	}
	mutex_unlock(&fp_nl_lock);
	return 0;
}
