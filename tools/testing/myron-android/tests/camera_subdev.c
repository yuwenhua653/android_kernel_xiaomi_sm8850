// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>

#define EPROBE_DEFER 517
#define CAM_SUBDEV_NAME_SIZE 32
#define V4L2_SUBDEV_FL_HAS_DEVNODE 1
#define CAM_DBG(...) ((void)0)
#define CAM_ERR(...) ((void)0)

struct node { bool linked; };
struct v4l2_subdev {
	void *v4l2_dev, *internal_ops;
	char name[CAM_SUBDEV_NAME_SIZE];
	int flags;
	struct { int num_pads, function; void *pads; const char *name; } entity;
};
struct cam_subdev {
	struct v4l2_subdev sd;
	struct node list;
	const char *name;
	void *internal_ops;
	int sd_flags, ent_function;
};
static int registry;
static struct { bool state; int count; void *v4l2_dev; } g_dev = { .v4l2_dev = &registry };
enum { CAM_SUBDEV_UNLOCK, CAM_SUBDEV_LOCK };
static bool mutating, registering, fail_device, fail_node;
static int close_list_size;
#define mutex_lock(lock) (assert(!registering), registering = true)
#define mutex_unlock(lock) (assert(registering), registering = false)
#define v4l2_subdev_init(sd, ops) ((void)(sd))
#define v4l2_set_subdevdata(sd, data) ((void)(sd))
#define v4l2_device_register_subdev_nodes(dev) (fail_node ? -EIO : 0)
#define video_device_node_name(node) "v4l-subdev"
#define list_sort(ctx, head, compare) assert(mutating)
#define list_add(node, head) set_link(node, true)
#define list_del_init(node) set_link(node, false)

static void cam_req_mgr_rwsem_write_op(int op)
{
	assert(registering && mutating != (op == CAM_SUBDEV_LOCK));
	mutating = op == CAM_SUBDEV_LOCK;
}

static void set_link(struct node *entry, bool attach)
{
	assert(mutating && entry->linked != attach);
	entry->linked = attach;
	close_list_size += attach ? 1 : -1;
}

static int v4l2_device_register_subdev(void *dev, struct v4l2_subdev *sd)
{
	assert(!sd->v4l2_dev);
	if (fail_device)
		return -EPROBE_DEFER;
	sd->v4l2_dev = dev;
	return 0;
}

static void v4l2_device_unregister_subdev(struct v4l2_subdev *sd)
{
	assert(registering && sd->v4l2_dev);
	sd->v4l2_dev = NULL;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct cam_subdev sensor = { .name = "sensor", .sd_flags = V4L2_SUBDEV_FL_HAS_DEVNODE };
	struct cam_subdev eeprom = { .name = "eeprom" };

	assert(cam_register_subdev(&sensor) == -EPROBE_DEFER);
	g_dev.state = true;
	assert(!cam_register_subdev(&sensor));
	fail_device = true;
	assert(cam_register_subdev(&eeprom) == -EPROBE_DEFER);
	fail_device = false;
	fail_node = true;
	assert(cam_register_subdev(&eeprom) == -EIO);
	assert(sensor.list.linked && !eeprom.list.linked && !eeprom.sd.v4l2_dev);
	assert(g_dev.count == 1 && close_list_size == 1);
	fail_node = false;
	assert(!cam_register_subdev(&eeprom));
	assert(g_dev.count == 2 && close_list_size == 2);
	assert(!cam_unregister_subdev(&eeprom));
	assert(!cam_unregister_subdev(&eeprom));
	assert(!cam_unregister_subdev(&sensor));
	assert(!close_list_size && !g_dev.count && !mutating && !registering);
	puts("PASS camera subdevice registration, node rollback, ordered close list and retry");
}
