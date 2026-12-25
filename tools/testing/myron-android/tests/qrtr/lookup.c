// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Host fixtures for Linux net/qrtr/ns.c, with no live sockets or device access.
#include <assert.h>
#include <endian.h>
#include <errno.h>
#include <linux/qrtr.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

typedef uint32_t u32;
struct sock;
struct socket;
struct work_struct { int unused; };
struct kvec { void *iov_base; size_t iov_len; };
struct xarray { void *items[4]; size_t n; };
struct list_head { struct list_head *prev, *next; };
struct qrtr_node;
static struct qrtr_node *node_get(unsigned int id);
static int server_del(struct qrtr_node *node, unsigned int port, bool bcast);

#define DEFINE_XARRAY(x) struct xarray x
#define xa_for_each(a, i, v) \
	for ((i) = 0; (i) < (a)->n && ((v) = (a)->items[i]); ++(i))
#define list_for_each_safe(p, t, h) \
	for ((p) = (h)->next, (t) = (p)->next; (p) != (h); \
	     (p) = (t), (t) = (p)->next)
#define container_of(p, type, field) ((type *)((char *)(p) - offsetof(type, field)))
#define cpu_to_le32(v) htole32(v)
#define kzalloc(n, flags) test_alloc(n)
static bool fail_alloc;
static unsigned int live;

static void *test_alloc(size_t size)
{
	if (fail_alloc)
		return NULL;
	void *p = calloc(1, size);
	assert(p);
	live++;
	return p;
}

static void kfree(void *p)
{
	assert(p && live);
	live--;
	free(p);
}

static void list_add_tail(struct list_head *elem, struct list_head *head)
{
	elem->prev = head->prev;
	elem->next = head;
	head->prev->next = elem;
	head->prev = elem;
}

static void list_del(struct list_head *elem)
{
	elem->prev->next = elem->next;
	elem->next->prev = elem->prev;
}

static unsigned int info_count, rejected;
#define pr_err(...) do { fprintf(stderr, __VA_ARGS__); abort(); } while (0)
#define pr_err_ratelimited(...) do { \
	if (!rejected++) printf(__VA_ARGS__); \
} while (0)
#define pr_warn_ratelimited(...) pr_err_ratelimited(__VA_ARGS__)
#define pr_info_once(...) do { \
	static bool done; \
	if (!done) { printf(__VA_ARGS__); ++info_count; done = true; } \
} while (0)

static struct qrtr_ctrl_pkt packets[4];
static struct sockaddr_qrtr target;
static size_t npackets;
static int kernel_sendmsg(struct socket *sock, struct msghdr *msg,
			  struct kvec *kv, size_t nvec, size_t len)
{
	const struct sockaddr_qrtr *to = msg->msg_name;
	assert(!sock && nvec == 1 && len == sizeof(*packets) && len == kv->iov_len);
	assert(msg->msg_namelen == sizeof(*to) && to->sq_family == AF_QIPCRTR);
	assert(to->sq_node == target.sq_node && to->sq_port == target.sq_port);
	assert(npackets < sizeof(packets) / sizeof(*packets));
	memcpy(&packets[npackets++], kv->iov_base, len);
	return (int)len;
}

#include "ns_extract.inc"

_Static_assert(sizeof(struct qrtr_ctrl_pkt) == 20, "unexpected QRTR UAPI");
_Static_assert(QRTR_NS_MAX_LOOKUPS == EXPECT_LIMIT, "wrong admission limit");
_Static_assert(QRTR_NS_MAX_SERVERS == 256 && QRTR_NS_MAX_NODES == 64,
	       "unrelated limits changed");

static struct qrtr_node local = { .id = 1 }, remote = { .id = 2 };
static struct qrtr_server locator = { .service = 0x40, .instance = 0x101,
	.node = 1, .port = 42 };
static struct qrtr_server notifier = { .service = 0x42, .instance = 0x201,
	.node = 2, .port = 81 };

static struct qrtr_node *node_get(unsigned int id)
{
	assert(id == local.id);
	return &local;
}

// All tested departing ports are ordinary clients, never servers.
static int server_del(struct qrtr_node *node, unsigned int port, bool bcast)
{
	assert(node == &local && port != locator.port && !bcast);
	return -ENOENT;
}

static struct sockaddr_qrtr client(unsigned int number)
{
	return (struct sockaddr_qrtr){ .sq_family = AF_QIPCRTR, .sq_node = local.id,
				       .sq_port = 16000 + number };
}

static void count_is(unsigned int expected)
{
	struct list_head *head = &qrtr_ns.lookups, *p;
	unsigned int n = 0;
	for (p = head->next; p != head; p = p->next) {
		assert(p->prev->next == p && p->next->prev == p);
		assert(++n <= EXPECT_LIMIT);
	}
	assert(expected == qrtr_ns.lookup_count && n == expected && live == n);
}

