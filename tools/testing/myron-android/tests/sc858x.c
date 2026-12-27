/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define EPROBE_DEFER 517
#define FIELD_MAX(mask) ((mask) >> __builtin_ctz(mask))
#define READ_ONCE(x) (x)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define msleep(ms) ((void)(ms))
#define gpio_is_valid(g) ((g) >= 0 && (g) < 512)
#define dev_err_probe(dev, rc, ...) (rc)
#define strscpy(dst, src, len) snprintf(dst, len, "%s", src)
/* DRIVER TYPES */
struct device_node { int tag; };
struct device { struct device_node *of_node; };
struct sc8581_device {
	struct device *dev;
	void *client;
	int cp_role, chip_vendor, irq_gpio, nlpm_gpio;
	bool stopping, chip_ok;
	int work_mode;
	unsigned long ovp_blockers;
	char log_tag[25];
	struct sc8581_cfg cfg;
};
struct prop { const char *name; int count; u32 cells[3]; };
static struct prop properties[] = {
	{ "ic_role", 1, { 0 } },
	{ "bat-ovp-threshold", 1, { 4700 } },
	{ "bat-ovp-alarm-threshold", 1, { 4650 } },
	{ "bus-ovp-threshold", 3, { 21000, 12000, 6000 } },
	{ "usb-ovp-threshold", 3, { 21000, 14000, 7500 } },
	{ "bus-ocp-threshold", 3, { 5000, 5500, 5000 } },
	{ "pmid2-uvp-threshold", 3, { 350, 350, 100 } },
	{ "wpc-ovp-threshold", 1, { 21000 } },
	{ "out-ovp-threshold", 1, { 5000 } },
	{ "pmid2-ovp-threshold", 1, { 600 } },
};
static int mock_irq = 68, mock_nlpm = 114, bus_error, read_count, last_reg;
static int enable_error, path_error, stopped, adc_stopped;
static bool prop_error;
static u8 result;
static struct prop *property(const char *name)
{
	for (size_t i = 0; i < sizeof(properties) / sizeof(*properties); i++)
		if (!strcmp(properties[i].name, name)) return &properties[i];
	assert(false);
	return NULL;
}
static int of_get_named_gpio(struct device_node *np, const char *name, int index)
{
	assert(np && !index);
	return !strcmp(name, "cp-int") ? mock_irq : mock_nlpm;
}
static int of_property_count_u32_elems(struct device_node *np, const char *name)
{
	assert(np);
	return property(name)->count;
}
static int of_property_read_u32_array(struct device_node *np, const char *name,
				      u32 *out, int count)
{
	assert(np && count == property(name)->count && count <= 3);
	if (prop_error) return -EIO;
	memcpy(out, property(name)->cells, count * sizeof(*out));
	return 0;
}
#define mca_parse_dts_u32_array of_property_read_u32_array
static int cp_read_byte(void *client, u8 reg, u8 *out)
{
	read_count++;
	last_reg = reg;
	if (bus_error) return bus_error;
	*out = result;
	return 0;
}
static unsigned int pending_stop;
static unsigned int platform_class_cp_stop_state(void) { return pending_stop; }
static int mca_charge_allow_enable(void) { return enable_error; }
static int mca_charge_allow_power_path(void) { return path_error; }
static int sc8581_stop_converter(struct sc8581_device *cp)
{
	stopped++;
	return -EIO;
}
static int sc8581_enable_adc(struct sc8581_device *cp, bool en)
{
	assert(!en);
	adc_stopped++;
	return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device_node node = {0};
	struct device dev = { .of_node = &node };
	struct sc8581_device chip = { .dev = &dev };
	bool value = false;
	assert(!sc8581_parse_dt(&chip));
	mock_irq = -EPROBE_DEFER;
	assert(sc8581_parse_dt(&chip) == -EPROBE_DEFER);
	mock_irq = 68;
	mock_nlpm = -EPROBE_DEFER;
	assert(sc8581_parse_dt(&chip) == -EPROBE_DEFER);
	mock_nlpm = 114;
	for (size_t i = 0; i < sizeof(properties) / sizeof(*properties); i++) {
		int n = properties[i].count;
		properties[i].count = -ENOENT;
		assert(sc8581_parse_dt(&chip) == -ENOENT);
		properties[i].count = n - 1;
		assert(sc8581_parse_dt(&chip) == -EINVAL);
		properties[i].count = n + 1;
		assert(sc8581_parse_dt(&chip) == -EINVAL);
		properties[i].count = n;
	}
	prop_error = true;
	assert(sc8581_parse_dt(&chip) == -EIO);
	prop_error = false;
	property("bat-ovp-threshold")->cells[0] = 5250;
	assert(sc8581_parse_dt(&chip) == -ERANGE);
	property("bat-ovp-threshold")->cells[0] = 4700;
	property("bat-ovp-alarm-threshold")->cells[0] = 4750;
	assert(sc8581_parse_dt(&chip) == -ERANGE);
	property("bat-ovp-alarm-threshold")->cells[0] = 4650;
	assert(!sc8581_parse_dt(&chip) && !read_count);
	bus_error = -ETIMEDOUT;
	assert(cp_charge_detect_device(&chip) == -ETIMEDOUT);
	assert(read_count == ERROR_RECOVERY_COUNT && last_reg == 0x6e);
	bus_error = 0;
	result = 0xff;
	assert(cp_charge_detect_device(&chip) == -ENODEV);
	result = 0x85;
	assert(!cp_charge_detect_device(&chip) && chip.chip_vendor == SC8585);
	assert(!sc8581_validate_limits(&chip));
	struct sc8581_cfg limits = chip.cfg;
	chip.cfg.bus_ocp_th[0] = UINT_MAX;
	assert(sc8581_validate_limits(&chip) == -ERANGE);
	chip.cfg = limits;
	chip.cfg.bus_ovp_th[1] = 0;
	assert(sc8581_validate_limits(&chip) == -ERANGE);
	chip.cfg = limits;
	chip.cfg.usb_ovp_th[2] = 6500;
	assert(sc8581_validate_limits(&chip) == -ERANGE);
	chip.cfg = limits;
	result = 0x81;
	assert(!cp_charge_detect_device(&chip) && chip.chip_vendor == SC8581);
	assert(sc8581_validate_limits(&chip) == -ERANGE);
	chip.cfg.usb_ovp_th[2] = 6500;
	assert(!sc8581_validate_limits(&chip));
	result = 0x61;
	assert(!cp_charge_detect_device(&chip) && chip.chip_vendor == SC8561);
	assert(!sc8581_validate_limits(&chip));
	chip.cfg = limits;
	assert(sc8581_validate_limits(&chip) == -ERANGE);
	result = 2;
	assert(!sc8581_get_int_stat(&chip, CP_SWITCHING_STAT, &value));
	assert(last_reg == 0xa && value);
	bus_error = -EREMOTEIO;
	assert(sc8581_get_int_stat(&chip, CP_SWITCHING_STAT, &value) == -EREMOTEIO);
	assert(value);
	bus_error = 0;
	result = 0;
	assert(!sc8581_get_int_stat(&chip, VUSB_PRESENT_STAT, &value));
	assert(last_reg == 0x10 && !value);
	assert(sc8581_check_enable(&chip, true) == -EAGAIN);
	chip.chip_ok = true;
	chip.work_mode = -1;
	assert(sc8581_check_enable(&chip, false) == -EAGAIN);
	chip.work_mode = CP_MODE_DIV2;
	assert(!sc8581_check_enable(&chip, true));
	pending_stop = 1;
	assert(sc8581_check_enable(&chip, true) == -EAGAIN);
	pending_stop = 2;
	assert(sc8581_check_enable(&chip, false) == -EAGAIN);
	pending_stop = 0;
	enable_error = -EAGAIN;
	path_error = -ENOTCONN;
	assert(sc8581_check_enable(&chip, true) == -EAGAIN);
	assert(sc8581_check_enable(&chip, false) == -ENOTCONN);
	chip.ovp_blockers = 1;
	assert(sc8581_check_enable(&chip, false) == -EAGAIN);
	chip.stopping = true;
	assert(sc8581_check_enable(&chip, true) == -ESHUTDOWN);
	sc8581_quiesce_device(&chip);
	assert(stopped == 1 && adc_stopped == 1);
	puts("PASS SC8585/8581/8561 ID, GPIO deferral, limits, switching status, guard and failed-stop cleanup");
}
