// SPDX-License-Identifier: GPL-2.0-only
/* Bridge from the Nezha BQ27Z561 power supply to MCA consumers. */
#include <linux/err.h>
#include <linux/limits.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <linux/power/bq27xxx_battery.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_sysfs.h>
#include <mca/common/mca_voter.h>
#include <mca/platform/platform_buckchg_class.h>
#include <mca/platform/platform_fg_ic_ops.h>
#include <mca/strategy/strategy_class.h>
#include <mca/strategy/strategy_fg_class.h>

enum nezha_fg_mode {
	NEZHA_FG_UNSET,
	NEZHA_FG_UNCERTAIN,
	NEZHA_FG_OFF,
	NEZHA_FG_ON,
};

enum nezha_fg_term_state {
	NEZHA_TERM_IDLE,
	NEZHA_TERM_APPLY,
	NEZHA_TERM_HELD,
	NEZHA_TERM_RELEASE,
};

struct nezha_fg_psy {
	struct power_supply *psy;
	struct mutex lock;
	u32 pack_watts;
	u8 digest[BQ27Z561_DIGEST_SIZE];
	bool digest_valid;
	bool digest_read;
	bool authentic;
	bool slave_selected;
	enum nezha_fg_mode mode;
	enum nezha_fg_term_state term;
	u32 recharge_rsoc;
	struct delayed_work recharge_work;
	struct notifier_block plug_nb;
	bool stopping;
};

static int nezha_fg_read(void *data, enum power_supply_property prop, int *out)
{
	struct nezha_fg_psy *fg = data;
	union power_supply_propval val;
	int ret;

	if (!fg || !out)
		return -EINVAL;
	ret = power_supply_get_property(fg->psy, prop, &val);
	if (ret)
		return ret;
	*out = val.intval;
	return 0;
}

#define NEZHA_FG_READ(name, prop) \
static int name(void *data, int *out) \
{ \
	return nezha_fg_read(data, prop, out); \
}

/* MCA uses deci-C and uAh, as does power_supply. */
NEZHA_FG_READ(nezha_fg_temp, POWER_SUPPLY_PROP_TEMP)
NEZHA_FG_READ(nezha_fg_cycle, POWER_SUPPLY_PROP_CYCLE_COUNT)
NEZHA_FG_READ(nezha_fg_dc, POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN)
NEZHA_FG_READ(nezha_fg_rm, POWER_SUPPLY_PROP_CHARGE_NOW)
NEZHA_FG_READ(nezha_fg_fcc, POWER_SUPPLY_PROP_CHARGE_FULL)
NEZHA_FG_READ(nezha_fg_health, POWER_SUPPLY_PROP_HEALTH)

static int nezha_fg_soc(void *data, int *out)
{
	int val, ret;

	if (!out)
		return -EINVAL;
	ret = nezha_fg_read(data, POWER_SUPPLY_PROP_CAPACITY, &val);
	if (ret)
		return ret;
	if (val < 0 || val > 100)
		return -ERANGE;
	*out = val;
	return 0;
}

static int nezha_fg_get_soc(void *data)
{
	int soc, ret = nezha_fg_soc(data, &soc);

	return ret ? ret : soc;
}

static int nezha_fg_voltage(void *data, int *out)
{
	int uv, ret;

	if (!out)
		return -EINVAL;
	ret = nezha_fg_read(data, POWER_SUPPLY_PROP_VOLTAGE_NOW, &uv);
	if (ret)
		return ret;
	if (uv <= 0)
		return -ERANGE;
	/* MCA voltage consumers use mV. */
	*out = uv / 1000;
	return 0;
}

static int nezha_fg_current(void *data, int *out)
{
	int ua, ret;

	if (!out)
		return -EINVAL;
	ret = nezha_fg_read(data, POWER_SUPPLY_PROP_CURRENT_NOW, &ua);
	if (ret)
		return ret;
	if (ua == INT_MIN)
		return -ERANGE;
	/* BQ power_supply: positive charging. MCA: negative charging, still uA. */
	*out = -ua;
	return 0;
}

static int nezha_fg_ready(void *data)
{
	int present, ret = nezha_fg_read(data, POWER_SUPPLY_PROP_PRESENT, &present);

	return ret ? ret : !!present;
}

