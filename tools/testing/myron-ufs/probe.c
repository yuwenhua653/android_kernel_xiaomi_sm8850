// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/fs.h>
#include <linux/if_alg.h>
#include <linux/reboot.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DT "/sys/firmware/devicetree/base"
#define READ_SIZE 65536
#define GEOMETRY_SIZE 4096
#define PROBE_SECONDS 70
#define REBOOT_PROVIDER_SECONDS 15
#define RETURN_DELAY_SECONDS 5

static char boot_id[40] = "unknown";
static const char *target = "unknown";

static void report(const char *fmt, ...)
{
	char detail[512], line[768];
	va_list ap;
	int kmsg, pmsg, len;

	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	len = snprintf(line, sizeof(line), "MYRON_UFS_V1 boot=%s target=%s %s\n",
		       boot_id, target, detail);
	if (len < 0 || (size_t)len >= sizeof(line))
		return;
	kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (kmsg >= 0) {
		dprintf(kmsg, "<4>%s", line);
		close(kmsg);
	} else {
		dprintf(STDERR_FILENO, "%s", line);
	}
	pmsg = open("/dev/pmsg0", O_WRONLY | O_CLOEXEC);
	if (pmsg >= 0) {
		(void)write(pmsg, line, len);
		close(pmsg);
	}
}

static ssize_t read_attr(const char *dir, const char *name, char *buf, size_t cap)
{
	char path[PATH_MAX];
	ssize_t len;
	int fd;

	if (snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path))
		return -1;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	len = read(fd, buf, cap - 1);
	close(fd);
	if (len >= 0)
		buf[len] = 0;
	return len;
}

static bool stringlist_has(const char *dir, const char *name, const char *word)
{
	char data[512];
	ssize_t off = 0, n = read_attr(dir, name, data, sizeof(data));

	while (off < n) {
		size_t span = strnlen(data + off, n - off);
		if (off + (ssize_t)span >= n)
			return false;
		if (!strcmp(data + off, word))
			return true;
		off += span + 1;
	}
	return false;
}

static uint32_t be_cell(const char *p)
{
	uint32_t n;
	memcpy(&n, p, sizeof(n));
	return ntohl(n);
}

static uint32_t le_cell(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool find_host(bool virt, char *host, size_t size)
{
	const char *bus = virt ? "/sys/bus/pci/devices" : "/sys/bus/platform/devices";
	DIR *dir = opendir(bus);
	struct dirent *e;
	bool found = false;

	if (!dir)
		return false;
	while ((e = readdir(dir))) {
		char path[PATH_MAX], data[32];
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "%s/%s", bus, e->d_name);
		if (virt) {
			if (read_attr(path, "vendor", data, sizeof(data)) <= 0 ||
			    strcmp(data, "0x1b36\n") ||
			    read_attr(path, "device", data, sizeof(data)) <= 0 ||
			    strcmp(data, "0x0013\n"))
				continue;
		} else {
			if (!stringlist_has(path, "of_node/compatible", "qcom,canoe-ufshc") ||
			    read_attr(path, "of_node/reg", data, sizeof(data)) < 16 ||
			    be_cell(data) != 0 || be_cell(data + 4) != 0x1d84000)
				continue;
		}
		char resolved[PATH_MAX];
		if (found || !realpath(path, resolved) || strlen(resolved) >= size) {
			found = false;
			break;
		}
		strcpy(host, resolved);
		found = true;
	}
	closedir(dir);
	return found;
}

static bool exact_stream(const char *host)
{
	char iommus[20], ph[8];
	if (read_attr(host, "of_node/iommus", iommus, sizeof(iommus)) != 12 ||
	    read_attr(DT "/soc/apps-smmu@15000000", "phandle", ph, sizeof(ph)) != 4)
		return false;
	return be_cell(iommus) == be_cell(ph) && be_cell(iommus + 4) == 0x60 &&
	       be_cell(iommus + 8) == 0;
}

