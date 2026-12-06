// SPDX-License-Identifier: GPL-2.0-only
/* ARM64 QEMU fixture. No contact generation or control interface in phone image. */
#include <linux/gpio/driver.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/spi/spi.h>
#include <linux/sysfs.h>

static int reset, tic = 1;
static unsigned int phase, virq;

static int reset_set(struct gpio_chip *gc, unsigned int n, int v)
{
	reset = v;
	return 0;
}
static int reset_get(struct gpio_chip *gc, unsigned int n)
{
	return reset;
}
static struct gpio_chip gpio = {
	.label = "mock-ft-reset",
	.base = -1,
	.ngpio = 1,
	.owner = THIS_MODULE,
	.direction_output = reset_set,
	.get = reset_get,
	.set = reset_set,
};

static void irq_noop(struct irq_data *d) { }
static int irq_level(struct irq_data *d, unsigned int type)
{
	return type == IRQ_TYPE_LEVEL_LOW ? 0 : -EINVAL;
}
static struct irq_chip chip = {
	.name = "mock-ft-irq",
	.irq_mask = irq_noop,
	.irq_unmask = irq_noop,
	.irq_set_type = irq_level,
};
static int map(struct irq_domain *d, unsigned int v, irq_hw_number_t h)
{
	irq_set_chip_and_handler(v, &chip, handle_level_irq);
	virq = v;
	return 0;
}
static const struct irq_domain_ops irq_ops = {
	.map = map, .xlate = irq_domain_xlate_twocell,
};

static u16 checksum(const u8 *p, int len)
{
	u16 crc = 0xffff;
	int i;

	while (len-- > 0) {
		u8 v = *p++;

		for (i = 0; i < 8; i++) {
			bool bit = (v ^ crc) & 1;
			v >>= 1;
			crc >>= 1;
			if (bit)
				crc ^= 0x8408;
		}
	}
	return crc;
}
static void point(u8 *p, int id, int state, int x, int y)
{
	/* Pixel-aligned coordinates; product driver exports hundredths. */
	p[0] = state << 6 | (x >> 8);
	p[1] = x & 255;
	p[2] = id << 4 | (y >> 8);
	p[3] = y & 255;
	p[5] = 12;
	p[6] = 8;
}
static int transfer(struct spi_controller *ctlr, struct spi_device *dev,
		    struct spi_transfer *x)
{
	const u8 *t = x->tx_buf;
	u8 *r = x->rx_buf, *b;
	int len;
	u16 crc;
	u32 step = READ_ONCE(phase);

	if (!reset || !t || !r || x->len < 8 || t[4] || t[5] || t[6] ||
	    x->speed_hz != 9600000 || x->bits_per_word != 8 || dev->mode)
		return -EINVAL;
	memset(r, 0, x->len);
	len = t[2] * 256 + t[3];
	if (!t[1]) {
		/* Refuse any other write. */
		if (t[0] != 0x9e || len != 1 || x->len != 8 || t[7])
			return -EPERM;
		tic = 0;
		return 0;
	}
	if (t[1] != 0xa0 || x->len != len + 9)
		return -EINVAL;
	b = &r[7];
	if (len == 1) {
		switch (t[0]) {
		case 0xa3: *b = 0x36; break;
		case 0x9f: *b = 0x83; break;
		case 0x9e: *b = tic; break;
		default: return -EINVAL;
		}
	} else if (t[0] == 0x01 && len == 3120 && !tic) {
		b[1] = 0x21;
		switch (step) {
		case 1: point(b+4,0,0,600,2300); break;
		case 2: point(b+4,0,2,600,450); break;
		case 3:
			b[1] = 0x22;
			point(b+4,0,2,600,450); point(b+12,1,0,100,120);
			break;
		case 4:
			b[1] = 0x22;
			point(b+4,0,1,600,450); point(b+12,1,1,100,120);
			break;
		case 5: point(b+4,0,0,900,2240); break;
		case 6: point(b+4,0,0,1199,2607); break;
		case 7: point(b+4,0,1,1199,2607); break;
		case 8: b[1] = 0x00; break; /* IRQ, CRC valid, no v2 contacts */
		default: return -EINVAL;
		}
	} else {
		return -EINVAL;
	}
	crc = checksum(b,len);
	if (len == 3120 && step == 5)
		crc ^= 1;
	b[len] = crc & 255;
	b[len+1] = crc >> 8;
	return 0;
}

static ssize_t send_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t n)
{
	unsigned int step;
	int ret;

	if (kstrtouint(buf, 10, &step) || step < 1 || step > 8 || !virq)
		return -EINVAL;
	WRITE_ONCE(phase, step);
	/* Step 6 is sampled by the recovery worker with IRQ masked. */
	if (step != 6) {
		ret = generic_handle_irq_safe(virq);
		if (ret)
			return ret;
		synchronize_irq(virq);
	}
	return n;
}
static DEVICE_ATTR_WO(send);

static int probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct spi_controller *ctlr;
	int ret;

	if (!of_machine_is_compatible("linux,dummy-virt"))
		return -ENODEV;
	gpio.parent = dev;
	ret = devm_gpiochip_add_data(dev,&gpio,NULL);
	if (ret)
		return ret;
	if (!irq_domain_create_linear(dev_fwnode(dev),2,&irq_ops,NULL))
		return -ENOMEM;
	ctlr = devm_spi_alloc_host(dev, 0);
	if (!ctlr)
		return -ENOMEM;
	ctlr->bus_num = 90;
	ctlr->num_chipselect = 1;
	ctlr->bits_per_word_mask = SPI_BPW_MASK(8);
	ctlr->max_speed_hz = 15000000;
	ctlr->transfer_one = transfer;
	ctlr->dev.of_node = dev->of_node;
	ret = devm_spi_register_controller(dev,ctlr);
	if (ret)
		return ret;
	return device_create_file(dev,&dev_attr_send);
}
static const struct of_device_id match[] = {
	{ .compatible = "test,myron-virt-ft" }, {}
};
static struct platform_driver drv = {
	.probe = probe,
	.driver = { .name="virt-ft", .of_match_table=match },
};
module_platform_driver(drv);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ARM64 guest-only simulated FT3683");