static bool nezha_fg_done(void *data)
{
	struct nezha_fg_psy *fg = data;
	int status, ret;

	guard(mutex)(&fg->lock);
	if (fg->term == NEZHA_TERM_HELD)
		return true;
	ret = nezha_fg_read(fg, POWER_SUPPLY_PROP_STATUS, &status);
	/* The legacy bool API cannot return errors; unknown must not mean full. */
	return !ret && status == POWER_SUPPLY_STATUS_FULL;
}

/* The BMD and charge-pump checks need a live gauge read. PRESENT is cached. */
static int nezha_fg_chip_ok(void *data)
{
	struct nezha_fg_psy *fg = data;
	int mv, ret;

	guard(mutex)(&fg->lock);
	if (fg->stopping)
		return -ENODEV;
	ret = nezha_fg_voltage(fg, &mv);
	return ret ? ret : mv > 0;
}

/* An unsuccessful write may have reached the gauge. Keep the mode unknown
 * until both halves of a subsequent disable transaction are acknowledged.
 */
static int nezha_fg_set_mode_locked(struct nezha_fg_psy *fg, bool enable)
{
	enum nezha_fg_mode target = enable ? NEZHA_FG_ON : NEZHA_FG_OFF;
	int ret;

	if (!fg->pack_watts)
		return -EOPNOTSUPP;
	if (enable && !fg->authentic)
		return -EACCES;
	if (fg->mode == target)
		return 0;
	fg->mode = NEZHA_FG_UNCERTAIN;
	ret = bq27z561_nezha_fastcharge(fg->psy, enable);
	if (!ret)
		fg->mode = target;
	else if (enable && !bq27z561_nezha_fastcharge(fg->psy, false))
		fg->mode = NEZHA_FG_OFF;
	return ret;
}

/* The China single-pack profile expresses the recharge threshold in
 * hundredths of a percent of remaining/full gauge capacity.
 */
static int nezha_fg_recharge_due(struct nezha_fg_psy *fg, bool *due)
{
	int rm, fcc, ret;

	ret = nezha_fg_rm(fg, &rm);
	if (!ret)
		ret = nezha_fg_fcc(fg, &fcc);
	if (ret)
		return ret;
	if (rm < 0 || fcc < 1000 || rm > fcc)
		return -ERANGE;
	*due = div_s64((s64)(rm / 1000) * 10000, fcc / 1000) <= fg->recharge_rsoc;
	return 0;
}

static int nezha_fg_apply_term(struct nezha_fg_psy *fg)
{
	struct mca_votable *enable = mca_find_votable("chg_enable");
	struct mca_votable *current_limit = mca_find_votable("buck_charge_curr");
	int ret;

	if (!enable || !current_limit)
		return -ENODEV;
	ret = mca_vote(enable, "term_recharge", true, 0);
	if (!ret)
		ret = mca_vote(current_limit, "qc_done", false, 0);
	if (!ret)
		fg->term = NEZHA_TERM_HELD;
	return ret;
}

static int nezha_fg_release_term(struct nezha_fg_psy *fg)
{
	struct mca_votable *enable = mca_find_votable("chg_enable");
	int ret;

	fg->term = NEZHA_TERM_RELEASE;
	if (!enable)
		return -ENODEV;
	ret = nezha_fg_set_mode_locked(fg, false);
	if (!ret)
		ret = mca_vote(enable, "term_recharge", false, 0);
	if (!ret)
		fg->term = NEZHA_TERM_IDLE;
	return ret;
}

static int nezha_fg_set_done(void *data, bool done)
{
	struct nezha_fg_psy *fg = data;
	int online, ret = 0;

	guard(mutex)(&fg->lock);
	if (fg->stopping)
		return -ENODEV;
	if (!fg->recharge_rsoc)
		return -EOPNOTSUPP;
	if (!done) {
		if (fg->term != NEZHA_TERM_IDLE)
			ret = nezha_fg_release_term(fg);
	} else {
		if (fg->term == NEZHA_TERM_RELEASE)
			return -EAGAIN;
		ret = platform_class_buckchg_ops_get_online(MAIN_BUCK_CHARGER, &online);
		if (ret || online != 1)
			return ret ? ret : -ENOTCONN;
		fg->term = NEZHA_TERM_APPLY;
		ret = nezha_fg_apply_term(fg);
	}
	if (fg->term != NEZHA_TERM_IDLE)
		mod_delayed_work(system_wq, &fg->recharge_work, msecs_to_jiffies(10000));
	return ret;
}

