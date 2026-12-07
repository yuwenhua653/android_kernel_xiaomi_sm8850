// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/completion.h>
#include <linux/workqueue.h>
#include <linux/list.h>
#include <linux/rculist.h>
#include <linux/srcu.h>
#include <linux/refcount.h>
#include <linux/string.h>
#include <linux/err.h>
#include <linux/mod_devicetable.h>
#include <linux/of_device.h>
#include <linux/soc/qcom/qti_pmic_glink.h>
#include <mca/common/mca_log.h>
#include <mca/common/mca_adsp_glink.h>
#include <mca/strategy/strategy_class.h>

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "mca_adsp_glink"
#endif

#define MCA_ADSP_GLINK_OWNER 0x800A
#define MCA_ADSP_GLINK_QBG_OWNER 0x8009
#define MCA_ADSP_GLINK_MSG_REQ 1
#define MCA_ADSP_GLINK_MSG_NOTIFY 2
#define MCA_ADSP_GLINK_OPCODE_READ 1
#define MCA_ADSP_GLINK_OPCODE_WRITE 2
#define MCA_ADSP_PROP_DATA_LEN 256
#define MCA_ADSP_GLINK_TIMEOUT_MS 250
#define MCA_ADSP_NOTIFY_LIMIT 64

struct mca_adsp_glink_req_msg {
	struct pmic_glink_hdr hdr;
	u32 property_id;
	u32 seq;
	u8 data[MCA_ADSP_PROP_DATA_LEN];
} __packed;

struct mca_adsp_glink_resp_msg {
	struct pmic_glink_hdr hdr;
	u32 property_id;
	u32 retcode;
	u32 seq;
	u8 data[MCA_ADSP_PROP_DATA_LEN];
} __packed;

struct mca_adsp_glink_notify_msg {
	struct pmic_glink_hdr hdr;
	u32 property_id;
	u8 data[MCA_ADSP_PROP_DATA_LEN];
} __packed;

struct mca_adsp_notify_event {
	struct list_head node;
	u32 epoch;
	struct mca_adsp_glink_notify_msg msg;
};

struct mca_adsp_glink_dev {
	struct device *dev;
	struct pmic_glink_client *client;
	struct pmic_glink_client *qbg_client;
	/* Pin admitted callers across device removal, including queued senders. */
	refcount_t requests;
	struct completion requests_done;
	struct mutex rw_lock;
	struct completion ack;
	spinlock_t pending_lock;
	bool pending;
	bool ready;
	bool stopping;
	bool delivery_fault;
	bool down_pending;
	bool up_pending;
	u32 epoch;
	u32 cur_epoch;
	u32 cur_owner;
	u32 cur_opcode;
	u32 cur_seq;
	u32 cur_property_id;
	enum pmic_glink_state glink_state;
	int retcode;
	u32 remote_retcode;
	u8 read_buf[MCA_ADSP_PROP_DATA_LEN];
	struct workqueue_struct *dispatch_wq;
	struct work_struct dispatch_work;
	struct list_head notifications;
	unsigned int notify_count;
};

struct mca_adsp_ops_node {
	struct list_head node;
	void *priv;
	struct mca_adsp_glink_ops *ops;
};

static struct mca_adsp_glink_dev *g_mca_adsp_glink;
static DEFINE_MUTEX(mca_provider_lock);
static bool mca_provider_removing;
static atomic_t mca_request_seq = ATOMIC_INIT(0);
static LIST_HEAD(g_mca_adsp_glink_ops_head);
static LIST_HEAD(g_mca_adsp_glink_qbg_ops_head);
static DEFINE_MUTEX(mca_ops_lock);
DEFINE_STATIC_SRCU(mca_ops_srcu);

static struct mca_adsp_glink_dev *mca_adsp_get(void)
{
	struct mca_adsp_glink_dev *mca;

	mutex_lock(&mca_provider_lock);
	mca = g_mca_adsp_glink;
	if (mca)
		refcount_inc(&mca->requests);
	mutex_unlock(&mca_provider_lock);
	return mca;
}

static void mca_adsp_put(struct mca_adsp_glink_dev *mca)
{
	if (refcount_dec_and_test(&mca->requests))
		complete(&mca->requests_done);
}

