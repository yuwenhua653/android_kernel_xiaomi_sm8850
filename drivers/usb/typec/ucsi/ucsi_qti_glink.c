// SPDX-License-Identifier: GPL-2.0-only
/*
 * Qualcomm vendor UCSI service transport, for the SOCCP PMIC GLINK node.
 * Message layout based on the downstream Qualcomm 2019-2025 UCSI driver.
 * UCSI policy and Type-C registration use the Linux 6.18 common core.
 */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/soc/qcom/qti_pmic_glink.h>
#include "ucsi.h"
#include "ucsi_qti_frame.h"

struct qti_ucsi {
	struct device *dev;
	struct pmic_glink_client *client;
	struct ucsi *ucsi;
	struct mutex io_lock;
	struct mutex notify_lock;
	spinlock_t lock;
	struct work_struct link_work;
	struct completion reply;
	u32 pending;
	int result;
	bool up;
	bool ready;
	bool stopping;
	bool timed_out;
	u32 generation;
	u32 registered_generation;
	size_t payload_size;
	u8 data[QTI_UCSI_V2_SIZE];
};

/* Requests are serialized: the remote UCSI protocol has no sequence field. */
static int qti_ucsi_exchange(struct qti_ucsi *q, void *request, size_t len,
			     u32 opcode)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&q->lock, flags);
	if (!q->up || q->stopping || q->timed_out) {
		spin_unlock_irqrestore(&q->lock, flags);
		return -ENOTCONN;
	}
	reinit_completion(&q->reply);
	q->pending = opcode;
	q->result = -ETIMEDOUT;
	spin_unlock_irqrestore(&q->lock, flags);

	ret = pmic_glink_write(q->client, request, len);
	if (!ret && !wait_for_completion_timeout(&q->reply, 5 * HZ))
		ret = -ETIMEDOUT;

	spin_lock_irqsave(&q->lock, flags);
	if (q->pending && ret == -ETIMEDOUT)
		q->timed_out = true;
	if (!ret)
		ret = q->result;
	q->pending = 0;
	spin_unlock_irqrestore(&q->lock, flags);
	/* Do not let a late response to a timed-out request complete another. */
	return ret;
}

static int qti_ucsi_read(struct ucsi *ucsi, unsigned int offset, void *val, size_t len)
{
	struct qti_ucsi *q = ucsi_get_drvdata(ucsi);
	struct pmic_glink_hdr req = { QTI_UCSI_OWNER, 1, QTI_UCSI_READ };
	unsigned long flags;
	int ret;

	mutex_lock(&q->io_lock);
	ret = qti_ucsi_exchange(q, &req, sizeof(req), QTI_UCSI_READ);
	if (!ret) {
		spin_lock_irqsave(&q->lock, flags);
		if (!q->up || offset > q->payload_size || len > q->payload_size - offset)
			ret = -ENODATA;
		else
			memcpy(val, q->data + offset, len);
		spin_unlock_irqrestore(&q->lock, flags);
	}
	mutex_unlock(&q->io_lock);
	return ret;
}

static int qti_ucsi_read_version(struct ucsi *ucsi, u16 *version)
{
	return qti_ucsi_read(ucsi, UCSI_VERSION, version, sizeof(*version));
}

static int qti_ucsi_read_cci(struct ucsi *ucsi, u32 *cci)
{
	return qti_ucsi_read(ucsi, UCSI_CCI, cci, sizeof(*cci));
}

static int qti_ucsi_read_message_in(struct ucsi *ucsi, void *val, size_t len)
{
	return qti_ucsi_read(ucsi, UCSI_MESSAGE_IN, val, len);
}