static void nezha_fg_recharge_work(struct work_struct *work)
{
	struct nezha_fg_psy *fg = container_of(to_delayed_work(work),
					struct nezha_fg_psy, recharge_work);
	bool due = false;
	int online;

	guard(mutex)(&fg->lock);
	if (fg->stopping || fg->term == NEZHA_TERM_IDLE)
		return;
	if (fg->term == NEZHA_TERM_RELEASE) {
		nezha_fg_release_term(fg);
	} else if (!platform_class_buckchg_ops_get_online(MAIN_BUCK_CHARGER, &online)) {
		if (!online)
			nezha_fg_release_term(fg);
		else if (online == 1) {
			if (fg->term == NEZHA_TERM_APPLY)
				nezha_fg_apply_term(fg);
			else if (!nezha_fg_recharge_due(fg, &due) && due)
				nezha_fg_release_term(fg);
		}
	}
	if (fg->term != NEZHA_TERM_IDLE)
		mod_delayed_work(system_wq, &fg->recharge_work, msecs_to_jiffies(10000));
}

static int nezha_fg_plug_event(struct notifier_block *nb, unsigned long event, void *unused)
{
	struct nezha_fg_psy *fg = container_of(nb, struct nezha_fg_psy, plug_nb);

	if (event != MCA_EVENT_USB_DISCONNECT)
		return NOTIFY_DONE;
	guard(mutex)(&fg->lock);
	if (!fg->stopping && fg->term != NEZHA_TERM_IDLE) {
		fg->term = NEZHA_TERM_RELEASE;
		mod_delayed_work(system_wq, &fg->recharge_work, 0);
	}
	return NOTIFY_OK;
}

static int nezha_fg_get_fast(void *data)
{
	struct nezha_fg_psy *fg = data;

	guard(mutex)(&fg->lock);
	if (!fg->pack_watts)
		return -EOPNOTSUPP;
	return fg->mode < NEZHA_FG_OFF ? -ENODATA : fg->mode == NEZHA_FG_ON;
}

static int nezha_fg_auth(void *data, bool *authentic)
{
	struct nezha_fg_psy *fg = data;

	guard(mutex)(&fg->lock);
	if (!fg->pack_watts)
		return -EOPNOTSUPP;
	*authentic = fg->authentic;
	return 0;
}

static int nezha_fg_revoke_locked(struct nezha_fg_psy *fg)
{
	fg->authentic = false;
	fg->digest_valid = false;
	fg->digest_read = false;
	memzero_explicit(fg->digest, sizeof(fg->digest));
	if (fg->mode == NEZHA_FG_ON || fg->mode == NEZHA_FG_UNCERTAIN)
		return nezha_fg_set_mode_locked(fg, false);
	return 0;
}

static int nezha_fg_pack_matches(struct nezha_fg_psy *fg)
{
	int watts, ret = bq27z561_nezha_pack_power(fg->psy, &watts);

	return ret ? ret : watts == fg->pack_watts;
}

static int nezha_fg_get_status(int status, void *value, void *data)
{
	struct nezha_fg_psy *fg = data;
	int *matched = value;
	int ret;

	if (!matched)
		return -EINVAL;
	if (status != STRATEGY_STATUS_TYPE_FG_BATT_MATCH)
		return -EOPNOTSUPP;
	*matched = 0;
	guard(mutex)(&fg->lock);
	if (fg->stopping)
		return -ENODEV;
	if (!fg->authentic)
		return 0;
	ret = nezha_fg_pack_matches(fg);
	if (ret < 0)
		return ret;
	if (!ret)
		return nezha_fg_revoke_locked(fg);
	*matched = 1;
	return 0;
}

static int nezha_fg_set_fast(void *data, bool enable)
{
	struct nezha_fg_psy *fg = data;
	int match, ret;

	guard(mutex)(&fg->lock);
	if (fg->stopping)
		return -ENODEV;
	if (enable && fg->term != NEZHA_TERM_IDLE)
		return -EBUSY;
	if (enable && fg->authentic) {
		match = nezha_fg_pack_matches(fg);
		if (match <= 0) {
			ret = nezha_fg_revoke_locked(fg);
			if (ret)
				return ret;
			return match < 0 ? match : -EKEYREJECTED;
		}
	}
	return nezha_fg_set_mode_locked(fg, enable);
}

