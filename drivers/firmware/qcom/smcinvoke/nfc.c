// SPDX-License-Identifier: GPL-2.0-only
/* Query NFC ownership through the native QTEE transport. */
#include <linux/export.h>
#include <linux/firmware/qcom/smcinvoke.h>
#include <linux/slab.h>
#include "si_object.h"

static int nfc_invoke(struct si_object *object, u32 op, struct si_arg *args)
{
	struct si_object_invoke_ctx *ctx;
	int ret, result;

	ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;
	ret = si_object_do_invoke(ctx, object, op, args, &result);
	kfree(ctx);
	return ret ? ret : result;
}

int qcom_qtee_nfc_get_state(u8 *state)
{
	struct si_arg env_args[3] = { { .type = SI_AT_IO }, { .type = SI_AT_OO } };
	struct si_arg open_args[3] = { { .type = SI_AT_IB }, { .type = SI_AT_OO } };
	struct si_arg query_args[3] = { { .type = SI_AT_IB }, { .type = SI_AT_OB } };
	u32 service = 0x108, peripheral = 0x506;
	u8 value = 0;
	int ret;

	if (!state)
		return -EINVAL;
	if (!si_core_ready())
		return -EPROBE_DEFER;
	/* IClientEnv_registerWithCredentials: implicit kernel VM credentials. */
	ret = nfc_invoke(ROOT_SI_OBJECT, 5, env_args);
	if (ret)
		goto out_env;
	if (typeof_si_object(env_args[1].o) != SI_OT_USER) {
		ret = -ENODEV;
		goto out_env;
	}
	open_args[0].b.addr = &service;
	open_args[0].b.size = sizeof(service);
	ret = nfc_invoke(env_args[1].o, 0, open_args);
	/* Only this service's FEATURE_NOT_SUPPORTED means legacy ownership. */
	if (ret == 12) {
		ret = 0;
		goto out_service;
	}
	if (ret)
		goto out_service;
	if (typeof_si_object(open_args[1].o) != SI_OT_USER) {
		ret = -ENODEV;
		goto out_service;
	}
	query_args[0].b.addr = &peripheral;
	query_args[0].b.size = sizeof(peripheral);
	query_args[1].b.addr = &value;
	query_args[1].b.size = sizeof(value);
	ret = nfc_invoke(open_args[1].o, 1, query_args);
	/* PERIPHERAL_NOT_FOUND is valid only for the hardware-state query. */
	if (ret == 10) {
		value = 0;
		ret = 0;
	} else if (!ret) {
		if (query_args[1].b.size != sizeof(value))
			ret = -EMSGSIZE;
		else if (value != 1 && value != 2)
			ret = -EPROTO;
	}

out_service:
	put_si_object(open_args[1].o);
out_env:
	put_si_object(env_args[1].o);
	if (!ret)
		*state = value;
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_qtee_nfc_get_state);
