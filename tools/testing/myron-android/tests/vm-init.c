/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone ARM64 PID 1 for the myron signed-module and hardware fixture tests. */
typedef __UINTPTR_TYPE__ word;
static long call(long n, word a, word b, word c, word d, word e)
{
	register word x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
	register word x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = 0, x8 __asm__("x8") = n;
	__asm__ volatile ("svc 0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8) : "memory", "cc");
	return (long)x0;
}

void *memcpy(void *to, const void *from, word n)
{
	unsigned char *dest = to;
	const unsigned char *src = from;
	for (word i = 0; i < n; i++) dest[i] = src[i];
	return to;
}
void *memset(void *to, int byte, word n)
{
	unsigned char *dest = to;
	for (word i = 0; i < n; i++) dest[i] = byte;
	return to;
}
static int same_name(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static long uart;
static void say(const char *s)
{
	word len = 0;
	while (s[len]) len++;
	call(64, uart, (word)s, len, 0, 0);
}
static long op(const char *p, unsigned int flags)
{
	return call(56, -100, (word)p, flags, 0, 0);
}
static void closefd(long fd) { call(57, fd, 0, 0, 0, 0); }
static void stop(void)
{
	call(142, 0xfee1dead, 0x28121969, 0x4321fedc, 0, 0);
	for (;;) __asm__ volatile ("wfe");
}
static void require(long result, const char *what)
{
	if (result >= 0) return;
	say("MYRON_TEST_FAILED "); say(what); say(" errno=");
	char digits[24]; unsigned pos = sizeof(digits) - 1;
	digits[pos] = 0; unsigned long n = -result;
	do { digits[--pos] = '0' + n % 10; n /= 10; } while (n);
	say(digits + pos); say("\n"); stop();
}

/* Exercise both paths used by libcutils. No userspace emulator or libc. */
static void check_shared_memory(void)
{
	static char name[256] = "ApplicationSharedMemory";
	require(call(34, -100, (word)"/testdev", 0755, 0, 0), "mkdirat");
	require(call(40, (word)"devtmpfs", (word)"/testdev", (word)"devtmpfs", 0, 0),
		"mount devtmpfs");

	for (int mode = 0; mode < 2; ++mode) {
		long fd, rw, ro, bad;
		unsigned long id = 0;
		if (!mode) {
			fd = op("/testdev/ashmem", 2);
			require(fd, "open ashmem");
			require(call(29,fd,0x41007701,(word)name,0,0),"ashmem set name");
			require(call(29,fd,0x40087703,4096,0,0),"ashmem set size");
		} else {
			fd = call(279,(word)name,3,0,0,0);
			require(fd, "memfd_create");
			require(call(46,fd,4096,0,0,0), "ftruncate");
		}
		if (call(29,fd,0x7704,0,0,0) != 4096)
			require(-22,"shared memory size");
		rw = call(222,0,4096,3,1,fd);
		require(rw, "mmap shared RW");
		*(volatile unsigned *)rw = 0x11442288;
		require(call(29,fd,0x8008770b,(word)&id,0,0), "get file id");
		if (!id) require(-22, "empty file id");
		require(call(29,fd,0x40087705,1,0,0), "set read-only prot");
		if (call(29,fd,0x7706,0,0,0) & 2)
			require(-22, "shared memory writable mask");
		ro = call(222,0,4096,1,1,fd);
		require(ro,"mmap shared RO");
		if (*(volatile unsigned *)ro != 0x11442288)
			require(-22,"shared data mismatch");
		*(volatile unsigned *)rw = 0x22993355;
		if (*(volatile unsigned *)ro != 0x22993355)
			require(-22,"shared update mismatch");
		bad = call(222,0,4096,3,1,fd);
		if (bad >= 0) require(-22, "write protection failed");
		if (call(29,fd,0x40087705,3,0,0) >= 0)
			require(-22, "write protection lifted");
		require(call(215,ro,4096,0,0,0), "munmap ro");
		require(call(215,rw,4096,0,0,0), "munmap rw");
		closefd(fd);
		say(mode ? "MYRON_V19_MEMFD_ASHMEM_OK\n" : "MYRON_V19_DEV_ASHMEM_OK\n");
	}
}

/* Send a QMI-shaped request and response over two real local QRTR ports. */
static void check_qrtr(void)
{
	struct qrtr_addr { unsigned short family, pad; unsigned node, port; };
	struct qrtr_addr address[2] = { {42, 0, 1, 0}, {42, 0, 1, 0} };
	unsigned char messages[2][7] = { {0, 23, 0, 32, 0, 0, 0}, {2, 23, 0, 32, 0, 0, 0} };
	long fd[2];

	for (int i = 0; i < 2; i++) {
		unsigned size = sizeof(address[i]);
		fd[i] = call(198, 42, 2 | 04000, 0, 0, 0);
		require(fd[i], "QRTR socket");
		require(call(200, fd[i], (word)&address[i], size, 0, 0), "bind QRTR socket");
		require(call(204, fd[i], (word)&address[i], (word)&size, 0, 0), "get QRTR port");
		if (!address[i].port || size != sizeof(address[i])) require(-22, "QRTR port size");
	}
	for (int i = 0; i < 2; i++)
		require(call(203, fd[i], (word)&address[1-i], sizeof(address[i]), 0, 0), "connect QRTR port");
	for (int i = 0; i < 2; i++) {
		unsigned char data[7];
		long n = call(64, fd[i], (word)messages[i], sizeof(data), 0, 0);
		require(n == sizeof(data) ? 0 : -5, "QRTR send");
		n = call(63, fd[1-i], (word)data, sizeof(data), 0, 0);
		require(n == sizeof(data) ? 0 : -5, "QRTR receive");
		for (unsigned j = 0; j < sizeof(data); j++)
			if (data[j] != messages[i][j]) require(-22, "QRTR message mismatch");
	}
	closefd(fd[0]); closefd(fd[1]);
	say("PASS built-in QRTR socket and local transaction round trip\n");
}

#ifdef MYRON_QEMU_FIXTURES
static void check_camera_heap(const char *path)
{
	struct { word len; unsigned fd, fd_flags; word heap_flags; } alloc = {4096, 0, 2, 0};
	struct { unsigned fd, exclusive; } owner;
	struct { unsigned vm_fd, perms; } acl;
	struct { unsigned fd, count; word list, handle, reserved[3]; } lend = {};
	long heap = op(path, 2);
	long membuf = op("/testdev/membuf", 2);
	long vm = op("/testdev/mem_buf_vm/qcom,cp_camera", 0);
	long preview = op("/testdev/mem_buf_vm/qcom,cp_camera_preview", 0);
	long null = op("/testdev/null", 0);
	long addr, ret;

	require(heap, "gralloc heap"); require(membuf, "camera membuf");
	require(vm, "camera VM device"); require(preview, "preview VM device"); require(null, "control fd");
	require(call(29, heap, 0xc0184800, (word)&alloc, 0, 0), "gralloc allocate");
	owner.fd = alloc.fd; owner.exclusive = 0;
	require(call(29, membuf, 0xc0084d02, (word)&owner, 0, 0), "exclusive owner");
	if (owner.exclusive != 1) require(-22, "initial camera ownership");
	lend.fd = alloc.fd; lend.count = 1; lend.list = (word)&acl;
	acl.vm_fd = null; acl.perms = 3;
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -22)
		require(-22, "foreign VM file accepted");
	acl.vm_fd = preview;
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -13)
		require(-22, "writable camera preview accepted");
	acl.perms = 1;
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -517)
		require(-22, "read-only preview did not reach the missing SCM provider");
	acl.vm_fd = vm; acl.perms = 7;
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -13)
		require(-22, "unsupported VM permissions");
	acl.perms = 3;
	/* The fixture supplies real CMA, while virt has no Qualcomm SCM service. */
	ret = call(29, membuf, 0xc0304d03, (word)&lend, 0, 0);
	if (ret != -517) require(-22, "missing SCM provider did not defer camera loan");
	addr = call(222, 0, alloc.len, 3, 1, alloc.fd);
	require(addr, "ordinary gralloc mmap after rejected loan");
	*(volatile unsigned *)addr = 0x6a55bead;
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -16 ||
	    *(volatile unsigned *)addr != 0x6a55bead)
		require(-22, "host-visible buffer ownership");
	require(call(215, addr, alloc.len, 0, 0, 0), "unmap gralloc");
	if (call(29, membuf, 0xc0304d03, (word)&lend, 0, 0) != -16)
		require(-22, "previously host-visible buffer lent");
	closefd(alloc.fd); closefd(preview); closefd(null); closefd(vm); closefd(membuf); closefd(heap);
	say("MYRON_CAM_HEAP_UAPI_OK "); say(path); say("\n");
}
#endif

