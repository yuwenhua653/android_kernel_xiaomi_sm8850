// SPDX-License-Identifier: GPL-2.0
/*
 *mca_strategy_class.c
 *
 * mca strategy class driver
 *
 * Copyright (c) 2023-2023 Xiaomi Technologies Co., Ltd.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 */
#include <linux/module.h>
#include <linux/stat.h>
#include <linux/init.h>
#include <linux/ctype.h>
#include <linux/err.h>
#include <linux/slab.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/jiffies.h>
#include <linux/spinlock.h>
#include <linux/srcu.h>
#include <linux/mutex.h>
#include <mca/strategy/strategy_class.h>

struct mca_strategy_func_data {
	mca_strategy_func func;
	mca_strategy_get_status get_func;
	mca_strategy_set_config set_config;
	void *data;
};

/* Shared by charger_common and qcom-battery. Display-only adapter
 * capability in W, never a charging setpoint or a measured power.
 */
static atomic64_t wired_display = ATOMIC64_INIT(0);

void mca_strategy_publish_wired(int icon, int watts)
{
	u64 sample = 0;

	if (icon > 0 && watts >= 0)
		sample = ((u64)watts << 32) | (u32)icon;
	atomic64_set(&wired_display, sample);
}
EXPORT_SYMBOL_GPL(mca_strategy_publish_wired);

void mca_strategy_read_wired(int *icon, int *watts)
{
	u64 sample = atomic64_read(&wired_display);

	if (icon)
		*icon = (u32)sample;
	if (watts)
		*watts = sample >> 32;
}
EXPORT_SYMBOL_GPL(mca_strategy_read_wired);

static DEFINE_SPINLOCK(jeita_ready_lock);
static bool jeita_ready;
static unsigned long jeita_deadline;

void mca_strategy_jeita_publish(bool valid, unsigned long deadline)
{
	unsigned long flags;

	spin_lock_irqsave(&jeita_ready_lock, flags);
	jeita_ready = valid;
	jeita_deadline = deadline;
	spin_unlock_irqrestore(&jeita_ready_lock, flags);
}
EXPORT_SYMBOL_GPL(mca_strategy_jeita_publish);

bool mca_strategy_jeita_ready(void)
{
	unsigned long flags;
	bool result;

	spin_lock_irqsave(&jeita_ready_lock, flags);
	result = jeita_ready && time_before(jiffies, jeita_deadline);
	spin_unlock_irqrestore(&jeita_ready_lock, flags);
	return result;
}
EXPORT_SYMBOL_GPL(mca_strategy_jeita_ready);

static struct mca_strategy_func_data __rcu *g_mca_stg_func[STRATEGY_FUNC_TYPE_MAX];
static DEFINE_MUTEX(strategy_ops_lock);
DEFINE_STATIC_SRCU(strategy_ops_srcu);

static struct mca_strategy_func_data *mca_strategy_get_func_data(unsigned int type)
{
	if (type >= STRATEGY_FUNC_TYPE_MAX)
		return NULL;

	return srcu_dereference(g_mca_stg_func[type], &strategy_ops_srcu);
}

int mca_strategy_func_get_status(int type, int status, void *value)
{
	guard(srcu)(&strategy_ops_srcu);
	struct mca_strategy_func_data *temp_data = mca_strategy_get_func_data(type);

	if (!temp_data || !temp_data->get_func)
		return -1;

	return temp_data->get_func(status, value, temp_data->data);
}
EXPORT_SYMBOL(mca_strategy_func_get_status);

int mca_strategy_func_process(unsigned int type, int event, int value)
{
	guard(srcu)(&strategy_ops_srcu);
	struct mca_strategy_func_data *temp_data = mca_strategy_get_func_data(type);

	if (!temp_data || !temp_data->func)
		return -1;

	return temp_data->func(event, value, temp_data->data);
}
EXPORT_SYMBOL(mca_strategy_func_process);

int mca_strategy_func_set_config(int type, int conifg, int value)
{
	guard(srcu)(&strategy_ops_srcu);
	struct mca_strategy_func_data *temp_data = mca_strategy_get_func_data(type);

	if (!temp_data || !temp_data->set_config)
		return -1;

	return temp_data->set_config(conifg, value, temp_data->data);
}
EXPORT_SYMBOL(mca_strategy_func_set_config);

int mca_strategy_ops_register(unsigned int type, mca_strategy_func func,
	mca_strategy_get_status get_func, mca_strategy_set_config set_config, void *data)
{
	struct mca_strategy_func_data *entry, *old;

	if (type >= STRATEGY_FUNC_TYPE_MAX || (!func && !get_func && !set_config))
		return -EINVAL;
	entry = kzalloc(sizeof(*entry), GFP_KERNEL);
	if (!entry)
		return -ENOMEM;
	entry->func = func;
	entry->get_func = get_func;
	entry->set_config = set_config;
	entry->data = data;
	mutex_lock(&strategy_ops_lock);
	if ((type == STRATEGY_FUNC_TYPE_JEITA ||
	     type == STRATEGY_FUNC_TYPE_QUICK_CHARGE ||
	     type == STRATEGY_FUNC_TYPE_BUCK_CHARGE) &&
	    rcu_access_pointer(g_mca_stg_func[type])) {
		mutex_unlock(&strategy_ops_lock);
		kfree(entry);
		return -EBUSY;
	}
	old = rcu_replace_pointer(g_mca_stg_func[type], entry,
				  lockdep_is_held(&strategy_ops_lock));
	mutex_unlock(&strategy_ops_lock);
	if (old) {
		synchronize_srcu(&strategy_ops_srcu);
		kfree(old);
	}
	return 0;
}
EXPORT_SYMBOL(mca_strategy_ops_register);

int mca_strategy_ops_unregister(unsigned int type, void *data)
{
	struct mca_strategy_func_data *old;

	if (type >= STRATEGY_FUNC_TYPE_MAX)
		return -EINVAL;
	mutex_lock(&strategy_ops_lock);
	old = rcu_dereference_protected(g_mca_stg_func[type],
				      lockdep_is_held(&strategy_ops_lock));
	if (!old || old->data != data) {
		mutex_unlock(&strategy_ops_lock);
		return -ENOENT;
	}
	RCU_INIT_POINTER(g_mca_stg_func[type], NULL);
	mutex_unlock(&strategy_ops_lock);
	synchronize_srcu(&strategy_ops_srcu);
	kfree(old);
	return 0;
}
EXPORT_SYMBOL_GPL(mca_strategy_ops_unregister);

static struct platform_driver mca_strategy_class_driver = {
	.driver	= {
		.name = "mca_strategy_class",
	},
};


module_platform_driver(mca_strategy_class_driver);


MODULE_DESCRIPTION("mca strategy class");
MODULE_AUTHOR("getian@xiaomi.com");
MODULE_LICENSE("GPL v2");

