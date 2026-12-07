// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define EPROBE_DEFER 517
#define CAM_ERR(...) ((void)0)
#define CAM_DBG(...) ((void)0)
#define CAM_SENSOR_NAME_MAX_SIZE 32
#define PTR_ERR(p) ((intptr_t)(p))
#define IS_ERR_OR_NULL(p) (!(p) || (uintptr_t)(p) >= (uintptr_t)-4095)
#define strscpy(dst, src, n) snprintf(dst, n, "%s", src)
typedef unsigned int u32;
enum { CCI_MASTER, I2C_MASTER, I3C_MASTER };
enum cci_device_num { CCI_DEVICE_0 };
enum cci_i2c_master_t { MASTER_ZERO, MASTER_MAX };
struct device_node { struct device_node *parent; int refs; bool client_pm; };
struct device { struct device_node *of_node; };
struct qup_client { bool pm_ctrl_client_enable; };
struct cci_client { enum cci_device_num cci_device; enum cci_i2c_master_t cci_i2c_master; };
struct camera_io_master {
	int master_type;
	struct cci_client *cci_client;
	struct qup_client *qup_client;
	char sensor_name[CAM_SENSOR_NAME_MAX_SIZE];
};
struct cam_hw_soc_info {
	struct device *dev;
	const char *dev_name;
	void *clk[1], *rgltr[1];
	const char *clk_name[1], *rgltr_name[1];
	int num_clk, num_rgltr;
	bool is_an_opp_device;
};
static int clock_error, regulator_error, resource;
static struct device_node *of_get_parent(struct device_node *node)
{
	if (!node || !node->parent)
		return NULL;
	node->parent->refs++;
	return node->parent;
}
static void of_node_put(struct device_node *node)
{
	if (node)
		node->refs--;
}
static bool of_property_read_bool(struct device_node *node, const char *name)
{
	return node && node->client_pm && !strcmp(name, "qcom,pm-ctrl-client");
}
#define of_property_read_u32(node, name, out) (-ENOENT)
#define cam_soc_util_get_dt_properties(soc) 0
#define cam_soc_util_register_with_opp_framework(soc) 0
#define devm_clk_get(dev, name) (clock_error ? (void *)(intptr_t)clock_error : &resource)
#define devm_regulator_get(dev, name) (regulator_error ? (void *)(intptr_t)regulator_error : &resource)

/* DRIVER FUNCTIONS */

int main(void)
{
	struct device_node bus = { .refs = 1, .client_pm = true };
	struct device_node sensor = { .parent = &bus, .refs = 1 };
	struct device dev = { &sensor };
	struct qup_client qup = {0};
	struct camera_io_master master = { .master_type = I2C_MASTER, .qup_client = &qup };
	struct cam_hw_soc_info soc = { .dev = &dev, .dev_name = "sensor",
		.num_clk = 1, .num_rgltr = 1 };

	clock_error = -EPROBE_DEFER;
	assert(cam_sensor_util_parse_and_request_resources(&master, &soc) == -EPROBE_DEFER);
	assert(!soc.rgltr[0]);
	clock_error = -ENOENT;
	assert(cam_sensor_util_parse_and_request_resources(&master, &soc) == -ENOENT);
	clock_error = 0;
	regulator_error = -EPROBE_DEFER;
	assert(cam_sensor_util_parse_and_request_resources(&master, &soc) == -EPROBE_DEFER);
	regulator_error = 0;
	assert(!cam_sensor_util_parse_and_request_resources(&master, &soc));
	assert(qup.pm_ctrl_client_enable);
	bus.client_pm = false;
	assert(!cam_sensor_util_parse_and_request_resources(&master, &soc));
	assert(!qup.pm_ctrl_client_enable && sensor.refs == 1 && bus.refs == 1);
	puts("PASS camera clock and regulator deferral, late supplier and device-tree references");
}