static bool driver_bound(const char *host, const char *expected)
{
	char path[PATH_MAX], link[PATH_MAX];
	if (snprintf(path, sizeof(path), "%s/driver", host) >= (int)sizeof(path) ||
	    !realpath(path, link))
		return false;
	const char *name = strrchr(link, '/');
	return name && !strcmp(name + 1, expected);
}

static bool storage_partition(const char *host, char *name, size_t cap,
			      unsigned int *luns, dev_t *devnum)
{
	DIR *dir = opendir("/sys/class/block");
	struct dirent *e;
	size_t hostlen = strlen(host);
	unsigned int matches = 0;

	*luns = 0;
	if (!dir)
		return false;
	while ((e = readdir(dir))) {
		char path[PATH_MAX], link[PATH_MAX], buf[2048];
		unsigned int maj, min;
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/class/block/%s", e->d_name);
		if (!realpath(path, link) || strncmp(link, host, hostlen) || link[hostlen] != '/')
			continue;
		if (read_attr(path, "partition", buf, sizeof(buf)) < 0) {
			if (read_attr(path, "device/type", buf, sizeof(buf)) > 0 &&
			    !strcmp(buf, "0\n"))
				(*luns)++;
			continue;
		}
		if (read_attr(path, "uevent", buf, sizeof(buf)) <= 0 ||
		    !strstr(buf, "\nPARTNAME=super\n"))
			continue;
		matches++;
		if (strlen(e->d_name) >= cap || read_attr(path, "dev", buf, sizeof(buf)) < 0 ||
		    sscanf(buf, "%u:%u", &maj, &min) != 2)
			continue;
		strcpy(name, e->d_name);
		*devnum = makedev(maj, min);
	}
	closedir(dir);
	return matches == 1 && *luns && *devnum;
}

static bool sha256(const void *bytes, size_t len, unsigned char out[32])
{
	struct sockaddr_alg sa = { .salg_family = AF_ALG, .salg_type = "hash",
				   .salg_name = "sha256" };
	int fd = socket(AF_ALG, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	int op = -1;
	bool ok = false;
	if (fd >= 0 && !bind(fd, (struct sockaddr *)&sa, sizeof(sa))) {
		op = accept4(fd, NULL, NULL, SOCK_CLOEXEC);
		if (op >= 0 && send(op, bytes, len, MSG_NOSIGNAL) == (ssize_t)len)
			ok = read(op, out, 32) == 32;
	}
	if (op >= 0)
		close(op);
	if (fd >= 0)
		close(fd);
	return ok;
}

/* Android liblp LpMetadataGeometry. Check its self-described checksum and bounds. */
static bool valid_geometry(const unsigned char *page, uint64_t disk)
{
	unsigned char copy[GEOMETRY_SIZE], sum[32];
	uint32_t size = le_cell(page + 4), max_size = le_cell(page + 40);
	uint32_t slots = le_cell(page + 44), block = le_cell(page + 48);
	if (le_cell(page) != 0x616c4467 || size < 52 || size > sizeof(copy) ||
	    !slots || max_size < 512 || max_size % 512 || block < 512 || (block & (block - 1)) ||
	    disk <= 3 * GEOMETRY_SIZE || slots > (disk - 3 * GEOMETRY_SIZE) / 2 / max_size)
		return false;
	memcpy(copy, page, size);
	memset(copy + 8, 0, 32);
	return sha256(copy, size, sum) && !memcmp(sum, page + 8, 32);
}

static bool read_super(const char *name, dev_t expect, unsigned int luns)
{
	static unsigned char bytes[READ_SIZE];
	char path[PATH_MAX], hex[65];
	unsigned char sum[32];
	struct stat st;
	uint64_t disk = 0;
	bool ok = false;
	size_t done = 0;

	snprintf(path, sizeof(path), "/dev/%s", name);
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0)
		return false;
	if (fstat(fd, &st) || !S_ISBLK(st.st_mode) || st.st_rdev != expect ||
	    ioctl(fd, BLKGETSIZE64, &disk) < 0 || disk < sizeof(bytes))
		goto out;
	while (done < sizeof(bytes)) {
		ssize_t n = pread(fd, bytes + done, sizeof(bytes) - done, done);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			goto out;
		done += n;
	}
	if (!sha256(bytes, sizeof(bytes), sum))
		goto out;
	for (size_t i = 0; i < sizeof(sum); i++)
		snprintf(hex + 2 * i, 3, "%02x", sum[i]);
	bool primary = valid_geometry(bytes + GEOMETRY_SIZE, disk);
	bool backup = valid_geometry(bytes + 2 * GEOMETRY_SIZE, disk);
	report("stage=READ block=%s dev=%u:%u luns=%u bytes=%zu size=%llu sha256=%s geometry=%u,%u",
	       name, major(expect), minor(expect), luns, done, (unsigned long long)disk,
	       hex, primary, backup);
	ok = primary || backup;
out:
	close(fd);
	return ok;
}