#ifdef MYRON_QEMU_FIXTURES
struct input_event {
	long sec, usec;
	unsigned short type, code;
	int value;
};
static void nap(long millis)
{
	long delay[2] = {millis/1000, millis%1000*1000000};
	require(call(101, (word)delay, 0, 0, 0, 0), "nanosleep");
}
static void show(const char *path) {
	char buf[1024];
	long f=op(path,0);
	require(f,path);
	long n=call(63,f,(word)buf,sizeof(buf)-1,0,0);
	require(n,path);
	closefd(f);
	buf[n]=0; say(buf);
}
static int tracking[10],x[10],y[10],slot,btn;
static void check(int v,const char *what)
{
	require(v ? 0 : -22, what);
}
static void validate_events(void)
{
	const char *stats="/sys/bus/spi/devices/spi90.0/myron_touch_status";
	long fixture=op("/fixture.ko",0);
	require(fixture,"fixture open");
	require(call(273,fixture,(word)"",0,0,0),"load fixture");
	closefd(fixture);
	for (int i=0;i<60;i++){
		long fd=op(stats,0);
		if(fd>=0) {closefd(fd);break;}
		nap(100);
	}
	show(stats);
	long events=-1;
	char name[]="/testdev/input/event0";
	for (int i=0;i<10;i++) {
		name[sizeof(name)-2]='0'+i;
		char label[128];
		long f=op(name,2048); /* O_NONBLOCK */
		if(f<0)continue;
		long n=call(29,f,0x80804506,(word)label,0,0); /* EVIOCGNAME */
		if(n>9 && label[0]=='F' && label[1]=='o' && label[2]=='c' && label[5]=='T'){
			events=f;break;
		}
		closefd(f);
	}
	require(events,"FocalTech evdev");
	unsigned long prop=0;
	require(call(29,events,0x80084509,(word)&prop,0,0),"EVIOCGPROP");
	check(prop & 2,"INPUT_PROP_DIRECT");
	for(int i=0;i<10;i++)tracking[i]=-1;
	int steps[] = {8,8,1,2,3,4,5,6,7,8,8,8,1,8};
	for(unsigned idx=0;idx<sizeof(steps)/sizeof(int);idx++) {
		int i=steps[idx];
		int syn=0;
		long snd=op("/sys/bus/platform/devices/vm-touch/send",1);
		require(snd,"open fixture stimulus");
		char step='0'+i;
		require(call(64,snd,(word)&step,1,0,0),"trigger fixture IRQ"); closefd(snd);
		nap((i==6 || idx==11 || idx==13)?500:15);
		struct input_event ev[100];
		long n=call(63,events,(word)ev,sizeof(ev),0,0);
		if(i==8 && idx!=13){
			check(n==-11,"CRC-valid unrecognized packet created a contact");
			if (idx==1 || idx==11) {
				show(stats);
				say(idx==1?"MYRON27_VM_PASS two idle packets skipped\n":
					   "MYRON27_VM_PASS persistent packets recovered\n");
			}
			continue;
		}
		if(i==5){
			check(n==-11,"bad CRC published data");
			say("MYRON27_VM_PASS bad CRC dropped\n"); continue;
		}
		require(n,"evdev read");
		check(n>0 && n%sizeof(ev[0])==0,"evdev size");
		for(unsigned j=0;j<n/sizeof(ev[0]);j++){
			int v=ev[j].value;
			if(ev[j].type==0 && !ev[j].code) syn++;
			if(ev[j].type==1 && ev[j].code==330)btn=v;
			if(ev[j].type!=3) continue;
			switch (ev[j].code){
			case 47: check(v>=0&&v<10,"slot");slot=v;break;
			case 53: x[slot]=v;break;
			case 54: y[slot]=v;break;
			case 57: tracking[slot]=v;break;
			}
		}
		check(syn==1,"SYN_REPORT");
		if(i==1 || i==2) {
			check(tracking[0]>=0 && btn && x[0]==60000 &&
				y[0]==(i==1?230000:45000),"press/swipe");
			say(i==1?"MYRON27_VM_PASS down\n":"MYRON27_VM_PASS swipe\n");
		} else if(i==3){
			check(btn && tracking[0]>=0 && tracking[1]>=0 && tracking[0]!=tracking[1] &&
			      x[1]==10000 && y[1]==12000,"two contacts");
			say("MYRON27_VM_PASS two contacts\n");
		} else if(i==4 || i==7 || idx==13){
			check(!btn && tracking[0]==-1 && tracking[1]==-1,"lift");
			say(idx==13?"MYRON27_VM_PASS fault while active releases slots\n":"MYRON27_VM_PASS up\n");
		} else if(i==6) {
			check(btn && tracking[0]>=0 && x[0]==119900 && y[0]==260700,"recovery");
			say("MYRON27_VM_PASS recovery and far corner\n");
		}
	}
	closefd(events);
	show(stats);
	say("MYRON27_VM_EVDEV_OK\n");
}