/* This is an enable guard, not proof that any individual property is valid. */
bool mca_adsp_glink_is_up(void)
{
	struct mca_adsp_glink_dev *mca = mca_adsp_get();
	unsigned long flags;
	bool up;

	if (!mca)
		return false;
	spin_lock_irqsave(&mca->pending_lock, flags);
	up = mca->ready && !mca->stopping && !mca->delivery_fault &&
	     mca->glink_state == PMIC_GLINK_STATE_UP;
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	mca_adsp_put(mca);
	return up;
}
EXPORT_SYMBOL_GPL(mca_adsp_glink_is_up);

/* rw_lock serializes all requests on both owners; pending_lock covers RX. */
static int mca_adsp_glink_begin_request(struct mca_adsp_glink_dev *mca,
				       const struct mca_adsp_glink_req_msg *msg)
{
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&mca->pending_lock, flags);
	if (!mca->ready || mca->stopping) {
		ret = -ESHUTDOWN;
		goto out;
	}
	if (mca->glink_state != PMIC_GLINK_STATE_UP) {
		ret = -ENOTCONN;
		goto out;
	}
	reinit_completion(&mca->ack);
	mca->retcode = 0;
	mca->remote_retcode = 0;
	memset(mca->read_buf, 0, sizeof(mca->read_buf));
	mca->cur_property_id = msg->property_id;
	mca->cur_owner = msg->hdr.owner;
	mca->cur_opcode = msg->hdr.opcode;
	mca->cur_seq = msg->seq;
	mca->cur_epoch = mca->epoch;
	mca->pending = true;
out:
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	return ret;
}

static int mca_adsp_glink_finish_request(struct mca_adsp_glink_dev *mca,
					int ret, void *value, size_t size)
{
	unsigned long flags;

	spin_lock_irqsave(&mca->pending_lock, flags);
	if (!ret) {
		if (mca->stopping || mca->glink_state != PMIC_GLINK_STATE_UP ||
		    mca->cur_epoch != mca->epoch)
			ret = -ENOTCONN;
		else if (mca->pending)
			ret = -ETIMEDOUT;
		else
			ret = mca->retcode;
		if (!ret && value)
			memcpy(value, mca->read_buf, size);
	}
	mca->pending = false;
	mca->cur_property_id = U32_MAX;
	memset(mca->read_buf, 0, sizeof(mca->read_buf));
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	return ret;
}

/* State loss aborts the outstanding request immediately. Deliver client
 * callbacks off the PMIC RX worker: callbacks can issue synchronous reads. */
static void mca_adsp_glink_state_cb(void *priv, enum pmic_glink_state state)
{
	struct mca_adsp_glink_dev *mca = priv;
	unsigned long flags;

	spin_lock_irqsave(&mca->pending_lock, flags);
	if (mca->stopping)
		goto out;
	if (state == PMIC_GLINK_STATE_DOWN) {
		mca_strategy_jeita_publish(false, 0);
		if (mca->glink_state != state)
			mca->epoch++;
		mca->glink_state = state;
		mca->down_pending = true;
		mca->up_pending = false;
		if (mca->pending) {
			mca->pending = false;
			mca->retcode = -ENOTCONN;
			complete(&mca->ack);
		}
	} else if (mca->glink_state != state) {
		mca->glink_state = state;
		mca->delivery_fault = false;
		mca->up_pending = true;
	}
	if (mca->ready)
		queue_work(mca->dispatch_wq, &mca->dispatch_work);
out:
	spin_unlock_irqrestore(&mca->pending_lock, flags);
}

static int mca_adsp_glink_transfer(u32 owner, u32 opcode, int prop_id,
				  void *value, size_t size)
{
	struct mca_adsp_glink_req_msg msg = { 0 };
	struct mca_adsp_glink_dev *mca;
	struct pmic_glink_client *client;
	int ret;

	if (!value || !size || size > MCA_ADSP_PROP_DATA_LEN || prop_id < 0)
		return -EINVAL;
	mca = mca_adsp_get();
	if (!mca)
		return -ENODEV;

	mutex_lock(&mca->rw_lock);
	client = owner == MCA_ADSP_GLINK_QBG_OWNER ? mca->qbg_client : mca->client;
	msg.hdr.owner = owner;
	msg.hdr.type = MCA_ADSP_GLINK_MSG_REQ;
	msg.hdr.opcode = opcode;
	msg.property_id = prop_id;
	/* Keep sequences distinct across platform reprobe. */
	msg.seq = (u32)atomic_inc_return(&mca_request_seq);
	if (opcode == MCA_ADSP_GLINK_OPCODE_WRITE)
		memcpy(msg.data, value, size);
	ret = mca_adsp_glink_begin_request(mca, &msg);
	if (ret)
		goto out;
	ret = pmic_glink_write(client, &msg, sizeof(msg));
	if (ret == -ENOTCONN)
		mca_adsp_glink_state_cb(mca, PMIC_GLINK_STATE_DOWN);
	if (!ret && !wait_for_completion_timeout(&mca->ack,
			msecs_to_jiffies(MCA_ADSP_GLINK_TIMEOUT_MS)))
		ret = -ETIMEDOUT;
	ret = mca_adsp_glink_finish_request(mca, ret,
		opcode == MCA_ADSP_GLINK_OPCODE_READ ? value : NULL, size);
out:
	mutex_unlock(&mca->rw_lock);
	mca_adsp_put(mca);
	return ret;
}