static int qti_ucsi_async_control(struct ucsi *ucsi, u64 command)
{
	struct qti_ucsi *q = ucsi_get_drvdata(ucsi);
	struct {
		struct pmic_glink_hdr hdr;
		u8 buf[QTI_UCSI_V2_SIZE];
		u32 reserved;
	} req = { .hdr = { QTI_UCSI_OWNER, 1, QTI_UCSI_WRITE } };
	size_t size;
	int ret;

	mutex_lock(&q->io_lock);
	size = READ_ONCE(q->payload_size);
	if (!size) {
		ret = -ENOTCONN;
	} else {
		put_unaligned_le64(command, req.buf + UCSI_CONTROL);
		ret = qti_ucsi_exchange(q, &req, sizeof(req.hdr) + size + sizeof(u32),
					QTI_UCSI_WRITE);
	}
	mutex_unlock(&q->io_lock);
	return ret;
}

static const struct ucsi_operations qti_ucsi_ops = {
	.read_version = qti_ucsi_read_version,
	.read_cci = qti_ucsi_read_cci,
	.poll_cci = qti_ucsi_read_cci,
	.read_message_in = qti_ucsi_read_message_in,
	.async_control = qti_ucsi_async_control,
	.sync_control = ucsi_sync_control_common,
};

static int qti_ucsi_receive(void *priv, void *data, size_t len)
{
	struct qti_ucsi *q = priv;
	const u8 *frame = data;
	unsigned long flags;
	size_t payload_size = 0;
	u32 opcode;

	if (len < sizeof(struct pmic_glink_hdr) || get_unaligned_le32(frame) != QTI_UCSI_OWNER)
		return -EPROTO;
	opcode = get_unaligned_le32(frame + 8);
	if (opcode == QTI_UCSI_NOTIFY) {
		if (len != sizeof(struct pmic_glink_hdr) + 3 * sizeof(u32) ||
		    get_unaligned_le32(frame + 16))
			return -EPROTO;
		mutex_lock(&q->notify_lock);
		if (q->ucsi && READ_ONCE(q->up) && !READ_ONCE(q->stopping))
			ucsi_notify_common(q->ucsi, get_unaligned_le32(frame + 12));
		mutex_unlock(&q->notify_lock);
		return 0;
	}

	spin_lock_irqsave(&q->lock, flags);
	if (!q->up || !q->pending || q->pending != opcode || q->stopping) {
		spin_unlock_irqrestore(&q->lock, flags);
		return -ENODATA;
	}
	if (get_unaligned_le32(frame + 4) != 1) {
		q->result = -EPROTO;
	} else if (opcode == QTI_UCSI_READ) {
		q->result = qti_ucsi_decode_read(frame, len, q->payload_size, &payload_size);
		if (!q->result) {
			q->payload_size = payload_size;
			memcpy(q->data, frame + QTI_UCSI_HEADER_SIZE, payload_size);
		}
	} else if (opcode == QTI_UCSI_WRITE) {
		q->result = len != sizeof(struct pmic_glink_hdr) + sizeof(u32) ?
			-EPROTO : (get_unaligned_le32(frame + 12) ? -EREMOTEIO : 0);
	} else {
		q->result = -EPROTO;
	}
	q->pending = 0;
	complete(&q->reply);
	spin_unlock_irqrestore(&q->lock, flags);
	return 0;
}

static void qti_ucsi_state(void *priv, enum pmic_glink_state state)
{
	struct qti_ucsi *q = priv;
	unsigned long flags;
	bool up = state == PMIC_GLINK_STATE_UP;

	spin_lock_irqsave(&q->lock, flags);
	if (q->up != up) {
		q->up = up;
		q->generation++;
		if (!up) {
			q->payload_size = 0;
			q->pending = 0;
			q->result = -ENOTCONN;
			complete(&q->reply);
		} else {
			q->timed_out = false;
		}
	}
	if (q->ready && !q->stopping)
		schedule_work(&q->link_work);
	spin_unlock_irqrestore(&q->lock, flags);
}