#endif

#ifdef MYRON_QEMU_FP_PROBE
#include "fixtures/fp-probe.h"
#endif

void _start(void)
{
	static char line[140] = "/modules/";
	const unsigned prefix = sizeof("/modules/") - 1;
	unsigned len = prefix;
	char c;
	long manifest, kmsg, fd, ret;
	uart = op("/dev/ttyAMA0", 1);
	require(call(40,(word)"sysfs",(word)"/sys",(word)"sysfs",0,0), "mount sysfs");
	fd = op("/sys/module/module/parameters/sig_enforce", 0); require(fd, "signature policy");
	require(call(63,fd,(word)&c,1,0,0), "read policy"); closefd(fd);
	if (c != 'Y' && c != '1') require(-22, "signature enforcement off");
	fd = op("/unsigned.ko", 0); require(fd,"unsigned control");
	ret = call(273, fd, (word)"", 0, 0, 0); closefd(fd);
	if (ret != -129 && ret != -126) require(-22, "unsigned module not rejected");
	say("PASS unsigned module rejected\n");
	check_shared_memory();
	check_qrtr();
	kmsg = op("/testdev/kmsg", 1); require(kmsg, "open kernel log");
	manifest = op("/modules.order",0); require(manifest,"module manifest");
	while ((ret = call(63,manifest,(word)&c,1,0,0)) == 1) {
		if (c != '\n') {
			if (len + 1 >= sizeof(line)) require(-22,"long module name");
			line[len++] = c;
			continue;
		}
		line[len] = 0;
		fd = op(line,0); require(fd,line);
		const char *opts = "";
		char pcie_options[128];
		unsigned pcie_size = 0;

		if (same_name(line + prefix, "machine_dlkm.ko"))
			opts = "myron_tfa_links=1";
		if (same_name(line + prefix, "myron_mca_readonly.ko"))
			opts = "enable_readonly=1 enable_power_supply=1";
		if (same_name(line + prefix, "pci_msm_drv.ko")) {
			long config = op("/pcie.options", 0);

			if (config >= 0) {
				long size = call(63, config, (word)pcie_options,
						 sizeof(pcie_options) - 1, 0, 0);
				closefd(config);
				require(size > 0 && size < sizeof(pcie_options) - 1 ? 0 : -22,
					"PCIe board option size");
				pcie_options[size] = 0;
				opts = pcie_options;
				pcie_size = size;
			} else {
				require(config == -2 ? 0 : config, "PCIe board option lookup");
			}
		}
		require(call(273,fd,(word)opts,0,0,0), line); closefd(fd);
		if (pcie_size) {
			char message[sizeof("<5>MYRON_VM_PCIE_BOOT_OPTION ") +
				     sizeof(pcie_options)] = "<5>MYRON_VM_PCIE_BOOT_OPTION ";
			unsigned int position = sizeof("<5>MYRON_VM_PCIE_BOOT_OPTION ") - 1;

			memcpy(message + position, opts, pcie_size);
			position += pcie_size;
			message[position++] = '\n';
			ret = call(64, kmsg, (word)message, position, 0, 0);
			require(ret == position ? 0 : -5, "record applied PCIe option");
		}
		/* One printk record keeps asynchronous driver messages out of this name. */
		char record[sizeof(line) + sizeof("<5>PASS module ")] = "<5>PASS module ";
		unsigned offset = sizeof("<5>PASS module ") - 1;
		memcpy(record + offset, line + prefix, len - prefix);
		offset += len - prefix;
		record[offset++] = '\n';
		ret = call(64, kmsg, (word)record, offset, 0, 0);
		require(ret == offset ? 0 : -5, "record loaded module");
		len = prefix;
	}
	require(ret,"read manifest"); closefd(manifest);
#ifdef MYRON_QEMU_FP_PROBE
	check_fp_probe(kmsg);
#endif
	closefd(kmsg);
	if (len != prefix) require(-22,"incomplete manifest");
	fd = op("/sys/module/msm_geni_serial", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/msm_geni_serial", 0);
		require(fd, "GENI HS UART platform driver");
		closefd(fd);
		say("MYRON_HSUART_DRIVER_OK\n");
	}
	fd = op("/sys/module/synx_driver", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/msm-hw-fence", 0);
		require(fd, "SOCCP hardware fence driver registration");
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/ipclite-synx", 0);
		require(fd, "IPCLite SYNX service driver registration");
		closefd(fd);
		/* The virtual board has no IPCLite. No userspace fence service is ready. */
		fd = op("/sys/class/SYNX_DEVICE_NAME/synx_device/dev", 0);
		require(fd == -2 ? 0 : -22, "SYNX published without supplier");
		say("MYRON_FENCE_DRIVERS_OK\n");
	}
	fd = op("/sys/module/cambistmclkcc_canoe", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/cambistmclkcc-canoe", 0);
		require(fd, "Canoe camera sensor clock controller registration");
		closefd(fd);
		say("MYRON_SENSOR_MCLK_DRIVER_OK\n");
	}
	fd = op("/sys/module/camera", 0);
	if (fd >= 0) {
		closefd(fd);
		const char *drivers[] = {"camcc-canoe", "msm-mmrm", "qti-smmu-proxy", "cam_req_mgr"};
		for (int i = 0; i < 4; i++) {
			char path[128] = "/sys/bus/platform/drivers/";
			int n = sizeof("/sys/bus/platform/drivers/") - 1;
			for (int j = 0; drivers[i][j]; j++)
				path[n++] = drivers[i][j];
			fd = op(path, 0);
			require(fd, drivers[i]);
			closefd(fd);
		}
#ifdef MYRON_QEMU_FIXTURES
		check_camera_heap("/testdev/dma_heap/qcom,system");
		check_camera_heap("/testdev/dma_heap/qcom,display");
#endif
		say("MYRON_CAMERA_DRIVERS_OK\n");
	}
	fd = op("/sys/module/msm_eva", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/msm_cvp", 0);
		require(fd, "EVA platform driver registration");
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/msm_cvp/unbind", 0);
		require(fd == -2 ? 0 : -22, "EVA unsafe manual unbind exposed");
		fd = op("/sys/bus/platform/drivers/evacc-canoe", 0);
		require(fd, "EVA clock and power-domain provider registration");
		closefd(fd);
		say("MYRON_EVACC_DRIVER_OK\n");
		say("MYRON_EVA_DRIVER_OK\n");
	}
	fd = op("/sys/module/msm_video", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/msm_vidc_v4l2", 0);
		require(fd, "VIDC platform driver registration");
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/videocc-canoe", 0);
		require(fd, "VIDEOCC platform driver registration");
		closefd(fd);
		say("MYRON_VIDC_DRIVERS_OK\n");
	}
	fd = op("/sys/module/btpower", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/platform/drivers/bt_power", 0);
		require(fd, "Bluetooth power driver registration");
		closefd(fd);
		fd = op("/sys/class/bt-dev/btpower/dev", 0);
		require(fd, "Bluetooth power character device");
		closefd(fd);
		say("MYRON_BTPOWER_DRIVER_OK\n");
	}
	fd = op("/sys/module/qca_cld3_peach_v2", 0);
	if (fd >= 0) {
		closefd(fd);
		fd = op("/sys/bus/mhi/drivers/qcom_mhi_qrtr", 0);
		require(fd, "Peach IPCR transport registration");
		closefd(fd);
		say("MYRON_PEACH_IPCR_DRIVER_OK\n");
		fd = op("/sys/bus/platform/drivers/cnss-peach-hdd", 0);
		require(fd, "Peach platform driver registration");
		closefd(fd);
		require(op("/sys/class/net/wlan0", 0) == -2 ? 0 : -22, "radio without endpoint");
		say("MYRON_PEACH_NO_ENDPOINT_OK\n");
	}
#ifdef MYRON_QEMU_FIXTURES
	fd = op("/btfm-test.ko", 0);
	if (fd >= 0) {
		ret = call(273, fd, (word)"", 0, 0, 0);
		closefd(fd);
		require(ret, "WCN SoundWire and ASoC binding");
	}
	fd = op("/ipa-dump-test.ko", 0);
	if (fd >= 0) {
		require(call(273, fd, (word)"", 0, 0, 0), "IPA post-firmware dump and extraction");
		closefd(fd);
	} else {
		require(fd == -2 ? 0 : fd, "IPA fixture lookup");
	}
	fd = op("/pcie-test.ko", 0);
	if (fd >= 0) {
		require(call(273, fd, (word)"", 0, 0, 0), "PCIe consumer and Root Port checks");
		closefd(fd);
	} else {
		require(fd == -2 ? 0 : fd, "PCIe fixture lookup");
	}
	fd = op("/icc-test.ko", 0);
	if (fd >= 0) {
		require(call(273, fd, (word)"", 0, 0, 0), "Canoe interconnect paths");
		closefd(fd);
	} else {
		require(fd == -2 ? 0 : fd, "Canoe interconnect fixture lookup");
	}
	validate_events();
	fd = op("/gauge-test.ko", 0); require(fd, "gauge fixture");
	require(call(273,fd,(word)"",0,0,0), "gauge data and transport checks");
	closefd(fd);
#endif
	say("MYRON_618_OFFLINE_PASS\n");
	stop();
}
