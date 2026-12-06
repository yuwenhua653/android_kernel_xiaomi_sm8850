// SPDX-License-Identifier: GPL-2.0-only
/*
 * Canoe SOCCP is already owned and started by the boot loader. Attach
 * its GLINK edge only after an SMP2P reply. Do not load, reset or stop it.
 */
#include <linux/completion.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/soc/qcom/smem_state.h>
#include <linux/workqueue.h>
#include "qcom_common.h"

struct soccp {
	struct rproc *rp;
	struct qcom_rproc_glink glink;
	struct qcom_rproc_ssr ssr;
	struct qcom_smem_state *out;
	unsigned int bit, attempts;
	struct completion pong;
	struct delayed_work attach;
};

static irqreturn_t soccp_pong(int irq, void *arg)
{
	struct soccp *cp = arg;

	complete(&cp->pong);
	return IRQ_HANDLED;
}

static int soccp_attach(struct rproc *rp)
{
	struct soccp *cp = rp->priv;
	u32 bit = BIT(cp->bit);
	int rc;
	bool replied;

	reinit_completion(&cp->pong);
	rc = qcom_smem_state_update_bits(cp->out, bit, bit);
	if (rc)
		return rc;
	replied = wait_for_completion_timeout(&cp->pong, msecs_to_jiffies(1200));
	rc = qcom_smem_state_update_bits(cp->out, bit, 0);
	if (rc)
		return rc;
	return replied ? 0 : -ETIMEDOUT;
}

static int soccp_leave_running(struct rproc *rp)
{
	return 0;
}

static const struct rproc_ops soccp_ops = {
	.attach = soccp_attach,
	.detach = soccp_leave_running,
	/* The core also calls stop() when GLINK registration fails. */
	.stop = soccp_leave_running,
};

static void soccp_work(struct work_struct *work)
{
	struct soccp *cp = container_of(to_delayed_work(work), struct soccp, attach);
	int rc = rproc_boot(cp->rp);

	dev_info(cp->rp->dev.parent, "MYRON28 soccp attach #%u rc=%d\n",
		 ++cp->attempts, rc);
	if (rc && cp->attempts < 3)
		queue_delayed_work(system_freezable_wq, &cp->attach, 5 * HZ);
}

static int soccp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct soccp *cp;
	struct rproc *rp;
	int irq, rc;

	rp = devm_rproc_alloc(dev, "soccp", &soccp_ops, "soccp.mbn", sizeof(*cp));
	if (!rp)
		return -ENOMEM;
	cp = rp->priv;
	cp->rp = rp;
	rp->state = RPROC_DETACHED;
	rp->sysfs_read_only = true;
	rp->auto_boot = false;
	init_completion(&cp->pong);
	cp->out = devm_qcom_smem_state_get(dev, "ping", &cp->bit);
	if (IS_ERR(cp->out))
		return dev_err_probe(dev, PTR_ERR(cp->out), "MYRON28 SMP2P ping\n");
	if (cp->bit != 8)
		return -EINVAL;
	irq = platform_get_irq_byname(pdev, "pong");
	if (irq < 0)
		return irq;
	rc = devm_request_threaded_irq(dev, irq, NULL, soccp_pong,
				       IRQF_ONESHOT | IRQF_TRIGGER_RISING, "soccp pong", cp);
	if (rc)
		return rc;
	qcom_add_glink_subdev(rp, &cp->glink, "soccp");
	if (!cp->glink.node)
		return -ENODEV;
	qcom_add_ssr_subdev(rp, &cp->ssr, "soccp");
	if (!cp->ssr.info) {
		qcom_remove_glink_subdev(rp, &cp->glink);
		return -ENOMEM;
	}
	rc = rproc_add(rp);
	if (rc) {
		qcom_remove_ssr_subdev(rp, &cp->ssr);
		qcom_remove_glink_subdev(rp, &cp->glink);
		return rc;
	}
	platform_set_drvdata(pdev, cp);
	INIT_DELAYED_WORK(&cp->attach, soccp_work);
	queue_delayed_work(system_freezable_wq, &cp->attach, HZ);
	return 0;
}

static void soccp_remove(struct platform_device *pdev)
{
	struct soccp *cp = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&cp->attach);
	if (cp->rp->state == RPROC_ATTACHED)
		rproc_detach(cp->rp);
	rproc_del(cp->rp);
	qcom_remove_ssr_subdev(cp->rp, &cp->ssr);
	qcom_remove_glink_subdev(cp->rp, &cp->glink);
}

static const struct of_device_id soccp_match[] = {
	{ .compatible = "qcom,canoe-soccp-pas" },
	{}
};
MODULE_DEVICE_TABLE(of, soccp_match);

static struct platform_driver soccp_driver = {
	.driver.name = "qcom_canoe_soccp",
	.driver.of_match_table = soccp_match,
	.probe = soccp_probe,
	.remove = soccp_remove,
};
module_platform_driver(soccp_driver);
MODULE_DESCRIPTION("Attach to bootloader-started Canoe SOCCP");
MODULE_VERSION("myron-v28");
MODULE_LICENSE("GPL");
