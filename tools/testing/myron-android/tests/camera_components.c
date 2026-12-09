// SPDX-License-Identifier: GPL-2.0
/* Exercise resource ownership during camera component bind and unbind. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>

#define EPROBE_DEFER 517
#define CAM_ERR(...) ((void)0)
#define CAM_DBG(...) ((void)0)
#define CAM_INFO(...) ((void)0)
#define CAM_GET_TIMESTAMP(...) ((void)0)
#define CAM_GET_TIMESTAMP_DIFF_IN_MICRO(...) ((void)0)
#define cam_req_mgr_debug_record_bind_time(...) ((void)0)
#define cam_req_mgr_debug_bind_latency_cleanup() ((void)0)
#define mutex_init(...) ((void)0)
#define mutex_destroy(...) ((void)0)
#define spin_lock_init(...) ((void)0)
#define INIT_LIST_HEAD(...) ((void)0)

struct device { int kobj; };
struct timespec64 { long tv_sec; };
static struct { bool state, shutdown_state; int open_cnt; } g_dev;
enum resource { V4L2, MEDIA, VIDEO, UTIL, CORE, COMPONENTS, VM_INFO,
	VM_CALLBACK, ATTRIBUTE, WORKER, FAULTS, RESOURCE_COUNT };
static enum resource failure;
static bool owned[RESOURCE_COUNT];
static void *g_cam_req_mgr_timer_cachep;
static int unused_cache;
#define KMEM_CACHE(...) (&unused_cache)

static int acquire(enum resource res)
{
	if (res == failure)
		return -EPROBE_DEFER;
	assert(!owned[res]);
	owned[res] = true;
	return 0;
}

static int release(enum resource res)
{
	assert(owned[res]);
	if (res == VM_CALLBACK || res == COMPONENTS)
		assert(!owned[FAULTS]);
	owned[res] = false;
	return 0;
}

static int bind_all(void)
{
	assert(g_dev.state && owned[CORE] && owned[UTIL]);
	return acquire(COMPONENTS);
}

static void unbind_all(void)
{
	assert(g_dev.state && owned[CORE] && owned[UTIL] && !owned[VM_CALLBACK]);
	release(COMPONENTS);
}

#define cam_v4l2_device_setup(dev) acquire(V4L2)
#define cam_media_device_setup(dev) acquire(MEDIA)
#define cam_video_device_setup() acquire(VIDEO)
#define cam_req_mgr_util_init() acquire(UTIL)
#define cam_req_mgr_core_device_init() acquire(CORE)
#define component_bind_all(dev, data) bind_all()
#define cam_vmrm_populate_io_resource_info() (failure == VM_INFO ? -EPROBE_DEFER : 0)
#define cam_vmrm_register_gh_callback() acquire(VM_CALLBACK)
#define sysfs_create_file(kobj, attr) acquire(ATTRIBUTE)
#define cam_worker_wrapper_prop_update_init() acquire(WORKER)
#define cam_worker_wrapper_prop_update_deinit() release(WORKER)
#define sysfs_remove_file(kobj, attr) release(ATTRIBUTE)
#define cam_vmrm_unregister_gh_callback() release(VM_CALLBACK)
#define component_unbind_all(dev, data) unbind_all()
#define cam_req_mgr_destroy_timer_slab() (g_cam_req_mgr_timer_cachep = NULL)
#define cam_req_mgr_core_device_deinit() release(CORE)
#define cam_req_mgr_util_deinit() release(UTIL)
#define cam_video_device_cleanup() release(VIDEO)
#define cam_media_device_cleanup() release(MEDIA)
#define cam_v4l2_device_cleanup() release(V4L2)

static int cam_smmu_start_faults(void)
{
	assert(owned[COMPONENTS] && owned[WORKER] && owned[VM_CALLBACK]);
	return acquire(FAULTS);
}
static void cam_smmu_stop_faults(void)
{
	owned[FAULTS] = false;
}
/* DRIVER FUNCTIONS */

static void assert_empty(void)
{
	for (int i = 0; i < RESOURCE_COUNT; i++)
		assert(!owned[i]);
	assert(!g_dev.state && !g_cam_req_mgr_timer_cachep);
}

int main(void)
{
	struct device dev = {0};
	for (int i = 0; i < RESOURCE_COUNT; i++) {
		failure = i;
		assert(cam_req_mgr_component_master_bind(&dev) == -EPROBE_DEFER);
		assert_empty();
		failure = RESOURCE_COUNT;
		assert(!cam_req_mgr_component_master_bind(&dev));
		assert(g_dev.state && owned[COMPONENTS] && owned[VM_CALLBACK] && owned[WORKER] && owned[FAULTS]);
		cam_req_mgr_component_master_unbind(&dev);
		assert_empty();
	}
	puts("PASS camera master bind, complete rollback at each stage and clean rebind");
}
