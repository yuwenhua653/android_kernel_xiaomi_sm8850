// SPDX-License-Identifier: GPL-2.0-only
/* Synthetic adapter for a QEMU-only test initrd. Not in the device module image. */
#include <linux/i2c.h>
#include <linux/of.h>
#include <linux/soc/qcom/qmi.h>
static struct qmi_handle test_qmi;
#include <linux/module.h>
#include <linux/unaligned.h>
#include <linux/power_supply.h>
#include <linux/delay.h>

static atomic_t bad = ATOMIC_INIT(0);
static int mode;
static u32 caps(struct i2c_adapter *a)
{
	return I2C_FUNC_I2C | I2C_FUNC_SMBUS_EMUL;
}

static int xfer(struct i2c_adapter *a, struct i2c_msg *m, int n)
{
	u8 *b;
	int test = READ_ONCE(mode);

	if (n != 2 || m[0].addr != 0x55 || m[1].addr != 0x55 ||
	    (m[0].flags & ~I2C_M_DMA_SAFE) ||
	    (m[1].flags & ~I2C_M_DMA_SAFE) != I2C_M_RD ||
	    m[0].len != 1 || !((m[0].buf[0] == 0x06 && m[1].len == 16) ||
			       (m[0].buf[0] == 0x2a && m[1].len == 6))) {
		atomic_inc(&bad);
		return -EINVAL;
	}
	if (test == 2)
		return -EIO;
	b = m[1].buf;
	memset(b, 0, m[1].len);
	if (!test)
		return 2;
	if (*m[0].buf == 0x06) {
		put_unaligned_le16(test == 3 ? 2700 : 3005, b);
		put_unaligned_le16(3921, b + 2);
		put_unaligned_le16((u16)(test == 3 ? 541 : -672), b + 6);
		put_unaligned_le16(4600, b + 10);
		put_unaligned_le16(7500, b + 12);
	} else {
		put_unaligned_le16(62, b + 2);
	}
	return 2;
}

static const struct i2c_algorithm algo = { .xfer = xfer, .functionality = caps };
static struct i2c_adapter ad = {
	.owner = THIS_MODULE, .algo = &algo, .name = "v28-test-only",
};

static bool prop(struct power_supply *p, enum power_supply_property key, int expected)
{
	union power_supply_propval val = {};
	int rc = power_supply_get_property(p, key, &val);

	if (!rc && val.intval == expected)
		return true;
	pr_err("MOCK prop %u expected %d received %d rc %d\n",
	       key, expected, val.intval, rc);
	return false;
}

static int __init start_test(void)
{
	const struct i2c_board_info info = { I2C_BOARD_INFO("myron-bq27z561", 0x55) };
	struct i2c_client *c;
	struct power_supply *p;
	union power_supply_propval v;
	int rc;
	rc = qmi_handle_init(&test_qmi, 512, NULL, NULL);
	if (rc)
		return rc;
	rc = qmi_add_lookup(&test_qmi, 43, 1, 0x14);
	qmi_handle_release(&test_qmi);
	if (rc)
		return rc;
	pr_info("MYRON29_QMI_HANDLE_LOOKUP_OK\n");
	rc = i2c_add_adapter(&ad);

	if (rc)
		return rc;
	c = i2c_new_client_device(&ad, &info);
	rc = -EINVAL;
	if (IS_ERR(c))
		goto del;
	msleep(200);
	p = power_supply_get_by_name("battery");
	if (!p)
		goto unreg;
	if (!p->dev.parent || !of_device_is_compatible(p->dev.parent->of_node,
					"mca,business_battery"))
		goto fail;
	pr_info("MYRON29_MCA_PARENT_OK\n");
	if (!prop(p, POWER_SUPPLY_PROP_PRESENT, 0) ||
	    power_supply_get_property(p, POWER_SUPPLY_PROP_CAPACITY, &v) != -ENODATA)
		goto fail;
	WRITE_ONCE(mode, 1);
	msleep(2500);
	if (!prop(p, POWER_SUPPLY_PROP_PRESENT, 1) ||
	    !prop(p, POWER_SUPPLY_PROP_CAPACITY, 62) ||
	    !prop(p, POWER_SUPPLY_PROP_VOLTAGE_NOW, 3921000) ||
	    !prop(p, POWER_SUPPLY_PROP_CURRENT_NOW, -672000) ||
	    !prop(p, POWER_SUPPLY_PROP_TEMP, 275) ||
	    !prop(p, POWER_SUPPLY_PROP_CHARGE_FULL, 7500000) ||
	    !prop(p, POWER_SUPPLY_PROP_CHARGE_COUNTER, 4600000) ||
	    !prop(p, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_STATUS_DISCHARGING))
		goto fail;
	WRITE_ONCE(mode, 2);
	msleep(10000);
	if (!prop(p, POWER_SUPPLY_PROP_PRESENT, 0) ||
	    !prop(p, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_STATUS_UNKNOWN) ||
	    power_supply_get_property(p, POWER_SUPPLY_PROP_TEMP, &v) != -ENODATA)
		goto fail;
	WRITE_ONCE(mode, 3);
	msleep(2400);
	if (!prop(p, POWER_SUPPLY_PROP_PRESENT, 1) ||
	    !prop(p, POWER_SUPPLY_PROP_CURRENT_NOW, 541000) ||
	    !prop(p, POWER_SUPPLY_PROP_TEMP, -30) ||
	    !prop(p, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_STATUS_CHARGING) ||
	    atomic_read(&bad))
		goto fail;
	rc = 0;
	pr_info("MYRON29_MOCK_GAUGE_OK zero, signed discharge, I/O loss, recovery, negative temp, charge, read whitelist\n");
fail:
	power_supply_put(p);
unreg:
	i2c_unregister_device(c);
del:
	i2c_del_adapter(&ad);
	return rc;
}
module_init(start_test);
MODULE_DESCRIPTION("BQ27Z561 QEMU fixture");
MODULE_LICENSE("GPL");
