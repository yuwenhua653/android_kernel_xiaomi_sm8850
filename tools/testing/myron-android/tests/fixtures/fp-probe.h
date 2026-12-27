/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Native ARM64 userspace side of the Myron QEMU fixture. The call numbers
 * below intentionally model the vendor ABI including DEV_INFO's 30 bytes.
 * Only synthetic GPIO and a fixed regulator are present. No sensor events,
 * authentication, trusted applications or fingerprint data.
 */
#define VM_FP_INIT       0x80016700U
#define VM_FP_EXIT       0x6701U
#define VM_FP_ENABLE     0x6703U
#define VM_FP_DISABLE    0x6704U
#define VM_IPC_ENABLE    0x6716U
#define VM_IPC_DISABLE   0x6717U
#define VM_IPC_REQUEST   0x6720U
#define VM_IPC_FREE      0x6721U
#define VM_FP_REQUEST    0x6725U
#define VM_FP_RELEASE    0x6726U
#define VM_FP_INFO       0x80016728U
#define VM_FP_SIDE       0x8004672eU
#define VM_FP_ELECTRICAL 0x8004672fU

static void fp_expect(long value, long expected, const char *step)
{
	if (value != expected)
		require(value < 0 ? value : -22, step);
}

static long fp_open_ready(void)
{
	const long delay[] = { 0, 20000000 };
	long fd = -2;

	for (int i = 0; i < 150; ++i) {
		fd = op("/testdev/xiaomi-fp", 2);
		if (fd != -2 && fd != -19 && fd != -6)
			break;
		require(call(101, (word)delay, 0, 0, 0, 0), "fp delay");
	}
	require(fd, "fp probe and primary node");
	return fd;
}

static void fp_register_listener(long fd)
{
	unsigned char route = 0;
	struct {
		unsigned short family, pad;
		unsigned int port, groups;
	} dest = { 16, 0, 0, 0 };
	unsigned int msg[4] = { 16, 0, 0, 0 };
	long sock;

	fp_expect(call(29, fd, VM_FP_INIT, (word)&route, 0, 0), 0, "fp init");
	fp_expect(route, 25, "fp netlink route");
	sock = call(198, 16, 3, route, 0, 0);
	require(sock, "fp netlink socket");
	require(call(203, sock, (word)&dest, sizeof(dest), 0, 0), "fp netlink connect");
	fp_expect(call(64, sock, (word)msg, sizeof(msg), 0, 0), sizeof(msg),
		  "fp netlink hello");
	closefd(sock);
}

static void check_fp_probe(long kmsg)
{
	static const char success[] = "<5>MYRON_FP_PROBE_REOPEN_OK\n";
	static const char expected[30] = "VM_P11U";
	char vendor[31];
	unsigned int side = 0, electrical[5] = { 0 }, event = 0;
	unsigned char route = 0;
	long owner, next, info, ipc;

	owner = fp_open_ready();
	info = op("/testdev/mifp_id", 0);
	require(info, "fp vendor device");
	memset(vendor, 0x5a, sizeof(vendor));
	fp_expect(call(29, info, VM_FP_INFO, (word)vendor, 0, 0), 0, "fp vendor query");
	for (unsigned i = 0; i < sizeof(expected); i++)
		fp_expect(vendor[i], expected[i], "fp vendor padding");
	fp_expect(vendor[30], 0x5a, "fp vendor bounds");
	closefd(info);
	fp_expect(call(29, owner, VM_FP_SIDE, (word)&side, 0, 0), 0, "fp side");
	fp_expect(side, 2, "fp TIC");
	fp_expect(call(29, owner, VM_FP_ELECTRICAL, (word)electrical, 0, 0), 0,
		  "fp electrical config");
	for (unsigned i = 0; i < 5; i++)
		fp_expect(electrical[i], i < 2, "fp electrical values");

	/* HAL exits before requesting its IRQ. An auxiliary fd survives. */
	fp_register_listener(owner);
	next = fp_open_ready();
	fp_expect(call(29, next, VM_FP_INIT, (word)&route, 0, 0), -16, "fp occupied");
	fp_expect(call(29, next, VM_FP_EXIT, 0, 0, 0), -16, "fp foreign exit");
	closefd(owner);
	fp_register_listener(next);
	require(call(29, next, VM_FP_REQUEST, 0, 0, 0), "fp request IRQ");
	require(call(29, next, VM_FP_DISABLE, 0, 0, 0), "fp disable IRQ");
	require(call(29, next, VM_FP_ENABLE, 0, 0, 0), "fp enable IRQ");
	require(call(29, next, VM_FP_RELEASE, 0, 0, 0), "fp release IRQ");
	require(call(29, next, VM_FP_EXIT, 0, 0, 0), "fp normal exit");
	closefd(next);

	/* Myron maps IPC and the ordinary interrupt to the same GPIO.
	 * Claim them sequentially. First close IPC without explicitly freeing.
	 */
	for (int i = 0; i < 2; ++i) {
		ipc = op("/testdev/qbt_ipc", 2 | 04000);
		require(ipc, "fp IPC device");
		fp_expect(op("/testdev/qbt_ipc", 2 | 04000), -16, "fp IPC exclusive");
		require(call(29, ipc, VM_IPC_REQUEST, 0, 0, 0), "fp request IPC");
		require(call(29, ipc, VM_IPC_ENABLE, 0, 0, 0), "fp enable IPC");
		fp_expect(call(63, ipc, (word)&event, sizeof(event), 0, 0), -11, "fp IPC idle");
		if (i) {
			require(call(29, ipc, VM_IPC_DISABLE, 0, 0, 0), "fp disable IPC");
			require(call(29, ipc, VM_IPC_FREE, 0, 0, 0), "fp free IPC");
		}
		closefd(ipc);
	}
	owner = fp_open_ready();
	fp_register_listener(owner);
	require(call(29, owner, VM_FP_REQUEST, 0, 0, 0), "fp reclaim IRQ after IPC");
	closefd(owner);
	fp_expect(call(64, kmsg, (word)success, sizeof(success) - 1, 0, 0),
		  sizeof(success) - 1, "fp log");
}
