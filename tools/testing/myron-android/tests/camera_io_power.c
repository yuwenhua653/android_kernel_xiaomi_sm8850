// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define CAM_ERR(...) ((void)0)
#define CAM_WARN(...) ((void)0)
#define CAM_DBG(...) ((void)0)
enum { CCI_MASTER, I3C_MASTER, I2C_MASTER, SPI_MASTER };
struct device_node { void *data; };
struct device { struct device_node *of_node; struct device *parent; int users, resume; };
struct i3c_device { struct device dev; };
struct i2c_adapter { struct device dev; };
struct i2c_client { struct i2c_adapter *adapter; };
struct qup_client {
	struct i3c_device *i3c_client;
	struct i2c_client *i2c_client;
	bool i3c_wait_for_hotjoin, pm_ctrl_client_enable;
};
struct cci_client { void *cci_subdev; int cci_device; };
struct camera_io_master { int master_type; struct qup_client *qup_client; struct cci_client *cci_client; };
#define cam_cci_get_subdev(id) NULL
#define cam_sensor_cci_i2c_util(client, cmd) 0
static int pm_runtime_get_sync(struct device *dev)
{
	dev->users++;
	return dev->resume;
}
#define pm_runtime_put_noidle(d) (--(d)->users)
#define pm_runtime_put_sync(d) (--(d)->users)

/* DRIVER FUNCTIONS */

int main(void)
{
	uint32_t hotjoin = 0;
	struct device_node node = { &hotjoin };
	struct device parent = { .of_node = &node, .resume = -EAGAIN };
	struct i2c_adapter adapter = { .dev.parent = &parent };
	struct i2c_client i2c = { &adapter };
	struct i3c_device i3c = { .dev.parent = &parent };
	struct qup_client qup = { &i3c, &i2c, true, true };
	struct camera_io_master master = { .qup_client = &qup };
	const int types[] = {I2C_MASTER, I3C_MASTER};

	for (unsigned int i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		master.master_type = types[i];
		parent.resume = -EAGAIN;
		assert(camera_io_init(&master) == -EAGAIN);
		assert(parent.users == 0 && !hotjoin);
		parent.resume = 1;
		assert(!camera_io_init(&master));
		assert(parent.users == 1 && !hotjoin);
		assert(!camera_io_release(&master));
		assert(!parent.users);
	}
	puts("PASS camera I2C and I3C power acquisition, retry and balanced release");
}