int mca_adsp_glink_write_prop(int prop_id, void *value, size_t size)
{
	return mca_adsp_glink_transfer(MCA_ADSP_GLINK_OWNER,
		MCA_ADSP_GLINK_OPCODE_WRITE, prop_id, value, size);
}
EXPORT_SYMBOL(mca_adsp_glink_write_prop);

int mca_adsp_glink_read_prop(int prop_id, void *value, size_t size)
{
	return mca_adsp_glink_transfer(MCA_ADSP_GLINK_OWNER,
		MCA_ADSP_GLINK_OPCODE_READ, prop_id, value, size);
}
EXPORT_SYMBOL(mca_adsp_glink_read_prop);

int mca_adsp_glink_qbg_write_prop(int prop_id, void *value, size_t size)
{
	return mca_adsp_glink_transfer(MCA_ADSP_GLINK_QBG_OWNER,
		MCA_ADSP_GLINK_OPCODE_WRITE, prop_id, value, size);
}
EXPORT_SYMBOL(mca_adsp_glink_qbg_write_prop);

int mca_adsp_glink_qbg_read_prop(int prop_id, void *value, size_t size)
{
	return mca_adsp_glink_transfer(MCA_ADSP_GLINK_QBG_OWNER,
		MCA_ADSP_GLINK_OPCODE_READ, prop_id, value, size);
}
EXPORT_SYMBOL(mca_adsp_glink_qbg_read_prop);

static int mca_adsp_register_ops(struct list_head *head,
				struct mca_adsp_glink_ops *ops, void *priv)
{
	struct mca_adsp_ops_node *n, *pos;

	if (!ops || (!ops->notification && !ops->glink_state_up &&
		     !ops->glink_state_down))
		return -EINVAL;
	n = kzalloc(sizeof(*n), GFP_KERNEL);
	if (!n)
		return -ENOMEM;
	n->ops = ops;
	n->priv = priv;
	mutex_lock(&mca_ops_lock);
	list_for_each_entry(pos, head, node) {
		if (pos->ops == ops && pos->priv == priv) {
			mutex_unlock(&mca_ops_lock);
			kfree(n);
			return -EEXIST;
		}
	}
	list_add_tail_rcu(&n->node, head);
	mutex_unlock(&mca_ops_lock);
	return 0;
}

static int mca_adsp_unregister_ops(struct list_head *head,
				  struct mca_adsp_glink_ops *ops, void *priv)
{
	struct mca_adsp_ops_node *n;

	mutex_lock(&mca_ops_lock);
	list_for_each_entry(n, head, node) {
		if (n->ops == ops && n->priv == priv) {
			list_del_rcu(&n->node);
			mutex_unlock(&mca_ops_lock);
			synchronize_srcu(&mca_ops_srcu);
			kfree(n);
			return 0;
		}
	}
	mutex_unlock(&mca_ops_lock);
	return -ENOENT;
}

int mca_adsp_glink_resister_ops(struct mca_adsp_glink_ops *ops, void *priv)
{
	return mca_adsp_register_ops(&g_mca_adsp_glink_ops_head, ops, priv);
}
EXPORT_SYMBOL(mca_adsp_glink_resister_ops);

int mca_adsp_glink_unregister_ops(struct mca_adsp_glink_ops *ops, void *priv)
{
	return mca_adsp_unregister_ops(&g_mca_adsp_glink_ops_head, ops, priv);
}
EXPORT_SYMBOL_GPL(mca_adsp_glink_unregister_ops);