static ssize_t verify_digest_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);
	u8 challenge[BQ27Z561_DIGEST_SIZE];
	const size_t chars = 2 * sizeof(challenge);
	int ret;

	guard(mutex)(&fg->lock);
	if (fg->stopping || fg->slave_selected)
		return -ENODEV;
	ret = nezha_fg_revoke_locked(fg);
	/* The OS4 verifier writes strlen(hex) + 1, including the NUL. */
	if (!ret && count != chars && (count != chars + 1 ||
				       (buf[chars] != '\0' && buf[chars] != '\n')))
		ret = -EINVAL;
	if (!ret)
		ret = hex2bin(challenge, buf, sizeof(challenge));
	if (!ret)
		ret = bq27z561_nezha_challenge(fg->psy, challenge, fg->digest);
	memzero_explicit(challenge, sizeof(challenge));
	if (ret)
		return ret;
	fg->digest_valid = true;
	return count;
}

static ssize_t verify_digest_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);

	guard(mutex)(&fg->lock);
	if (fg->stopping || fg->slave_selected)
		return -ENODEV;
	if (!fg->digest_valid)
		return -ENODATA;
	fg->digest_read = true;
	bin2hex(buf, fg->digest, sizeof(fg->digest));
	buf[2 * sizeof(fg->digest)] = '\0';
	return 2 * sizeof(fg->digest) + 1; /* OS4 includes the trailing NUL. */
}

static ssize_t authentic_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);
	unsigned int verdict;
	int ret;

	if (kstrtouint(buf, 10, &verdict) || verdict > 1)
		return -EINVAL;
	mutex_lock(&fg->lock);
	if (fg->stopping || fg->slave_selected) {
		ret = -ENODEV;
	} else if (!verdict) {
		ret = nezha_fg_revoke_locked(fg);
	} else if (!fg->digest_read) {
		ret = -EACCES;
	} else {
		ret = nezha_fg_pack_matches(fg);
		/* A failed read remains retryable. A mismatch consumes the response. */
		if (ret >= 0) {
			fg->authentic = ret;
			fg->digest_read = false;
			fg->digest_valid = false;
			memzero_explicit(fg->digest, sizeof(fg->digest));
			ret = fg->authentic ? 0 : -EKEYREJECTED;
		}
	}
	mutex_unlock(&fg->lock);
	if (ret)
		return ret;
	if (verdict)
		mca_event_block_notify(MCA_EVENT_TYPE_HW_INFO, MCA_EVENT_BATT_AUTH_PASS, NULL);
	return count;
}

static ssize_t authentic_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);

	guard(mutex)(&fg->lock);
	return sysfs_emit(buf, "%u\n", fg->authentic);
}

static ssize_t verify_slave_flag_store(struct device *dev, struct device_attribute *attr,
				       const char *buf, size_t count)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);
	unsigned int index;

	if (kstrtouint(buf, 10, &index) || index > 1)
		return -EINVAL;
	guard(mutex)(&fg->lock);
	fg->slave_selected = index;
	if (index)
		return -ENODEV;
	return count;
}

static ssize_t verify_slave_flag_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);

	guard(mutex)(&fg->lock);
	return sysfs_emit(buf, "%u\n", fg->slave_selected);
}

static ssize_t batt_power_match_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct nezha_fg_psy *fg = dev_get_drvdata(dev);
	int match;

	guard(mutex)(&fg->lock);
	match = nezha_fg_pack_matches(fg);
	return match < 0 ? match : sysfs_emit(buf, "%d\n", match);
}

static DEVICE_ATTR(verify_digest, 0664, verify_digest_show, verify_digest_store);
static DEVICE_ATTR(authentic, 0664, authentic_show, authentic_store);
static DEVICE_ATTR(verify_slave_flag, 0664, verify_slave_flag_show, verify_slave_flag_store);
static DEVICE_ATTR_RO(batt_power_match);

static struct attribute *nezha_fg_attrs[] = {
	&dev_attr_verify_digest.attr, &dev_attr_authentic.attr, &dev_attr_verify_slave_flag.attr,
	&dev_attr_batt_power_match.attr, NULL,
};
static const struct attribute_group nezha_fg_group = { .attrs = nezha_fg_attrs };

static void nezha_fg_remove_group(void *data)
{
	mca_sysfs_remove_link_group("fuelgauge", "strategy_fg", data, &nezha_fg_group);
}

