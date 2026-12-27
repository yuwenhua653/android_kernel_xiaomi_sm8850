// SPDX-License-Identifier: GPL-2.0-only
/* Read the same two public register ranges as Xiaomi's BQ27Z561 driver.
 * No MAC commands, authentication, flash updates, or charger control.
 */
#include <linux/i2c.h>
#include <linux/devm-helpers.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/notifier.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/power_supply.h>
#include <linux/timekeeping.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

struct bq_sample {
	int temp, uv, ua, soc, rm, fcc;
};

struct myron_bq {
	struct i2c_client *i2c;
	struct power_supply *psy;
	struct delayed_work poll;
	struct notifier_block supplier_nb;
	struct mutex lock;
	struct bq_sample sample;
	u64 refresh_at_ns, last_sample_ns;
	bool confirm, input_changed;
	int input_state;
	unsigned int errors;
	bool valid;
};

static int sample_read(struct i2c_client *c, struct bq_sample *s)
{
	u8 base[16], cap[6];
	int rc;

	rc = i2c_smbus_read_i2c_block_data(c, 0x06, sizeof(base), base);
	if (rc != sizeof(base))
		return rc < 0 ? rc : -EIO;
	rc = i2c_smbus_read_i2c_block_data(c, 0x2a, sizeof(cap), cap);
	if (rc != sizeof(cap))
		return rc < 0 ? rc : -EIO;
	s->temp = get_unaligned_le16(base) - 2730;
	s->uv = get_unaligned_le16(base + 2) * 1000;
	/* power_supply convention: positive into battery, negative out. */
	s->ua = (s16)get_unaligned_le16(base + 6) * 1000;
	s->rm = get_unaligned_le16(base + 10) * 1000;
	s->fcc = get_unaligned_le16(base + 12) * 1000;
	s->soc = get_unaligned_le16(cap + 2);
	/* Reject impossible bus samples, including an all-zero capacity block
	 * paired with a non-empty pack. Do not substitute guessed values.
	 */
	if (s->temp < -600 || s->temp > 1500 ||
	    s->uv < 1500000 || s->uv > 6000000 ||
	    abs(s->ua) > 30000000 || s->soc > 100 ||
	    s->fcc <= 0 || s->fcc > 20000000 ||
	    s->rm > s->fcc + s->fcc / 10 ||
	    (!s->soc && s->rm > s->fcc / 10))
		return -ERANGE;
	return 0;
}

static const enum power_supply_property bq_props[] = {
	POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CAPACITY, POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_CHARGE_COUNTER, POWER_SUPPLY_PROP_CHARGE_FULL,
};

/*
 * Read only the cache of our companion MCA driver. Its STATUS already
 * distinguishes a confirmed unplug from a paused charger. No GLink I/O,
 * retained PSY reference, or gauge lock across a supplier callback.
 * mr_remove() drains readers under the same device lock.
 */
static int bq_read_supplier(struct power_supply *psy, void *data)
{
	union power_supply_propval v;
	int *state = data;

	if (strcmp(dev_name(&psy->dev), "usb"))
		return 0;
	*state = POWER_SUPPLY_STATUS_UNKNOWN;
	if (!device_trylock(&psy->dev))
		return 1;
	if (READ_ONCE(psy->removing) || !READ_ONCE(psy->initialized) ||
	    !psy->dev.parent ||
	    !of_device_is_compatible(psy->dev.parent->of_node, "mca,business_charger") ||
	    power_supply_get_property_direct(psy, POWER_SUPPLY_PROP_MODEL_NAME, &v) ||
	    !v.strval)
		goto out;
	if (strcmp(v.strval, "myron-mca-readonly")) {
		*state = -ENODEV;
		goto out;
	}
	if (power_supply_get_property_direct(psy, POWER_SUPPLY_PROP_STATUS, &v))
		goto out;
	if (v.intval != POWER_SUPPLY_STATUS_UNKNOWN)
		*state = v.intval;
	else if (!power_supply_get_property_direct(psy, POWER_SUPPLY_PROP_ONLINE, &v) &&
		 v.intval == 1)
		*state = -EAGAIN; /* valid input, firmware phase unknown */
out:
	device_unlock(&psy->dev);
	return 1;
}

static int bq_battery_status(const struct bq_sample *s)
{
	int state = -ENODEV;

	power_supply_for_each_psy(&state, bq_read_supplier);
	switch (state) {
	case POWER_SUPPLY_STATUS_FULL:
		if (s->soc == 100)
			return POWER_SUPPLY_STATUS_FULL;
		fallthrough;
	case POWER_SUPPLY_STATUS_NOT_CHARGING:
		/* A change of phase can precede the next gauge sample. */
		return s->ua > 0 ? POWER_SUPPLY_STATUS_UNKNOWN :
				   POWER_SUPPLY_STATUS_NOT_CHARGING;
	case POWER_SUPPLY_STATUS_CHARGING:
	case -EAGAIN:
		return s->ua > 0 ? POWER_SUPPLY_STATUS_CHARGING :
				   POWER_SUPPLY_STATUS_NOT_CHARGING;
	case POWER_SUPPLY_STATUS_DISCHARGING:
		return s->ua < 0 ? POWER_SUPPLY_STATUS_DISCHARGING :
				   POWER_SUPPLY_STATUS_UNKNOWN;
	case -ENODEV:
		/* Gauge-only configurations retain the independent estimate. */
		return s->ua > 0 ? POWER_SUPPLY_STATUS_CHARGING :
		       s->ua < 0 ? POWER_SUPPLY_STATUS_DISCHARGING :
				   POWER_SUPPLY_STATUS_NOT_CHARGING;
	default:
		return POWER_SUPPLY_STATUS_UNKNOWN;
	}
}