int mca_adsp_glink_qbg_resister_ops(struct mca_adsp_glink_ops *ops, void *priv)
{
	return mca_adsp_register_ops(&g_mca_adsp_glink_qbg_ops_head, ops, priv);
}
EXPORT_SYMBOL(mca_adsp_glink_qbg_resister_ops);

int mca_adsp_glink_qbg_unregister_ops(struct mca_adsp_glink_ops *ops, void *priv)
{
	return mca_adsp_unregister_ops(&g_mca_adsp_glink_qbg_ops_head, ops, priv);
}
EXPORT_SYMBOL_GPL(mca_adsp_glink_qbg_unregister_ops);

static void mca_adsp_dispatch_state(struct list_head *head, bool up)
{
	struct mca_adsp_ops_node *n;
	int idx = srcu_read_lock(&mca_ops_srcu);

	list_for_each_entry_srcu(n, head, node, srcu_read_lock_held(&mca_ops_srcu)) {
		if (up && n->ops->glink_state_up)
			n->ops->glink_state_up(n->priv);
		else if (!up && n->ops->glink_state_down)
			n->ops->glink_state_down(n->priv);
	}
	srcu_read_unlock(&mca_ops_srcu, idx);
}

static void mca_adsp_dispatch_notification(struct mca_adsp_glink_notify_msg *msg)
{
	struct mca_adsp_ops_node *n;
	struct list_head *head = msg->hdr.owner == MCA_ADSP_GLINK_QBG_OWNER ?
		&g_mca_adsp_glink_qbg_ops_head : &g_mca_adsp_glink_ops_head;
	int idx = srcu_read_lock(&mca_ops_srcu);

	list_for_each_entry_srcu(n, head, node, srcu_read_lock_held(&mca_ops_srcu)) {
		if (n->ops->notification)
			n->ops->notification(msg->property_id, msg->data,
				MCA_ADSP_PROP_DATA_LEN, n->priv);
	}
	srcu_read_unlock(&mca_ops_srcu, idx);
}

static void mca_adsp_glink_dispatch_work(struct work_struct *work)
{
	struct mca_adsp_glink_dev *mca = container_of(work,
		struct mca_adsp_glink_dev, dispatch_work);
	struct mca_adsp_notify_event *entry;
	unsigned long flags;
	bool state_event, up, valid;

	for (;;) {
		spin_lock_irqsave(&mca->pending_lock, flags);
		if (mca->stopping) {
			spin_unlock_irqrestore(&mca->pending_lock, flags);
			return;
		}
		state_event = mca->down_pending || mca->up_pending;
		if (state_event) {
			/* Never lose a DOWN when a quick reconnect queues UP. */
			up = !mca->down_pending;
			if (!up)
				mca->down_pending = false;
			else
				mca->up_pending = false;
			valid = !up || (mca->glink_state == PMIC_GLINK_STATE_UP &&
					 !mca->delivery_fault);
			entry = NULL;
		} else if (!list_empty(&mca->notifications)) {
			entry = list_first_entry(&mca->notifications,
				struct mca_adsp_notify_event, node);
			list_del(&entry->node);
			mca->notify_count--;
			valid = entry->epoch == mca->epoch && !mca->delivery_fault &&
				mca->glink_state == PMIC_GLINK_STATE_UP;
		} else {
			spin_unlock_irqrestore(&mca->pending_lock, flags);
			return;
		}
		spin_unlock_irqrestore(&mca->pending_lock, flags);
		if (valid && state_event) {
			mca_adsp_dispatch_state(&g_mca_adsp_glink_ops_head, up);
			mca_adsp_dispatch_state(&g_mca_adsp_glink_qbg_ops_head, up);
		} else if (valid && entry) {
			mca_adsp_dispatch_notification(&entry->msg);
		}
		kfree(entry);
	}
}