static struct strategy_fg_class_ops nezha_fg_ops = {
	.strategy_fg_is_init_ok = nezha_fg_ready,
	.strategy_fg_is_chip_ok = nezha_fg_chip_ok,
	.strategy_fg_get_rsoc = nezha_fg_soc,
	.strategy_fg_get_soc = nezha_fg_get_soc,
	.strategy_fg_get_temp = nezha_fg_temp,
	.strategy_fg_get_thermal_temperature = nezha_fg_temp,
	.strategy_fg_get_current = nezha_fg_current,
	.strategy_fg_get_voltage = nezha_fg_voltage,
	.strategy_fg_get_cycle = nezha_fg_cycle,
	.strategy_fg_get_charging_done = nezha_fg_done,
	.strategy_fg_set_charging_done = nezha_fg_set_done,
	.strategy_fg_get_dc = nezha_fg_dc,
	.strategy_fg_get_rm = nezha_fg_rm,
	.strategy_fg_get_fcc = nezha_fg_fcc,
	.strategy_fg_get_health = nezha_fg_health,
	.strategy_fg_set_fastcharge = nezha_fg_set_fast,
	.strategy_fg_get_fastcharge = nezha_fg_get_fast,
	.strategy_fg_get_authentic = nezha_fg_auth,
};

static int nezha_fg_cell(void *data, const char **name)
{
	struct nezha_fg_psy *fg = data;
	union power_supply_propval value;
	int ret;

	if (!name)
		return -EINVAL;
	*name = NULL;
	ret = power_supply_get_property(fg->psy, POWER_SUPPLY_PROP_MANUFACTURER, &value);
	if (ret)
		return ret;
	/* The 407 board has charging tables for these two DeviceChemistry IDs. */
	if (!value.strval || (strcmp(value.strval, "atl") && strcmp(value.strval, "lwn")))
		return -ENODATA;
	*name = value.strval;
	return 0;
}

static int nezha_fg_ic_error(void *data, bool *error)
{
	int health, ret;

	if (!error)
		return -EINVAL;
	*error = true;
	/* Voltage comes from a fresh BQ transaction. Health also checks the gauge flags. */
	ret = nezha_fg_chip_ok(data);
	if (ret <= 0)
		return ret;
	ret = nezha_fg_health(data, &health);
	if (!ret)
		*error = health != POWER_SUPPLY_HEALTH_GOOD;
	return ret;
}

static struct fuelguage_ic_ops nezha_fg_ic_ops = {
	.fg_ic_get_batt_cell_info = nezha_fg_cell,
	.fg_ic_get_temp = nezha_fg_temp,
	.fg_ic_get_volt = nezha_fg_voltage,
	.fg_ic_get_curr = nezha_fg_current,
	.fg_ic_get_cyclecount = nezha_fg_cycle,
	.fg_ic_get_error_state = nezha_fg_ic_error,
};

static void nezha_fg_unregister_ic(void *data)
{
	platform_fg_ic_ops_unregister(FG_IC_MASTER, data, &nezha_fg_ic_ops);
}

static void nezha_fg_unregister(void *data)
{
	strategy_class_fg_ops_unregister(data);
}

static void nezha_fg_unregister_status(void *data)
{
	mca_strategy_ops_unregister(STRATEGY_FUNC_TYPE_FG, data);
}

static void nezha_fg_term_cleanup(void *data)
{
	struct nezha_fg_psy *fg = data;
	int ret = 0;

	mca_event_block_notify_unregister(MCA_EVENT_TYPE_CHARGER_CONNECT, &fg->plug_nb);
	mutex_lock(&fg->lock);
	fg->stopping = true;
	if (fg->term != NEZHA_TERM_IDLE)
		ret = nezha_fg_release_term(fg);
	mutex_unlock(&fg->lock);
	cancel_delayed_work_sync(&fg->recharge_work);
	if (ret)
		dev_err(fg->psy->dev.parent, "could not release wired termination vote: %d\n", ret);
}

static void nezha_fg_stop(struct platform_device *pdev)
{
	struct nezha_fg_psy *fg = platform_get_drvdata(pdev);
	int ret;

	guard(mutex)(&fg->lock);
	fg->stopping = true;
	if (fg->term != NEZHA_TERM_IDLE) {
		ret = nezha_fg_release_term(fg);
		if (ret)
			dev_err(&pdev->dev, "wired termination shutdown: %d\n", ret);
	}
	ret = nezha_fg_revoke_locked(fg);
	if (ret)
		dev_err(&pdev->dev, "could not disable gauge fast mode: %d\n", ret);
}

