// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CONFIG_QCOM_CANOE_SMCINVOKE 1
#define IS_ENABLED(option) (option)
#include <linux/IClientEnv.h>
#include <linux/CTrustedCameraDriver.h>
#include <linux/ITrustedCameraDriver.h>

typedef uint32_t u32;
typedef uint64_t u64;
#define GFP_KERNEL 0
#define EPROBE_DEFER 517
#define EXPORT_SYMBOL_GPL(name)
#define SI_OT_USER 2

struct si_object { int refs; };
struct si_object_invoke_ctx { int unused; };
enum { SI_AT_END, SI_AT_IB, SI_AT_OB, SI_AT_IO, SI_AT_OO };
struct si_arg {
	int type;
	union {
		struct { void *addr; size_t size; } b;
		struct si_object *o;
	};
};

static struct si_object root, env, camera;
#define ROOT_SI_OBJECT (&root)
static bool ready, no_memory, omit_object, short_version;
static int transport, secure_status, calls, live_contexts;
static int get_si_object(struct si_object *o) { assert(o && o->refs > 0); return ++o->refs; }
static void put_si_object(struct si_object *o) { if (o) { assert(o->refs > 0); --o->refs; } }
static int typeof_si_object(struct si_object *o) { return o ? SI_OT_USER : 0; }
static bool si_core_ready(void) { return ready; }
static void *kzalloc(size_t size, int flags)
{
	if (no_memory)
		return NULL;
	live_contexts++;
	return calloc(1, size);
}
static void kfree(void *p) { assert(p); live_contexts--; free(p); }

static int si_object_do_invoke(struct si_object_invoke_ctx *ctx,
		struct si_object *obj, u32 op, struct si_arg *args, int *result)
{
	calls++;
	*result = secure_status;
	if (transport || secure_status)
		return transport;
	if (obj == &root || obj == &env) {
		struct si_object *out = obj == &root ? &env : &camera;

		if (obj == &root) {
			assert(op == IClientEnv_OP_registerWithCredentials);
			assert(args[0].type == SI_AT_IO && !args[0].o);
		} else {
			assert(op == IClientEnv_OP_open);
			assert(args[0].type == SI_AT_IB && args[0].b.size == sizeof(u32));
			assert(*(u32 *)args[0].b.addr == CTrustedCameraDriver_UID);
		}
		assert(args[1].type == SI_AT_OO && args[2].type == SI_AT_END);
		if (!omit_object) {
			out->refs++;
			args[1].o = out;
		}
	} else {
		assert(obj == &camera && args[1].type == SI_AT_END);
		if (op == ITRUSTEDCAMERADRIVER_OP_GETVERSION) {
			u32 v[] = { 2, 5, 1 };

			assert(args[0].type == SI_AT_OB && args[0].b.size == sizeof(v));
			memcpy(args[0].b.addr, v, sizeof(v));
			if (short_version)
				args[0].b.size -= sizeof(u32);
		} else {
			assert(args[0].type == SI_AT_IB);
			switch (op) {
			case ITRUSTEDCAMERADRIVER_OP_DYNAMICCONFIGUREFDPORT:
				assert(args[0].b.size == sizeof(u32));
				break;
			case ITRUSTEDCAMERADRIVER_OP_DYNAMICPROTECTSENSOR:
				assert(args[0].b.size == sizeof(ITCDriverSensorInfo));
				break;
			case ITRUSTEDCAMERADRIVER_OP_DYNAMICCONFIGUREPORTSV2:
				assert(args[0].b.size == sizeof(struct PortInfo));
				break;
			default:
				abort();
			}
		}
	}
	return 0;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct Object e = Object_NULL, c = Object_NULL;
	struct PortInfo ports = { .hw_type = ITRUSTEDCAMERADRIVER_IPE, .num_ports = 2 };
	ITCDriverSensorInfo sensor = { .phy_lane_sel_mask = 1 };
	u32 arch, max, min;
	int before;

	assert(trusted_camera_client_env(&e) == -EPROBE_DEFER && !calls && !e.invoke);
	ready = true;
	no_memory = true;
	assert(trusted_camera_client_env(&e) == -ENOMEM && !calls);
	no_memory = false;
	transport = -EAGAIN;
	assert(trusted_camera_client_env(&e) == -EAGAIN && !e.invoke);
	transport = 0;
	omit_object = true;
	assert(trusted_camera_client_env(&e) == -ENODEV && !e.invoke);
	omit_object = false;
	assert(!trusted_camera_client_env(&e) && env.refs == 1);
	before = calls;
	assert(IClientEnv_open(e, CTrustedCameraDriver_UID + 1, &c) == -EACCES);
	assert(calls == before && !c.invoke);
	secure_status = 12;
	assert(IClientEnv_open(e, CTrustedCameraDriver_UID, &c) == 12 && !c.invoke);
	secure_status = 0;
	assert(!IClientEnv_open(e, CTrustedCameraDriver_UID, &c) && camera.refs == 1);
	assert(!Object_retain(c) && camera.refs == 2);
	assert(!Object_release(c) && camera.refs == 1);
	assert(!ITrustedCameraDriver_getVersion(c, &arch, &max, &min));
	assert(arch == 2 && max == 5 && min == 1);
	short_version = true;
	assert(ITrustedCameraDriver_getVersion(c, &arch, &max, &min) == -EMSGSIZE);
	short_version = false;
	assert(!ITrustedCameraDriver_dynamicProtectSensor(c, &sensor));
	assert(!ITrustedCameraDriver_dynamicConfigureFDPort(c, 0));
	assert(!ITrustedCameraDriver_dynamicConfigurePortsV2(c, &ports, 1));
	before = calls;
	assert(ITrustedCameraDriver_dynamicConfigurePortsV2(c, &ports, 2) == -EINVAL);
	assert(calls == before);
	secure_status = ITRUSTEDCAMERADRIVER_ERROR_NOT_ALLOWED;
	assert(ITrustedCameraDriver_dynamicConfigureFDPort(c, 1) == secure_status);
	assert(!Object_release(c) && !Object_release(e));
	assert(!camera.refs && !env.refs && !live_contexts);
	puts("PASS trusted camera client: credentials, service scope, four generated calls, wire sizes, refusal, transport and object release");
}