static int mca_adsp_glink_queue_notification(struct mca_adsp_glink_dev *mca,
					    const struct mca_adsp_glink_notify_msg *msg)
{
	struct mca_adsp_notify_event *entry;
	unsigned long flags;
	int ret = 0;

	entry = kmalloc(sizeof(*entry), GFP_KERNEL);
	spin_lock_irqsave(&mca->pending_lock, flags);
	if (!mca->ready || mca->stopping || mca->delivery_fault ||
	    mca->glink_state != PMIC_GLINK_STATE_UP)
		goto out;
	if (!entry || mca->notify_count >= MCA_ADSP_NOTIFY_LIMIT) {
		/* Lost notifications invalidate the control state. Transport
		 * reads/stops are still allowed; only a real reconnect re-arms. */
		mca->delivery_fault = true;
		mca_strategy_jeita_publish(false, 0);
		mca->epoch++;
		mca->down_pending = true;
		mca->up_pending = false;
		if (mca->pending) {
			mca->pending = false;
			mca->retcode = -EIO;
			complete(&mca->ack);
		}
		queue_work(mca->dispatch_wq, &mca->dispatch_work);
		ret = -ENOBUFS;
		goto out;
	}
	entry->epoch = mca->epoch;
	entry->msg = *msg;
	list_add_tail(&entry->node, &mca->notifications);
	mca->notify_count++;
	entry = NULL;
	queue_work(mca->dispatch_wq, &mca->dispatch_work);
out:
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	kfree(entry);
	return ret;
}

static int mca_adsp_glink_handle_message(struct mca_adsp_glink_dev *mca,
					 struct mca_adsp_glink_resp_msg *msg,
					 size_t len)
{
	unsigned long flags;

	if (len != sizeof(*msg))
		return 0;
	spin_lock_irqsave(&mca->pending_lock, flags);
	if (!mca->pending || mca->stopping || mca->cur_epoch != mca->epoch ||
	    msg->hdr.type != MCA_ADSP_GLINK_MSG_REQ ||
	    msg->hdr.owner != mca->cur_owner ||
	    msg->hdr.opcode != mca->cur_opcode ||
	    msg->property_id != mca->cur_property_id ||
	    msg->seq != mca->cur_seq)
		goto out;

	mca->remote_retcode = msg->retcode;
	mca->retcode = msg->retcode ? -EREMOTEIO : 0;
	if (!msg->retcode && msg->hdr.opcode == MCA_ADSP_GLINK_OPCODE_READ)
		memcpy(mca->read_buf, msg->data, MCA_ADSP_PROP_DATA_LEN);
	mca->pending = false;
	complete(&mca->ack);
out:
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	return 0;
}

static int mca_adsp_glink_callback(void *priv, void *data, size_t len)
{
	struct mca_adsp_glink_dev *mca = priv;
	struct pmic_glink_hdr hdr;

	if (!mca || !data || len < sizeof(hdr))
		return 0;
	memcpy(&hdr, data, sizeof(hdr));
	if (hdr.owner != MCA_ADSP_GLINK_OWNER &&
	    hdr.owner != MCA_ADSP_GLINK_QBG_OWNER)
		return 0;
	if (hdr.type == MCA_ADSP_GLINK_MSG_NOTIFY) {
		if (len != sizeof(struct mca_adsp_glink_notify_msg))
			return 0;
		return mca_adsp_glink_queue_notification(mca, data);
	}
	if (hdr.type != MCA_ADSP_GLINK_MSG_REQ ||
	    (hdr.opcode != MCA_ADSP_GLINK_OPCODE_READ &&
	     hdr.opcode != MCA_ADSP_GLINK_OPCODE_WRITE))
		return 0;
	return mca_adsp_glink_handle_message(mca, data, len);
}