static void report_deferred(void)
{
	static const char *const address[] = { "1d84000", "1d80000", "15000000", "18920000" };
	static const char *const component[] = { "ufs", "phy", "smmu", "rpmh" };
	char line[384];
	FILE *f;

	/* This mount exists only inside the probe's private mount namespace. */
	if (mount("debugfs", "/sys/kernel/debug", "debugfs",
		  MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) && errno != EBUSY)
		return;
	f = fopen("/sys/kernel/debug/devices_deferred", "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *why = strpbrk(line, " \t\n");
		if (!why)
			continue;
		*why++ = 0;
		why += strspn(why, " \t");
		why[strcspn(why, "\n")] = 0;
		for (char *p = why; *p; p++)
			if (!isalnum((unsigned char)*p) && !strchr(".,:/+-", *p))
				*p = '_';
		for (size_t i = 0; i < sizeof(address) / sizeof(address[0]); i++)
			if (!strncmp(line, address[i], strlen(address[i])) && line[strlen(address[i])] == '.')
				report("stage=DEFERRED component=%s reason=%s", component[i], *why ? why : "unknown");
	}
	fclose(f);
}

/* Use the board reboot reason only after its PMIC NVMEM consumer has probed. */
static bool bootloader_reason_ready(void)
{
	const char *bus = "/sys/bus/platform/drivers/qcom-reboot-reason";
	char path[PATH_MAX];
	struct dirent *entry;
	bool ready = false;
	DIR *dir = opendir(bus);

	if (!dir)
		return false;
	while ((entry = readdir(dir))) {
		if (entry->d_name[0] == '.' ||
		    snprintf(path, sizeof(path), "%s/%s/of_node", bus,
			     entry->d_name) >= (int)sizeof(path))
			continue;
		if (stringlist_has(path, "compatible", "qcom,reboot-reason")) {
			ready = true;
			break;
		}
	}
	closedir(dir);
	return ready;
}

static bool recovery_flag(const char *path)
{
	struct stat st;
	return !lstat(path, &st) && S_ISREG(st.st_mode) &&
		(st.st_mode & 07777) == 0644 && !st.st_uid && !st.st_gid &&
		st.st_nlink == 1 && !st.st_size;
}

static void request_bootloader(void)
{
	for (int i = 0; i < REBOOT_PROVIDER_SECONDS; i++) {
		if (bootloader_reason_ready()) {
			sleep(RETURN_DELAY_SECONDS);
			if (syscall(SYS_reboot, LINUX_REBOOT_MAGIC1,
				    LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART2,
				    "bootloader") < 0)
				perror("myron-ufs bootloader return");
			return;
		}
		sleep(1);
	}
	fprintf(stderr, "myron-ufs: no bound reboot-reason provider\n");
}

