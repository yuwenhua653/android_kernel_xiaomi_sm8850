/* SPDX-License-Identifier: GPL-2.0-only */
/* Model transport primitives, not the driver's session or packet logic. */
#include <assert.h>
#include <errno.h>
#include <linux/netlink.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int irqreturn_t;
#define __user
#define __rcu
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define DEFINE_MUTEX(x) pthread_mutex_t x = PTHREAD_MUTEX_INITIALIZER
#define guard(x) (void)
#define mutex_lock(p) assert(!pthread_mutex_lock(p))
#define mutex_unlock(p) assert(!pthread_mutex_unlock(p))
#define rcu_read_lock() ((void)0)
#define rcu_read_unlock() ((void)0)
#define synchronize_rcu() ((void)0)
#define rcu_dereference(x) (x)
#define rcu_access_pointer(x) (x)
#define rcu_assign_pointer(x,v) ((x) = (v))
#define rcu_replace_pointer(x,v,c) ({ struct sock *old = (x); (x) = (v); old; })
#define FUNC_ENTRY() ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err(...) assert(0)

struct sock { bool live; };
struct sk_buff {
	struct sock *sk;
	u32 len;
	struct { u32 portid, dst_group; } cb;
	struct nlmsghdr hdr;
	u8 data[16];
};
struct netlink_kernel_cfg { void (*input)(struct sk_buff *); };
struct fp_device {
	bool ready, irq_request, irq_enabled, wait_finger_down, fb_black, panel_notified;
	int irq_gpio, irq_num, fp_netlink_enabled, fp_netlink_num, device_available;
	int screen_state_dw, screen_state_wq;
};
static struct sock sockets[3];
static struct sk_buff tx;
static int init_net, created, released, delivered, event, port, canceled;
static int send_error;
static DEFINE_MUTEX(fp_display_lock);
static struct sock *netlink_kernel_create(int *net, int route, struct netlink_kernel_cfg *cfg)
{
	assert(net == &init_net && route == 25 && cfg->input && created < 3);
	sockets[created].live = true;
	return &sockets[created++];
}
static void netlink_kernel_release(struct sock *sk)
{
	assert(sk->live);
	sk->live = false;
	released++;
}
#define NETLINK_CB(skb) ((skb)->cb)
#define nlmsg_hdr(skb) (&(skb)->hdr)
#define nlmsg_data(nlh) NLMSG_DATA(nlh)
#define nlmsg_ok(nlh,len) NLMSG_OK(nlh,len)
#define nlmsg_new(n,flags) (memset(&tx, 0xa5, sizeof(tx)), &tx)
#define kfree_skb(skb) assert(0)
static struct nlmsghdr *nlmsg_put(struct sk_buff *skb, u32 pid, u32 seq, int type,
				  u32 size, int flags)
{
	assert(size == sizeof(skb->data) && !pid && !seq && !type && !flags);
	skb->hdr = (struct nlmsghdr){ .nlmsg_len = NLMSG_LENGTH(size) };
	return &skb->hdr;
}
static int netlink_unicast(struct sock *sk, struct sk_buff *skb, u32 peer, int flags)
{
	assert(pthread_mutex_trylock(&fp_display_lock) == EBUSY);
	assert(sk->live && peer && flags == MSG_DONTWAIT);
	assert(!skb->cb.portid && !skb->cb.dst_group && skb->hdr.nlmsg_len == 32);
	for (int i = 1; i < 16; i++)
		assert(!skb->data[i]);
	if (send_error)
		return send_error;
	delivered++;
	port = peer;
	event = skb->data[0];
	return skb->hdr.nlmsg_len;
}