static void qti_ucsi_release(struct qti_ucsi *q, bool registered)
{
	struct ucsi *ucsi;

	mutex_lock(&q->notify_lock);
	ucsi = q->ucsi;
	q->ucsi = NULL;
	mutex_unlock(&q->notify_lock);
	if (ucsi) {
		if (registered)
			ucsi_unregister(ucsi);
		ucsi_destroy(ucsi);
	}
}

static void qti_ucsi_link_work(struct work_struct *work)
{
	struct qti_ucsi *q = container_of(work, struct qti_ucsi, link_work);
	struct ucsi *ucsi;
	unsigned long flags;
	u32 generation;
	bool up;
	int ret;

	spin_lock_irqsave(&q->lock, flags);
	up = q->up && !q->stopping && !q->timed_out;
	generation = q->generation;
	spin_unlock_irqrestore(&q->lock, flags);
	if (q->ucsi && (!up || q->registered_generation != generation))
		qti_ucsi_release(q, true);
	if (q->ucsi || !up)
		return;
	ucsi = ucsi_create(q->dev, &qti_ucsi_ops);
	if (IS_ERR(ucsi))
		return;
	ucsi_set_drvdata(ucsi, q);
	mutex_lock(&q->notify_lock);
	q->ucsi = ucsi;
	mutex_unlock(&q->notify_lock);
	ret = ucsi_register(ucsi);
	if (ret) {
		dev_err(q->dev, "UCSI registration failed: %d\n", ret);
		qti_ucsi_release(q, false);
		return;
	}
	q->registered_generation = generation;
	dev_info(q->dev, "vendor UCSI version %04x, buffer %zu\n", ucsi->version, q->payload_size);
}

static int qti_ucsi_probe(struct platform_device *pdev)
{
	struct qti_ucsi *q;
	struct pmic_glink_client_data data = {
		.name = "ucsi", .id = QTI_UCSI_OWNER,
		.msg_cb = qti_ucsi_receive, .state_cb = qti_ucsi_state,
	};
	unsigned long flags;

	q = devm_kzalloc(&pdev->dev, sizeof(*q), GFP_KERNEL);
	if (!q)
		return -ENOMEM;
	q->dev = &pdev->dev;
	mutex_init(&q->io_lock);
	mutex_init(&q->notify_lock);
	spin_lock_init(&q->lock);
	init_completion(&q->reply);
	INIT_WORK(&q->link_work, qti_ucsi_link_work);
	/* The parent registers clients only while the real RPMSG channel is up. */
	q->up = true;
	data.priv = q;
	q->client = pmic_glink_register_client(q->dev, &data);
	if (IS_ERR(q->client))
		return PTR_ERR(q->client);
	platform_set_drvdata(pdev, q);
	spin_lock_irqsave(&q->lock, flags);
	q->ready = true;
	schedule_work(&q->link_work);
	spin_unlock_irqrestore(&q->lock, flags);
	return 0;
}

static void qti_ucsi_remove(struct platform_device *pdev)
{
	struct qti_ucsi *q = platform_get_drvdata(pdev);
	unsigned long flags;

	spin_lock_irqsave(&q->lock, flags);
	q->stopping = true;
	q->pending = 0;
	q->result = -ESHUTDOWN;
	complete(&q->reply);
	spin_unlock_irqrestore(&q->lock, flags);
	cancel_work_sync(&q->link_work);
	qti_ucsi_release(q, true);
	pmic_glink_unregister_client_sync(q->client);
}

static const struct of_device_id qti_ucsi_match[] = {
	{ .compatible = "qcom,ucsi-glink" },
	{}
};
MODULE_DEVICE_TABLE(of, qti_ucsi_match);

static struct platform_driver qti_ucsi_driver = {
	.probe = qti_ucsi_probe,
	.remove = qti_ucsi_remove,
	.driver = { .name = "ucsi_qti_glink", .of_match_table = qti_ucsi_match },
};
module_platform_driver(qti_ucsi_driver);
MODULE_DESCRIPTION("Qualcomm vendor UCSI over PMIC GLINK");
MODULE_LICENSE("GPL");