static int run_probe(bool booted_as_init)
{
	char host[PATH_MAX] = "", group[32], part[NAME_MAX + 1] = "";
	struct utsname uts;
	const char *stage = "HOST", *previous = NULL;
	bool virt;
	unsigned int luns = 0;
	if (unshare(CLONE_NEWNS) || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) ||
	    mount("devtmpfs", "/dev", "devtmpfs", MS_NOSUID, "mode=0755") ||
	    mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) ||
	    mount("sysfs", "/sys", "sysfs", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL)) {
		report("result=FAIL reason=MOUNTS errno=%d", errno);
		return 1;
	}
	if (read_attr("/proc/sys/kernel/random", "boot_id", boot_id, sizeof(boot_id)) > 0)
		boot_id[strcspn(boot_id, "\n")] = 0;
	virt = stringlist_has(DT, "compatible", "linux,dummy-virt");
	if (virt)
		target = "qemu";
	else if (stringlist_has(DT, "compatible", "qcom,canoe") ||
		 stringlist_has(DT, "compatible", "qcom,canoep"))
		target = "canoe";
	else {
		report("result=FAIL reason=BOARD");
		return 1;
	}
	if (uname(&uts) || strncmp(uts.release, "6.18.", 5) || !strstr(uts.release, "-myron-ufsrec")) {
		report("result=FAIL reason=RELEASE");
		return 1;
	}
	/* The optional control image tests the PID1/PMIC path independently of UFS. */
	if (booted_as_init && !virt && recovery_flag("/myron-ufs-entry-control")) {
		if (!recovery_flag("/myron-ufs-return-to-bootloader"))
			request_bootloader();
		return 1;
	}
	report("stage=START release=%s", uts.release);
	for (int n = 0; n < PROBE_SECONDS; n++) {
		dev_t devnum = 0;
		if (!find_host(virt, host, sizeof(host)))
			stage = "HOST";
		else if (!virt && !exact_stream(host)) {
			report("result=FAIL reason=STREAM");
			return 1;
		} else if (!driver_bound(host, virt ? "ufshcd" : "ufshcd-qcom"))
			stage = "BIND";
		else if (read_attr(host, "iommu_group/type", group, sizeof(group)) <= 0)
			stage = "GROUP";
		else if (strcmp(group, "DMA\n") && strcmp(group, "DMA-FQ\n")) {
			group[strcspn(group, "\n")] = 0;
			report("result=FAIL reason=DOMAIN type=%s", group);
			return 1;
		} else if (!storage_partition(host, part, sizeof(part), &luns, &devnum))
			stage = luns ? "SUPER" : "LUN";
		else {
			group[strcspn(group, "\n")] = 0;
			report("stage=ATTACHED driver=%s sid=%s domain=%s luns=%u",
			       virt ? "ufshcd" : "ufshcd-qcom", virt ? "pci" : "0x60/0", group, luns);
			if (!read_super(part, devnum, luns)) {
				report("result=FAIL reason=READ_OR_GEOMETRY");
				return 1;
			}
			report("result=%s", virt ? "QEMU_PASS" : "PHONE_PASS");
			if (booted_as_init && !virt && recovery_flag("/myron-ufs-return-to-bootloader"))
				request_bootloader();
			return 0;
		}
		if (!previous || strcmp(stage, previous)) {
			report("stage=WAIT waiting=%s luns=%u", stage, luns);
			previous = stage;
		}
		sleep(1);
	}
	report_deferred();
	report("result=FAIL reason=TIMEOUT waiting=%s luns=%u", stage, luns);
	return 1;
}

int main(int argc, char **argv)
{
	if (getpid() != 1)
		return (argc == 2 && !strcmp(argv[1], "--probe")) ? run_probe(false) : 2;
	pid_t child = fork();
	if (child == 0)
		_exit(run_probe(true));
	if (child > 0) {
		int status;
		int timeout = PROBE_SECONDS + REBOOT_PROVIDER_SECONDS + RETURN_DELAY_SECONDS + 20;
		for (int i = 0; i < timeout; i++) {
			pid_t done = waitpid(child, &status, WNOHANG);
			if (done == child || (done == -1 && errno != EINTR))
				break;
			sleep(1);
			if (i == timeout - 1)
				kill(child, SIGKILL);
		}
	}
	/* Preserve the original recovery init, argv[0] and its mount namespace. */
	execv("/system/bin/init", argv);
	perror("myron-ufs: /system/bin/init");
	for (;;)
		pause();
}