static void expect_server(unsigned int i, const struct qrtr_server *srv)
{
	const struct qrtr_ctrl_pkt *pkt = &packets[i];
	assert(i < npackets && le32toh(pkt->cmd) == QRTR_TYPE_NEW_SERVER);
	assert(le32toh(pkt->server.service) == srv->service);
	assert(le32toh(pkt->server.instance) == srv->instance);
	assert(le32toh(pkt->server.node) == srv->node);
	assert(le32toh(pkt->server.port) == srv->port);
}

// Result set is expected in the fixture nodes' iteration order, then one
// NEW_SERVER with a zeroed payload, including for an empty set.
static void lookup(struct sockaddr_qrtr from, unsigned int service, unsigned int instance,
		   int expected_rc, bool match_locator, bool match_notifier)
{
	unsigned int before = qrtr_ns.lookup_count;
	unsigned int i = 0;
	const struct qrtr_server end = {0};

	npackets = 0;
	target = from;
	int rc = ctrl_cmd_new_lookup(&from, service, instance);
	assert(rc == expected_rc);
	count_is(before + (rc == 0));
	if (rc) {
		assert(npackets == 0);
		return;
	}
	if (match_locator)
		expect_server(i++, &locator);
	if (match_notifier)
		expect_server(i++, &notifier);
	expect_server(i++, &end);
	assert(npackets == i);
}

static void remove_client(struct sockaddr_qrtr from)
{
	npackets = 0;
	target = (struct sockaddr_qrtr){ .sq_family = AF_QIPCRTR,
		.sq_node = locator.node, .sq_port = locator.port };
	assert(ctrl_cmd_del_client(&from, from.sq_node, from.sq_port) == 0);
	assert(npackets == 1 && le32toh(packets[0].cmd) == QRTR_TYPE_DEL_CLIENT);
	assert(le32toh(packets[0].client.port) == from.sq_port);
}

int main(void)
{
	struct sockaddr_qrtr from = client(1), bad = from;
	struct list_head *head = &qrtr_ns.lookups;
	head->prev = head->next = head;
	qrtr_ns.local_node = local.id;
	nodes.items[nodes.n++] = &local;
	nodes.items[nodes.n++] = &remote;
	local.servers.items[local.servers.n++] = &locator;
	remote.servers.items[remote.servers.n++] = &notifier;

	bad.sq_node = remote.id;
	lookup(bad, 0x40, 0, -EINVAL, false, false);
	fail_alloc = true;
	lookup(from, 0x40, 0, -ENOMEM, false, false);
	fail_alloc = false;
	lookup(from, 0x40, 0x999, 0, false, false);
	lookup(from, 0, 0, 0, true, true);
	lookup(from, 0x42, 0x201, 0, false, true);
	assert(ctrl_cmd_del_client(&from, from.sq_node, from.sq_port + 1) == -EINVAL);
	count_is(3);
	remove_client(from);
	count_is(0);

	for (unsigned int i = 1; i <= 129; ++i) {
		int rc = i > EXPECT_LIMIT ? -ENOSPC : 0;
		lookup(client(i), 0x40, 0, rc, true, false);
		assert(info_count == (EXPECT_LIMIT == 128 && i >= 65));
		if (i == 64 || i == 65 || i == 128 || i == 129)
			printf("attempt=%u active=%u rc=%d matches=%zu end=%d\n",
			       i, qrtr_ns.lookup_count, rc,
			       npackets ? npackets - 1 : 0, npackets != 0);
	}
	assert(rejected == 129 - EXPECT_LIMIT);
	count_is(EXPECT_LIMIT);

	ctrl_cmd_del_lookup(&from, 0x42, 0);
	count_is(EXPECT_LIMIT);
	ctrl_cmd_del_lookup(&from, 0x40, 0);
	ctrl_cmd_del_lookup(&from, 0x40, 0);
	count_is(EXPECT_LIMIT - 1);
	lookup(client(130), 0x42, 0, 0, false, true);
	count_is(EXPECT_LIMIT);
	remove_client(client(130));
	count_is(EXPECT_LIMIT - 1);
	lookup(from, 0x40, 0, 0, true, false);
	count_is(EXPECT_LIMIT);
	for (unsigned int i = 1; i <= EXPECT_LIMIT; ++i)
		remove_client(client(i));
	count_is(0);
	if (EXPECT_LIMIT == 128) {
		for (unsigned int i = 1; i <= 65; ++i)
			lookup(client(i), 0x42, 0, 0, false, true);
		assert(info_count == 1);
		for (unsigned int i = 1; i <= 65; ++i)
			remove_client(client(i));
		count_is(0);
	}
	printf("PASS limit=%u; DEL_LOOKUP and DEL_CLIENT restore capacity; "
	       "empty listing, filters and allocation failure verified\n", EXPECT_LIMIT);
	return 0;
}