static int bq_get(struct power_supply *psy, enum power_supply_property prop,
		  union power_supply_propval *val)
{
	struct myron_bq *b = power_supply_get_drvdata(psy);
	struct bq_sample s;
	bool valid;

	mutex_lock(&b->lock);
	s = b->sample;
	valid = b->valid;
	mutex_unlock(&b->lock);
	if (prop == POWER_SUPPLY_PROP_PRESENT) {
		val->intval = valid;
		return 0;
	}
	if (prop == POWER_SUPPLY_PROP_STATUS) {
		val->intval = valid ? bq_battery_status(&s) : POWER_SUPPLY_STATUS_UNKNOWN;
		return 0;
	}
	if (!valid)
		return -ENODATA;
	switch (prop) {
	case POWER_SUPPLY_PROP_CAPACITY:       val->intval = s.soc; break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:    val->intval = s.uv; break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:    val->intval = s.ua; break;
	case POWER_SUPPLY_PROP_TEMP:           val->intval = s.temp; break;
	case POWER_SUPPLY_PROP_CHARGE_COUNTER: val->intval = s.rm; break;
	case POWER_SUPPLY_PROP_CHARGE_FULL:    val->intval = s.fcc; break;
	default: return -EINVAL;
	}
	return 0;
}

static const struct power_supply_desc bq_desc = {
	.name = "battery",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = bq_props,
	.num_properties = ARRAY_SIZE(bq_props),
	.get_property = bq_get,
};

/* The USB source polls more often than the gauge. A cable change can
 * otherwise be paired with the *previous* current for the entire 10 s
 * gauge period. Only expedite a real phase transition, never a voltage
 * fluctuation. The blocking notifier itself must not use the I2C bus.
 */
static int bq_input_event(struct notifier_block *nb, unsigned long event, void *ptr)
{
	struct myron_bq *b = container_of(nb, struct myron_bq, supplier_nb);
	struct power_supply *psy = ptr;
	int state = -ENODEV;

	if (event != PSY_EVENT_PROP_CHANGED || !psy || psy == b->psy ||
	    !psy->dev.parent ||
	    !of_device_is_compatible(psy->dev.parent->of_node, "mca,business_charger") ||
	    !bq_read_supplier(psy, &state) || state == -ENODEV)
		return NOTIFY_DONE;

	mutex_lock(&b->lock);
	if (state != b->input_state) {
		b->input_state = state;
		if (b->valid) {
			b->input_changed = true;
			if (b->refresh_at_ns) {
				b->refresh_at_ns = 0;
				mod_delayed_work(system_freezable_wq, &b->poll, 0);
			}
		}
	}
	mutex_unlock(&b->lock);
	return NOTIFY_OK;
}

static void bq_drop_notifier(void *data)
{
	struct myron_bq *b = data;

	power_supply_unreg_notifier(&b->supplier_nb);
}

static void bq_poll(struct work_struct *work)
{
	struct myron_bq *b = container_of(to_delayed_work(work), struct myron_bq, poll);
	struct bq_sample s = {};
	int rc;
	unsigned int secs = 10;
	bool changed, input_changed;

	/* Leave events arriving during I/O for the next sample. */
	mutex_lock(&b->lock);
	input_changed = b->input_changed;
	b->input_changed = false;
	b->refresh_at_ns = 0;
	mutex_unlock(&b->lock);
	rc = sample_read(b->i2c, &s);
	mutex_lock(&b->lock);
	if (!rc) {
		u64 stamp = ktime_get_boottime_ns();
		bool step = b->valid &&
			(abs(s.soc - b->sample.soc) > 1 ||
			 abs(s.fcc - b->sample.fcc) * 20 >= b->sample.fcc);

		/* Trace the step and the following normal poll, never clamp SOC
		 * or schedule a wakeup to confirm a change during suspend.
		 */
		if (step || b->confirm)
			dev_info_ratelimited(&b->i2c->dev,
				"MYRON64 gauge dt_ms=%llu soc=%d->%d rm_uah=%d->%d fcc_uah=%d->%d ua=%d temp=%d step=%d confirm=%d\n",
				(unsigned long long)((stamp - b->last_sample_ns) / NSEC_PER_MSEC),
				b->sample.soc, s.soc, b->sample.rm, s.rm,
				b->sample.fcc, s.fcc, s.ua, s.temp, step, b->confirm);
		b->last_sample_ns = stamp;
		b->confirm = step;
		if (!b->valid)
			dev_info(&b->i2c->dev, "MYRON29 gauge valid soc=%d mV=%d dC=%d mA=%d\n",
				 s.soc, s.uv / 1000, s.temp, s.ua / 1000);
		changed = input_changed || !b->valid || memcmp(&s, &b->sample, sizeof(s));
		b->errors = 0;
		b->valid = true;
		b->sample = s;
	} else {
		changed = b->valid;
		b->confirm = false;
		b->valid = false;
		if (b->errors < 5) {
			dev_warn(&b->i2c->dev, "MYRON29 gauge unavailable rc=%d\n", rc);
			b->errors++;
		}
		secs = 1U << b->errors;
	}
	/* Count time asleep towards the same poll or retry interval. */
	if (!rc && b->input_changed)
		secs = 0;
	else
		b->refresh_at_ns = ktime_get_boottime_ns() + (u64)secs * NSEC_PER_SEC;
	mutex_unlock(&b->lock);
	if (changed)
		power_supply_changed(b->psy);
	queue_delayed_work(system_freezable_wq, &b->poll, secs * HZ);
}

