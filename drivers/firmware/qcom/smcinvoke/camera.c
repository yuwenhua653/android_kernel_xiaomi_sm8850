// SPDX-License-Identifier: GPL-2.0-only
/* Kernel client for the Qualcomm trusted camera service. */
#include <linux/export.h>
#include <linux/firmware/qcom/camera_object.h>
#include <linux/slab.h>
#include "si_object.h"

enum {
	CAMERA_SERVICE_UID = 283,
	ENV_OPEN = 0,
	ENV_REGISTER_WITH_CREDENTIALS = 5,
	CAMERA_PROTECT_SENSOR = 0,
	CAMERA_GET_VERSION = 1,
	CAMERA_CONFIGURE_FD = 3,
	CAMERA_CONFIGURE_PORTS = 4,
	MINK_RETAIN = 0xfffe,
	MINK_RELEASE = 0xffff,
};

static int camera_invoke(struct si_object *obj, u32 op, struct si_arg *args)
{
	struct si_object_invoke_ctx *ctx;
	int ret, result;

	ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ret = si_object_do_invoke(ctx, obj, op, args, &result);
	kfree(ctx);
	return ret ? ret : result;
}

static int camera_object_ref(struct si_object *obj, u32 op, u32 counts)
{
	if (counts)
		return -EINVAL;
	if (op == MINK_RETAIN)
		return get_si_object(obj) ? 0 : -ENODEV;
	put_si_object(obj);
	return 0;
}

static int camera_method(void *obj, u32 op, union ObjectArg *a, u32 counts)
{
	struct si_arg args[2] = {};
	int ret;

	if (op == MINK_RETAIN || op == MINK_RELEASE)
		return camera_object_ref(obj, op, counts);
	if (!a || !a->b.ptr)
		return -EINVAL;
	switch (op) {
	case CAMERA_GET_VERSION:
		/* The generated interface returns three u32s in one buffer. */
		if (counts != 0x10 || a->b.size != 3 * sizeof(u32))
			return -EINVAL;
		args[0].type = SI_AT_OB;
		break;
	case CAMERA_PROTECT_SENSOR:
		/* ITCDriverSensorInfo: four u32s followed by three u64s. */
		if (counts != 1 || a->b.size != 4 * sizeof(u32) + 3 * sizeof(u64))
			return -EINVAL;
		args[0].type = SI_AT_IB;
		break;
	case CAMERA_CONFIGURE_FD:
		if (counts != 1 || a->b.size != sizeof(u32))
			return -EINVAL;
		args[0].type = SI_AT_IB;
		break;
	case CAMERA_CONFIGURE_PORTS:
		/* Myron sends one PortInfo: five u32s and 65 port IDs. */
		if (counts != 1 || a->b.size != (5 + 65) * sizeof(u32))
			return -EINVAL;
		args[0].type = SI_AT_IB;
		break;
	default:
		return -EOPNOTSUPP;
	}
	args[0].b.addr = a->b.ptr;
	args[0].b.size = a->b.size;
	ret = camera_invoke(obj, op, args);
	if (!ret && op == CAMERA_GET_VERSION && args[0].b.size != a->b.size)
		return -EMSGSIZE;
	return ret;
}

static int camera_env_method(void *env, u32 op, union ObjectArg *a, u32 counts)
{
	struct si_arg args[3] = { { .type = SI_AT_IB }, { .type = SI_AT_OO } };
	u32 uid;
	int ret;

	if (op == MINK_RETAIN || op == MINK_RELEASE)
		return camera_object_ref(env, op, counts);
	/* IClientEnv_open: one input u32 followed by one output object. */
	if (op != ENV_OPEN || counts != 0x1001 || !a)
		return -EINVAL;
	a[1].o = (struct Object){};
	if (!a[0].b.ptr || a[0].b.size != sizeof(uid))
		return -EINVAL;
	memcpy(&uid, a[0].b.ptr, sizeof(uid));
	if (uid != CAMERA_SERVICE_UID)
		return -EACCES;
	args[0].b.addr = &uid;
	args[0].b.size = sizeof(uid);
	ret = camera_invoke(env, op, args);
	if (ret)
		return ret;
	if (typeof_si_object(args[1].o) != SI_OT_USER) {
		put_si_object(args[1].o);
		return -ENODEV;
	}
	a[1].o = (struct Object){ camera_method, args[1].o };
	return 0;
}

int qcom_qtee_camera_client_env(struct Object *env)
{
	struct si_arg args[3] = { { .type = SI_AT_IO }, { .type = SI_AT_OO } };
	int ret;

	if (!env)
		return -EINVAL;
	*env = (struct Object){};
	if (!si_core_ready())
		return -EPROBE_DEFER;
	/* The normal-world kernel registers with its implicit VM credentials. */
	ret = camera_invoke(ROOT_SI_OBJECT, ENV_REGISTER_WITH_CREDENTIALS, args);
	if (ret)
		return ret;
	if (typeof_si_object(args[1].o) != SI_OT_USER) {
		put_si_object(args[1].o);
		return -ENODEV;
	}
	*env = (struct Object){ camera_env_method, args[1].o };
	return 0;
}
EXPORT_SYMBOL_GPL(qcom_qtee_camera_client_env);
