/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint8_t u8;
#define U32_MAX UINT32_MAX
#define __packed __attribute__((packed))
#define spin_lock_irqsave(lock, flags) ((void)(lock), (flags)=0)
#define spin_unlock_irqrestore(lock, flags) ((void)(lock), (void)(flags))
#define mutex_lock(x) ((void)(x))
#define mutex_unlock(x) ((void)(x))
#define atomic_inc_return(x) (++*(x))
#define msecs_to_jiffies(x) (x)
struct completion { bool done; };
static void reinit_completion(struct completion *a) { a->done=false; }
static void complete(struct completion *a) { a->done=true; }
static int wait_for_completion_timeout(struct completion *a, int ms) { (void)ms; return a->done; }
static void queue_work(void *q, void *w) { (void)q; (void)w; }
enum pmic_glink_state { PMIC_GLINK_STATE_DOWN, PMIC_GLINK_STATE_UP };
struct pmic_glink_hdr { u32 owner, type, opcode; };
/* DRIVER TYPES */
struct pmic_glink_client { u32 owner; };
struct mca_adsp_glink_dev {
	struct pmic_glink_client *client, *qbg_client;
	struct completion ack;
	int rw_lock, pending_lock, dispatch_work;
	void *dispatch_wq;
	bool pending, ready, stopping, delivery_fault, down_pending, up_pending;
	u32 epoch, cur_epoch, cur_owner, cur_opcode, cur_seq, cur_property_id;
	enum pmic_glink_state glink_state;
	int retcode;
	u32 remote_retcode;
	u8 read_buf[MCA_ADSP_PROP_DATA_LEN];
};
static struct pmic_glink_client main_client={MCA_ADSP_GLINK_OWNER},
	qbg_client={MCA_ADSP_GLINK_QBG_OWNER};
static struct mca_adsp_glink_dev mca={.ready=true,.glink_state=PMIC_GLINK_STATE_UP,
	.client=&main_client,.qbg_client=&qbg_client};
static int mca_request_seq, refs, mode;
static struct mca_adsp_glink_dev *mca_adsp_get(void) { refs++; return &mca; }
static void mca_adsp_put(struct mca_adsp_glink_dev *x) { assert(x==&mca); refs--; }
static void mca_strategy_jeita_publish(bool valid, unsigned long deadline) { assert(!valid && !deadline); }
static int pmic_glink_write(struct pmic_glink_client *, void *, size_t);
/* DRIVER FUNCTIONS */
static int pmic_glink_write(struct pmic_glink_client *client, void *data, size_t len)
{
	struct mca_adsp_glink_req_msg *req=data;
	struct mca_adsp_glink_resp_msg rsp={.hdr=req->hdr,.property_id=req->property_id,
		.seq=req->seq,.data={0x35}};
	assert(client->owner==req->hdr.owner && len==sizeof(*req));
	if (mode==1) rsp.seq++;
	if (mode==2) rsp.retcode=1;
	if (mode==3) {
		mca_adsp_glink_state_cb(&mca, PMIC_GLINK_STATE_DOWN);
		mca_adsp_glink_state_cb(&mca, PMIC_GLINK_STATE_UP);
	}
	if (mode==4) rsp.hdr.owner ^= 1;
	mca_adsp_glink_handle_message(&mca,&rsp,sizeof(rsp));
	return 0;
}
int main(void)
{
	u8 v=0;
	assert(!mca_adsp_glink_transfer(MCA_ADSP_GLINK_OWNER, MCA_ADSP_GLINK_OPCODE_READ, 1, &v, 1));
	assert(v==0x35 && !mca.pending && !refs);
	for(mode=1;mode<=4;mode++) {
		v=0x7a;
		assert(mca_adsp_glink_transfer(MCA_ADSP_GLINK_OWNER, MCA_ADSP_GLINK_OPCODE_READ, 1, &v, 1)<0);
		assert(v==0x7a && !mca.pending && !refs);
	}
	mode=0;
	assert(!mca_adsp_glink_transfer(MCA_ADSP_GLINK_QBG_OWNER, MCA_ADSP_GLINK_OPCODE_READ, 1,&v,1));
	assert(v==0x35 && !refs);
	mca.stopping=true;
	assert(mca_adsp_glink_transfer(MCA_ADSP_GLINK_OWNER, MCA_ADSP_GLINK_OPCODE_READ, 1,&v,1)==-ESHUTDOWN);
	assert(!refs);
	puts("PASS native PMIC: separate owner routing, exact sequence, remote rejection, reconnect epoch and stopped provider");
}
