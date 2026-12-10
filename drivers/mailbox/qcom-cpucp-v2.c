// SPDX-License-Identifier: GPL-2.0-only
/*
 * CPUCP v2 mailbox for the downstream named tx/rx binding.
 * Register layout and doorbell ABI from drivers/soc/qcom/qcom_cpucp.c:
 * Copyright (c) 2020-2021, The Linux Foundation. All rights reserved.
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 *
 * PDP instances share RX registers/IRQ but own disjoint RX channel masks.
 */
#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/mailbox_controller.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define CPUCP_V2_CHANNELS 8
#define CPUCP_V2_DATA(i) (0x100 + 8 * (i))
#define CPUCP_V2_SEND(i) (0x104 + 8 * (i))
#define CPUCP_V2_MAP 0x4000
#define CPUCP_V2_STATUS 0x4400
#define CPUCP_V2_CLEAR 0x4800
#define CPUCP_V2_ENABLE 0x4c00
#define CPUCP_V2_MASK GENMASK(CPUCP_V2_CHANNELS - 1, 0)

struct cpucp_v2_channel {
	spinlock_t lock;
	bool started;
};

struct cpucp_v2 {
	struct mbox_controller mbox;
	struct mbox_chan chans[CPUCP_V2_CHANNELS];
	struct cpucp_v2_channel state[CPUCP_V2_CHANNELS];
	void __iomem *tx;
	void __iomem *rx;
	u32 rx_mask;
};

/* Protect shared RX enable/map RMWs across PDP platform devices. */
static DEFINE_SPINLOCK(cpucp_v2_rx_lock);

static void cpucp_v2_update(struct cpucp_v2 *cp, u32 reg, u64 mask, bool set)
{
	unsigned long flags;
	u64 value;

	spin_lock_irqsave(&cpucp_v2_rx_lock, flags);
	value = readq(cp->rx + reg);
	value = set ? value | mask : value & ~mask;
	writeq(value, cp->rx + reg);
	spin_unlock_irqrestore(&cpucp_v2_rx_lock, flags);
}

static irqreturn_t cpucp_v2_irq(int irq, void *data)
{
	struct cpucp_v2 *cp = data;
	u64 status = readq(cp->rx + CPUCP_V2_STATUS) & cp->rx_mask;
	unsigned long flags;
	unsigned int i;

	if (!status)
		return IRQ_NONE;
	for (i = 0; i < CPUCP_V2_CHANNELS; i++) {
		u64 value;

		if (!(status & BIT_ULL(i)))
			continue;
		value = readq(cp->rx + CPUCP_V2_DATA(i));
		/* Never clear another PDP instance's pending channel. */
		writeq(BIT_ULL(i), cp->rx + CPUCP_V2_CLEAR);
		/* Complete the acknowledgement before handing the data to the client. */
		mb();
		spin_lock_irqsave(&cp->state[i].lock, flags);
		if (cp->state[i].started)
			mbox_chan_received_data(&cp->chans[i], &value);
		spin_unlock_irqrestore(&cp->state[i].lock, flags);
	}
	return IRQ_HANDLED;
}

static int cpucp_v2_startup(struct mbox_chan *chan)
{
	struct cpucp_v2 *cp = container_of(chan->mbox, struct cpucp_v2, mbox);
	unsigned int i = chan - cp->chans;
	unsigned long flags;

	spin_lock_irqsave(&cp->state[i].lock, flags);
	cp->state[i].started = true;
	spin_unlock_irqrestore(&cp->state[i].lock, flags);
	if (cp->rx_mask & BIT(i))
		cpucp_v2_update(cp, CPUCP_V2_ENABLE, BIT_ULL(i), true);
	return 0;
}

static void cpucp_v2_shutdown(struct mbox_chan *chan)
{
	struct cpucp_v2 *cp = container_of(chan->mbox, struct cpucp_v2, mbox);
	unsigned int i = chan - cp->chans;
	unsigned long flags;

	if (cp->rx_mask & BIT(i))
		cpucp_v2_update(cp, CPUCP_V2_ENABLE, BIT_ULL(i), false);
	/* Drain any in-progress RX callback before mailbox core clears cl. */
	spin_lock_irqsave(&cp->state[i].lock, flags);
	cp->state[i].started = false;
	spin_unlock_irqrestore(&cp->state[i].lock, flags);
}