static int nezha_fg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nezha_fg_psy *fg;
	struct mca_votable *enable;
	int ret;

	fg = devm_kzalloc(dev, sizeof(*fg), GFP_KERNEL);
	if (!fg)
		return -ENOMEM;
	fg->psy = devm_power_supply_get_by_phandle(dev, "power-supplies");
	if (IS_ERR(fg->psy))
		return dev_err_probe(dev, PTR_ERR(fg->psy), "battery supplier unavailable\n");
	if (!fg->psy)
		return dev_err_probe(dev, -EPROBE_DEFER, "waiting for battery supplier\n");
	mutex_init(&fg->lock);
	INIT_DELAYED_WORK(&fg->recharge_work, nezha_fg_recharge_work);
	platform_set_drvdata(pdev, fg);
	if (device_property_present(dev, "adapt_power")) {
		ret = device_property_read_u32(dev, "adapt_power", &fg->pack_watts);
		if (ret || !fg->pack_watts)
			return -EINVAL;
		if (!device_link_add(dev, fg->psy->dev.parent, DL_FLAG_AUTOREMOVE_CONSUMER))
			return -ENOMEM;
	}
	if (device_property_present(dev, "report-full-rsoc")) {
		ret = device_property_read_u32(dev, "report-full-rsoc", &fg->recharge_rsoc);
		if (ret || !fg->pack_watts || !fg->recharge_rsoc || fg->recharge_rsoc > 10000)
			return -EINVAL;
		fg->plug_nb.notifier_call = nezha_fg_plug_event;
		ret = mca_event_block_notify_register(MCA_EVENT_TYPE_CHARGER_CONNECT, &fg->plug_nb);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(dev, nezha_fg_term_cleanup, fg);
		if (ret)
			return ret;
		/* An unsuccessful remove may have left our disable vote in force. */
		enable = mca_find_votable("chg_enable");
		if (enable && mca_is_client_vote_enabled(enable, "term_recharge")) {
			guard(mutex)(&fg->lock);
			fg->term = NEZHA_TERM_APPLY;
			mod_delayed_work(system_wq, &fg->recharge_work, 0);
		}
	}
	/* Publish the master IC before a consumer can see the strategy as ready. */
	if (fg->pack_watts) {
		ret = platform_fg_ic_ops_register_v2(FG_IC_MASTER, fg, &nezha_fg_ic_ops,
						     sizeof(nezha_fg_ic_ops));
		if (ret)
			return dev_err_probe(dev, ret, "cannot register master fuel gauge IC\n");
		ret = devm_add_action_or_reset(dev, nezha_fg_unregister_ic, fg);
		if (ret)
			return ret;
	}
	ret = strategy_class_fg_ops_register(fg, &nezha_fg_ops);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register fuel gauge bridge\n");
	/* LIFO: drain callbacks before power_supply_put and freeing fg. */
	ret = devm_add_action_or_reset(dev, nezha_fg_unregister, fg);
	if (ret || !fg->pack_watts)
		return ret;
	ret = mca_strategy_ops_register(STRATEGY_FUNC_TYPE_FG, NULL,
					nezha_fg_get_status, NULL, fg);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register fuel gauge status\n");
	ret = devm_add_action_or_reset(dev, nezha_fg_unregister_status, fg);
	if (ret)
		return ret;
	ret = mca_sysfs_create_link_group("fuelgauge", "strategy_fg", dev, &nezha_fg_group);
	if (ret)
		return ret;
	return devm_add_action_or_reset(dev, nezha_fg_remove_group, dev);
}

static const struct of_device_id nezha_fg_match[] = {
	{ .compatible = "xiaomi,nezha-fg-psy" },
	{ }
};
MODULE_DEVICE_TABLE(of, nezha_fg_match);

static struct platform_driver nezha_fg_driver = {
	.probe = nezha_fg_probe,
	.remove = nezha_fg_stop,
	.shutdown = nezha_fg_stop,
	.driver = {
		.name = "mca_nezha_fg_psy",
		.of_match_table = nezha_fg_match,
	},
};
module_platform_driver(nezha_fg_driver);
MODULE_DESCRIPTION("Nezha MCA pack verification and battery telemetry");
MODULE_LICENSE("GPL");