struct inode { int minor; };
struct file { struct inode inode; void *private_data; };
static struct file *fp_irq_owner, *fp_session_owner;
static bool fp_irq_wake;
#define disable_irq_wake(n) 0
static unsigned int fp_open_count;
static int fp_irq_lock;
static DEFINE_MUTEX(device_list_lock);
#define MINOR_NUM_MIFP 0
#define MINOR_NUM_MIFP_ID 1
#define iminor(i) ((i)->minor)
#define file_inode(f) (&(f)->inode)
#define copy_to_user(p,s,n) (memcpy(p,s,n),0)
#define gpio_direction_input(n) 0
#define request_threaded_irq(...) 0
#define free_irq(n,d) assert(!(d)->irq_enabled)
#define fp_enable_irq(d) ((d)->irq_enabled = true)
#define fp_disable_irq(d) ((d)->irq_enabled = false)
#define IRQ_HANDLED 1
#define fp_acquire_stay_wake_time_ms(d,t) ((void)0)
#define cancel_delayed_work_sync(w) (++canceled)
enum panel_event_notifier_tag {
	PANEL_EVENT_NOTIFICATION_PRIMARY, PANEL_EVENT_NOTIFICATION_SECONDARY
};
enum { DRM_PANEL_EVENT_NONE, DRM_PANEL_EVENT_BLANK, DRM_PANEL_EVENT_UNBLANK,
       DRM_PANEL_EVENT_BLANK_LP, DRM_PANEL_EVENT_FPS_CHANGE };
struct panel_event_notification {
	struct { bool early_trigger; } notif_data;
	int notif_type;
};

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

static void display(struct fp_device *d, int type, bool early)
{
	struct panel_event_notification panel = {
		.notif_type = type, .notif_data.early_trigger = early,
	};

	fp_screen_state_for_fingerprint_callback(PANEL_EVENT_NOTIFICATION_PRIMARY, &panel, d);
}

static void *aod(void *data)
{
	for (int i = 0; i < 50; i++)
		display(data, i % 2 ? DRM_PANEL_EVENT_BLANK : DRM_PANEL_EVENT_BLANK_LP, false);
	return NULL;
}