static int cpucp_v2_send(struct mbox_chan *chan, void *data)
{
	struct cpucp_v2 *cp = container_of(chan->mbox, struct cpucp_v2, mbox);
	unsigned int i = chan - cp->chans;

	/* Preserve the native mailbox ABI: caller's first word is a doorbell,
	 * not a packed SCMI header. The SCMI message lives in shared memory.
	 * Native NULL notification acknowledgements do not ring this mailbox.
	 */
	if (data)
		writel(*(u32 *)data, cp->tx + CPUCP_V2_SEND(i));
	return 0;
}

static const struct mbox_chan_ops cpucp_v2_ops = {
	.startup = cpucp_v2_startup,
	.shutdown = cpucp_v2_shutdown,
	.send_data = cpucp_v2_send,
};

static int cpucp_v2_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct cpucp_v2 *cp;
	struct resource *tx, *rx;
	unsigned long flags = IRQF_NO_SUSPEND;
	u32 mask = CPUCP_V2_MASK;
	int irq, ret, i;

	tx = platform_get_resource_byname(pdev, IORESOURCE_MEM, "tx");
	rx = platform_get_resource_byname(pdev, IORESOURCE_MEM, "rx");
	if (!tx || !rx || resource_size(tx) < CPUCP_V2_SEND(7) + sizeof(u32) ||
	    resource_size(rx) < CPUCP_V2_ENABLE + sizeof(u64))
		return -EINVAL;
	if (of_property_present(dev->of_node, "qcom,rx-chans")) {
		ret = of_property_read_u32(dev->of_node, "qcom,rx-chans", &mask);
		if (ret)
			return ret;
		if (!mask || (mask & ~CPUCP_V2_MASK))
			return -EINVAL;
		flags |= IRQF_SHARED;
	}
	cp = devm_kzalloc(dev, sizeof(*cp), GFP_KERNEL);
	if (!cp)
		return -ENOMEM;
	cp->rx_mask = mask;
	/* RX is intentionally shared; do not exclusively request its range. */
	cp->tx = devm_ioremap(dev, tx->start, resource_size(tx));
	cp->rx = devm_ioremap(dev, rx->start, resource_size(rx));
	if (!cp->tx || !cp->rx)
		return -ENOMEM;
	for (i = 0; i < CPUCP_V2_CHANNELS; i++)
		spin_lock_init(&cp->state[i].lock);
	cp->mbox.dev = dev;
	cp->mbox.chans = cp->chans;
	cp->mbox.num_chans = CPUCP_V2_CHANNELS;
	cp->mbox.ops = &cpucp_v2_ops;
	/* SCMI acknowledges completion itself; no polling timer is needed. */
	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;
	ret = devm_request_irq(dev, irq, cpucp_v2_irq, flags, dev_name(dev), cp);
	if (ret)
		return dev_err_probe(dev, ret, "CPUCP v2 IRQ unavailable\n");
	cpucp_v2_update(cp, CPUCP_V2_MAP, mask, true);
	ret = devm_mbox_controller_register(dev, &cp->mbox);
	if (ret)
		return dev_err_probe(dev, ret, "CPUCP v2 mailbox unavailable\n");
	dev_info(dev, "CPUCP v2 mailbox ready, rx-mask=%#x\n", mask);
	return 0;
}

static const struct of_device_id cpucp_v2_match[] = {
	{ .compatible = "qcom,cpucp-v2" },
	{ }
};
MODULE_DEVICE_TABLE(of, cpucp_v2_match);

static struct platform_driver cpucp_v2_driver = {
	.probe = cpucp_v2_probe,
	.driver = {
		.name = "qcom-cpucp-v2",
		.of_match_table = cpucp_v2_match,
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(cpucp_v2_driver);
MODULE_DESCRIPTION("Qualcomm CPUCP v2 mailbox with shared RX channel isolation");
MODULE_LICENSE("GPL");