static int mca_adsp_glink_probe(struct platform_device *pdev)
{
	struct mca_adsp_glink_dev *mca;
	struct pmic_glink_client_data client_data = { 0 };
	unsigned long flags;
	int ret;

	mca = devm_kzalloc(&pdev->dev, sizeof(*mca), GFP_KERNEL);
	if (!mca)
		return -ENOMEM;
	mca->dev = &pdev->dev;
	mca->cur_property_id = U32_MAX;
	mutex_init(&mca->rw_lock);
	spin_lock_init(&mca->pending_lock);
	init_completion(&mca->ack);
	init_completion(&mca->requests_done);
	refcount_set(&mca->requests, 1);
	INIT_LIST_HEAD(&mca->notifications);
	INIT_WORK(&mca->dispatch_work, mca_adsp_glink_dispatch_work);
	mca->dispatch_wq = alloc_ordered_workqueue("mca_pmic_events", WQ_MEM_RECLAIM);
	if (!mca->dispatch_wq)
		return -ENOMEM;

	/* pmic_glink_register_client only succeeds while its channel is up.
	 * Subsequent state callbacks can arrive before we publish the provider. */
	mca->glink_state = PMIC_GLINK_STATE_UP;
	client_data.name = "mca_adap_glink";
	client_data.id = MCA_ADSP_GLINK_OWNER;
	client_data.priv = mca;
	client_data.msg_cb = mca_adsp_glink_callback;
	client_data.state_cb = mca_adsp_glink_state_cb;
	mca->client = pmic_glink_register_client(&pdev->dev, &client_data);
	if (IS_ERR(mca->client)) {
		ret = PTR_ERR(mca->client);
		goto err_wq;
	}

	/* PMIC dispatch is keyed by owner. QBG cannot share the MCA ID. */
	client_data.name = "mca_qbg_glink";
	client_data.id = MCA_ADSP_GLINK_QBG_OWNER;
	client_data.state_cb = NULL;
	mca->qbg_client = pmic_glink_register_client(&pdev->dev, &client_data);
	if (IS_ERR(mca->qbg_client)) {
		ret = PTR_ERR(mca->qbg_client);
		goto err_client;
	}

	mutex_lock(&mca_provider_lock);
	if (g_mca_adsp_glink || mca_provider_removing) {
		mutex_unlock(&mca_provider_lock);
		ret = -EPROBE_DEFER;
		goto err_qbg;
	}
	platform_set_drvdata(pdev, mca);
	spin_lock_irqsave(&mca->pending_lock, flags);
	mca->ready = true;
	mca->up_pending = mca->glink_state == PMIC_GLINK_STATE_UP;
	g_mca_adsp_glink = mca;
	queue_work(mca->dispatch_wq, &mca->dispatch_work);
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	mutex_unlock(&mca_provider_lock);
	return 0;

err_qbg:
	pmic_glink_unregister_client_sync(mca->qbg_client);
err_client:
	pmic_glink_unregister_client_sync(mca->client);
err_wq:
	destroy_workqueue(mca->dispatch_wq);
	return ret;
}

static void mca_adsp_glink_remove(struct platform_device *pdev)
{
	struct mca_adsp_glink_dev *mca = platform_get_drvdata(pdev);
	struct mca_adsp_notify_event *entry, *tmp;
	unsigned long flags;

	mutex_lock(&mca_provider_lock);
	mca_provider_removing = true;
	if (g_mca_adsp_glink == mca)
		g_mca_adsp_glink = NULL;
	spin_lock_irqsave(&mca->pending_lock, flags);
	mca->stopping = true;
	mca_strategy_jeita_publish(false, 0);
	mca->ready = false;
	mca->glink_state = PMIC_GLINK_STATE_DOWN;
	mca->epoch++;
	if (mca->pending) {
		mca->pending = false;
		mca->retcode = -ESHUTDOWN;
		complete(&mca->ack);
	}
	spin_unlock_irqrestore(&mca->pending_lock, flags);
	mutex_unlock(&mca_provider_lock);

	/* Reject new calls first; drain senders before releasing the endpoints. */
	mca_adsp_put(mca);
	wait_for_completion(&mca->requests_done);
	pmic_glink_unregister_client_sync(mca->qbg_client);
	pmic_glink_unregister_client_sync(mca->client);
	cancel_work_sync(&mca->dispatch_work);
	destroy_workqueue(mca->dispatch_wq);
	list_for_each_entry_safe(entry, tmp, &mca->notifications, node) {
		list_del(&entry->node);
		kfree(entry);
	}
	mca_adsp_dispatch_state(&g_mca_adsp_glink_ops_head, false);
	mca_adsp_dispatch_state(&g_mca_adsp_glink_qbg_ops_head, false);
	platform_set_drvdata(pdev, NULL);
	mutex_lock(&mca_provider_lock);
	mca_provider_removing = false;
	mutex_unlock(&mca_provider_lock);
}

static const struct of_device_id mca_adsp_match_table[] = {
	{ .compatible = "mca,adsp_glink" },
	{},
};

static struct platform_driver mca_adsp_driver = {
	.driver = {
		.name = "mca_adsp_glink",
		.of_match_table = mca_adsp_match_table,
		.suppress_bind_attrs = true,
	},
	.probe = mca_adsp_glink_probe,
	.remove = mca_adsp_glink_remove,
};
module_platform_driver(mca_adsp_driver);

MODULE_DESCRIPTION("mca glink driver");
MODULE_AUTHOR("liyuze1@xiaomi.com");
MODULE_LICENSE("GPL v2");