static int bq_resume(struct device *dev)
{
	struct myron_bq *b = dev_get_drvdata(dev);

	/*
	 * Jiffies stopped during sleep. Expedite an overdue sample after thaw
	 * without issuing I2C transfers during resume or arming a wake timer.
	 * Zero denotes an already queued first sample or catch-up poll.
	 */
	mutex_lock(&b->lock);
	if (b->refresh_at_ns && ktime_get_boottime_ns() >= b->refresh_at_ns) {
		b->refresh_at_ns = 0;
		mod_delayed_work(system_freezable_wq, &b->poll, 0);
	}
	mutex_unlock(&b->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(bq_pm_ops, NULL, bq_resume);

static void bq_unregister(void *data)
{
	power_supply_unregister(data);
}

/* Android labels the original MCA battery path. Publishing under the I2C
 * client produces generic sysfs files that the vendor health HAL can't read.
 * Keep the I2C device in charge of poll cancellation and unregister.
 */
static int bq_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct power_supply_config cfg = {};
	struct platform_device *business;
	struct device_node *np;
	struct myron_bq *b;
	int rc;

	if (client->addr != 0x55 ||
	    !i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_READ_I2C_BLOCK))
		return -ENODEV;
	b = devm_kzalloc(dev, sizeof(*b), GFP_KERNEL);
	if (!b)
		return -ENOMEM;
	b->i2c = client;
	mutex_init(&b->lock);
	np = of_find_compatible_node(NULL, NULL, "mca,business_battery");
	if (!np || !of_device_is_available(np)) {
		of_node_put(np);
		return dev_err_probe(dev, -ENODEV, "MYRON29 MCA battery node unavailable\n");
	}
	business = of_find_device_by_node(np);
	of_node_put(np);
	if (!business)
		return dev_err_probe(dev, -EPROBE_DEFER, "MYRON29 MCA battery parent\n");
	cfg.fwnode = dev_fwnode(&business->dev);
	cfg.drv_data = b;
	b->psy = power_supply_register(&business->dev, &bq_desc, &cfg);
	dev_info(dev, "MYRON29 battery parent=%s rc=%d\n", dev_name(&business->dev),
		 PTR_ERR_OR_ZERO(b->psy));
	put_device(&business->dev);
	if (IS_ERR(b->psy))
		return dev_err_probe(dev, PTR_ERR(b->psy), "MYRON29 battery registration\n");
	rc = devm_add_action_or_reset(dev, bq_unregister, b->psy);
	if (rc)
		return rc;
	rc = devm_delayed_work_autocancel(dev, &b->poll, bq_poll);
	if (rc)
		return rc;
	/* Reverse devres order drains the notifier before work cancellation
	 * and unregistering the battery. The normal poll works independently.
	 */
	b->input_state = -ENODEV;
	b->supplier_nb.notifier_call = bq_input_event;
	rc = power_supply_reg_notifier(&b->supplier_nb);
	if (!rc) {
		rc = devm_add_action_or_reset(dev, bq_drop_notifier, b);
		if (rc)
			return rc;
	} else {
		dev_warn(dev, "USB event notifier unavailable (%d), using gauge poll\n", rc);
	}
	i2c_set_clientdata(client, b);
	queue_delayed_work(system_freezable_wq, &b->poll, 0);
	return 0;
}

static const struct of_device_id bq_dt[] = {
	{ .compatible = "ti,bq27z561_master" },
	{}
};
MODULE_DEVICE_TABLE(of, bq_dt);

static const struct i2c_device_id bq_id[] = {
	{ "myron-bq27z561" },
	{}
};
MODULE_DEVICE_TABLE(i2c, bq_id);

static struct i2c_driver myron_bq_driver = {
	.driver.name = "myron-bq27z561",
	.driver.of_match_table = bq_dt,
	.driver.pm = pm_sleep_ptr(&bq_pm_ops),
	.probe = bq_probe,
	.id_table = bq_id,
};
module_i2c_driver(myron_bq_driver);
MODULE_DESCRIPTION("Read-only Myron BQ27Z561 measurements");
MODULE_VERSION("myron-v29");
MODULE_LICENSE("GPL");
