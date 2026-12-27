// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
#define READ_ONCE(x) (x)
#define mca_log_info(...) ((void)0)
#define msleep(ms) ((void)(ms))
#define sysfs_emit(buf, ...) snprintf(buf, 16, __VA_ARGS__)
/* DRIVER TYPES */
struct sc8581_device {
	void *client;
	int chip_vendor;
	bool chip_ok, stopping;
	struct sc8581_cfg cfg;
	int work_mode, operation_mode;
};
struct device { struct sc8581_device *data; };
struct device_attribute { int unused; };
#define dev_get_drvdata(dev) ((dev)->data)

static int response, reads;
static int cp_read_byte(void *client, u8 reg, u8 *out)
{
	assert(reg == 0x6e);
	reads++;
	if (response < 0)
		return response;
	*out = response;
	return 0;
}

struct update { u8 reg, mask, value; };
static struct update trace[32];
static int count, fail_at;
static int cp_update_bits(void *client, u8 reg, u8 mask, u8 value)
{
	assert(count < 32);
	trace[count++] = (struct update){ reg, mask, value };
	return count == fail_at ? -EREMOTEIO : 0;
}

/* DRIVER FUNCTIONS */

/* Myron's single-pump profile. Only mock transactions are possible here.
 * For SC8585 the original driver skips the legacy battery OCP register,
 * uses distinct bus thresholds, and selects the mode last.
 */
static void test_protection(void)
{
	struct sc8581_device chip = {
		.chip_vendor = SC8585,
		.cfg = {
			.bat_ovp_th = 4700, .bat_ovp_alarm_th = 4650,
			.wpc_ovp_th = 21000, .out_ovp_th = 5000,
			.pmid2out_uvp_th = {350, 350, 100}, .pmid2out_ovp_th = 600,
			.bus_ovp_th = {21000, 12000, 6000},
			.usb_ovp_th = {21000, 14000, 7500},
			.bus_ocp_th = {5000, 5500, 5000},
		},
	};
	const int modes[] = {0, 1, 2, 2, 4, 5, 6, 6};
	const int bus[] = {7, 11, 8}, usb[] = {10, 3, 15}, ocp[] = {19, 22, 19};
	for (int i = 0; i < 8; i++) {
		int mode = modes[i], ratio = mode % 4;
		struct update expected[] = {
			{1, 128, 0}, {6, 128, 0}, {7, 128, 0}, {8, 128, 0},
			{9, 128, 0}, {0x6c, 128, 0}, {0x6d, 128, 0},
			{1, 31, 10}, {0x6c, 31, 8}, {5, 60, bus[ratio] << 2},
			{3, 15, usb[ratio]}, {6, 31, ocp[ratio]}, {4, 15, 10},
			{5, 3, 1}, {9, 7, mode == 4 || mode == 5 ? 6 : 1},
			{8, 7, 4}, {14, 7, mode},
		};
		int total = sizeof(expected) / sizeof(expected[0]);
		for (fail_at = 0; fail_at <= total; fail_at++) {
			count = 0;
			chip.work_mode = chip.operation_mode = -1;
			int rc = sc8581_set_operation_mode(&chip, i);
			assert(rc == (fail_at ? -EREMOTEIO : 0));
			assert(count == (fail_at ? fail_at : total));
			assert(!memcmp(trace, expected, count * sizeof(trace[0])));
			assert(chip.work_mode == (fail_at ? -1 : ratio));
			assert(chip.operation_mode == (fail_at ? -1 : mode));
		}
	}
	count = 0;
	assert(sc8581_set_operation_mode(&chip, -1) == -EINVAL);
	assert(sc8581_set_operation_mode(&chip, 8) == -EINVAL && !count);
	puts("PASS SC8585 protection sequence and fault injection in all 8 mode inputs");
}

int main(void)
{
	char buf[16];
	struct device dev = { 0 };

	assert(cp_device_id_show(&dev, NULL, buf) == -ENODEV);
	for (int id = 0; id <= 255; id++) {
		struct sc8581_device chip = { 0 };
		bool known = id == 0x61 || id == 0x81 || id == 0x85;

		dev.data = &chip;
		reads = 0;
		response = id;
		assert(cp_charge_detect_device(&chip) == (known ? 0 : -ENODEV));
		assert(cp_device_id_show(&dev, NULL, buf) == -ENODEV && reads == 1);
		if (!known)
			continue;
		assert(chip.chip_vendor == (id == 0x61 ? SC8561 :
					    id == 0x81 ? SC8581 : SC8585));
		chip.chip_ok = true;
		response = -EREMOTEIO;
		for (int i = 0; i < 4; i++) {
			assert(cp_device_id_show(&dev, NULL, buf) == 5);
			assert(!strcmp(buf, id == 0x61 ? "0x61\n" :
					    id == 0x81 ? "0x81\n" : "0x85\n"));
		}
		chip.stopping = true;
		assert(cp_device_id_show(&dev, NULL, buf) == -ENODEV && reads == 1);
	}

	struct sc8581_device unbound = { 0 };
	dev.data = &unbound;
	reads = 0;
	response = -ETIMEDOUT;
	assert(cp_charge_detect_device(&unbound) == -ETIMEDOUT);
	assert(cp_device_id_show(&dev, NULL, buf) == -ENODEV);
	assert(reads == ERROR_RECOVERY_COUNT);
	unbound.chip_ok = true;
	unbound.chip_vendor = 99;
	assert(cp_device_id_show(&dev, NULL, buf) == -ENODEV);
	assert(reads == ERROR_RECOVERY_COUNT);
	puts("PASS CP device ID decoding, cached reads, timeout and withdrawal");
	test_protection();
}