int main(void)
{
	struct fp_device d = { .ready = true, .fp_netlink_num = 25, .screen_state_wq = 1 };
	struct file hal = { .private_data = &d }, aux = hal, next = hal;
	struct panel_event_notification panel = { .notif_type = DRM_PANEL_EVENT_BLANK };
	struct sk_buff hello = { .len = 32, .hdr.nlmsg_len = 32, .cb.portid = 100 };
	u8 route = 0;

	/* Probe has opened the kernel socket. The main and auxiliary fds coexist. */
	fp_open_count = 2;
	assert(!fp_netlink_init(&d));
	assert(!fp_session_control(&d, &hal, 0x6725, 0));
	assert(!fp_session_control(&d, &hal, 0x80016700, (unsigned long)&route));
	assert(route == 25 && created == 1);
	hello.sk = nl_sk;
	fp_netlink_recv(&hello);
	fp_irq(0, &d);
	assert(delivered == 1 && event == 1 && port == 100);
	fp_screen_state_for_fingerprint_callback(PANEL_EVENT_NOTIFICATION_PRIMARY, &panel, &d);
	assert(delivered == 2 && event == 2 && port == 100);
	assert(d.fb_black && d.wait_finger_down && d.panel_notified);
	display(&d, DRM_PANEL_EVENT_BLANK_LP, false);
	display(&d, DRM_PANEL_EVENT_UNBLANK, true);
	display(&d, DRM_PANEL_EVENT_FPS_CHANGE, false);
	assert(delivered == 2 && d.fb_black && d.wait_finger_down);

	/* Unclean HAL exit: no EXIT ioctl. A different open must not retain its route. */
	assert(!fp_release(&hal.inode, &hal));
	assert(!fp_irq_owner && fp_open_count == 1 && !canceled);
	assert(!d.fb_black && !d.wait_finger_down && !d.panel_notified);
	display(&d, DRM_PANEL_EVENT_BLANK_LP, false);
	assert(!d.fb_black && !d.wait_finger_down);
	fp_open_count++;
	assert(!fp_session_control(&d, &next, 0x6725, 0));
	fp_irq(0, &d);
	assert(delivered == 2);
	assert(!fp_session_control(&d, &next, 0x80016700, (unsigned long)&route));
	assert(created == 2 && released == 1);
	/* A state observed before the socket registration cannot count as sent. */
	display(&d, DRM_PANEL_EVENT_UNBLANK, false);
	assert(delivered == 2 && !d.panel_notified);
	fp_netlink_recv(&hello); /* stale callback */
	fp_irq(0, &d);
	assert(delivered == 2);
	hello.sk = nl_sk;
	hello.cb.portid = 200;
	hello.hdr.nlmsg_len = 33; /* truncated registration */
	fp_netlink_recv(&hello);
	fp_irq(0, &d);
	assert(delivered == 2);
	hello.hdr.nlmsg_len = 32;
	fp_netlink_recv(&hello);
	assert(!fp_release(&aux.inode, &aux));
	assert(fp_irq_owner == &next && fp_open_count == 1 && !canceled);
	fp_irq(0, &d);
	assert(delivered == 3 && event == 1 && port == 200);
	panel.notif_type = DRM_PANEL_EVENT_UNBLANK;
	fp_screen_state_for_fingerprint_callback(PANEL_EVENT_NOTIFICATION_PRIMARY, &panel, &d);
	assert(delivered == 4 && event == 3 && port == 200);
	display(&d, DRM_PANEL_EVENT_UNBLANK, false);
	display(&d, DRM_PANEL_EVENT_BLANK_LP, true);
	assert(delivered == 4 && !d.fb_black && !d.wait_finger_down);
	/* LP and full blank may overlap. Only one can arm an off interval. */
	pthread_t workers[4];
	for (int i = 0; i < 4; i++)
		assert(!pthread_create(&workers[i], NULL, aod, &d));
	for (int i = 0; i < 4; i++)
		assert(!pthread_join(workers[i], NULL));
	assert(delivered == 5 && event == 2 && d.wait_finger_down);
	fp_irq(0, &d);
	assert(delivered == 6 && event == 1 && !d.wait_finger_down);
	aod(&d);
	assert(delivered == 6 && d.fb_black && !d.wait_finger_down);
	display(&d, DRM_PANEL_EVENT_UNBLANK, false);
	assert(delivered == 7 && event == 3 && !d.fb_black && !d.wait_finger_down);
	/* A failed send can retry without rearming an already consumed IRQ. */
	send_error = -EAGAIN;
	display(&d, DRM_PANEL_EVENT_BLANK_LP, false);
	assert(delivered == 7 && d.fb_black && d.wait_finger_down && !d.panel_notified);
	send_error = 0;
	fp_irq(0, &d);
	assert(delivered == 8 && event == 1 && !d.wait_finger_down);
	display(&d, DRM_PANEL_EVENT_BLANK, false);
	assert(delivered == 9 && event == 2 && d.panel_notified && !d.wait_finger_down);
	display(&d, DRM_PANEL_EVENT_BLANK_LP, false);
	assert(delivered == 9 && !d.wait_finger_down);
	display(&d, DRM_PANEL_EVENT_UNBLANK, false);
	display(&d, DRM_PANEL_EVENT_BLANK_LP, false);
	assert(delivered == 11 && event == 2 && d.wait_finger_down);
	display(&d, DRM_PANEL_EVENT_UNBLANK, false);
	assert(delivered == 12 && event == 3 && !d.wait_finger_down);
	assert(!fp_session_control(&d, &next, 0x6701, 0));
	assert(!fp_release(&next.inode, &next));
	assert(!fp_open_count && canceled == 1 && !nl_sk && !fp_portid && released == 2);
	puts("PASS fingerprint HAL restart, overlapping opens, IRQ, AOD deduplication and netlink retry");
}
