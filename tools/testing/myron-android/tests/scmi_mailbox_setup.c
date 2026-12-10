// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#define EPROBE_DEFER 517
#define GFP_KERNEL 0
#define __iomem
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define dev_err(...) ((void)0)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
struct device {int unused;};
struct scmi_chan_info {struct device *dev;void *transport_info;};
struct scmi_shared_mem {int unused;};
struct scmi_shmem_io_ops {int unused;};
struct mbox_client {struct device *dev;void (*tx_prepare)(struct mbox_client *,void *);void (*rx_callback)(struct mbox_client *,void *);bool tx_block,knows_txdone;};
struct mbox_chan {bool owned;};
struct mutex {bool initialized;};
/* DRIVER TYPES */
static int allocated,mapped,requested,freed,fail_request,map_error;
static bool extra_tx,extra_rx;
static struct scmi_chan_info *expected;
static struct mbox_chan channels[4];
static void mutex_init(struct mutex *m) {m->initialized=true;}
static void *devm_kzalloc(struct device *d,size_t size,int flags) {(void)d;(void)flags;allocated++;return calloc(1,size);}
static void devm_kfree(struct device *d,void *p) {(void)d;allocated--;free(p);}
static void devm_iounmap(struct device *d,void *p) {(void)d;assert(p && mapped);mapped--;}
static struct scmi_shared_mem memory;
static void *setup_iomap(struct scmi_chan_info *c,struct device *d,bool tx,void *r,struct scmi_shmem_io_ops **ops)
{(void)c;(void)d;(void)tx;(void)r;(void)ops;if(map_error)return ERR_PTR(map_error);mapped++;return &memory;}
static struct {void *(*setup_iomap)(struct scmi_chan_info *,struct device *,bool,void *,struct scmi_shmem_io_ops **);} shmem_ops={setup_iomap};
static struct {typeof(shmem_ops) *shmem;} core_ops={&shmem_ops},*core=&core_ops;
static int mailbox_chan_validate(struct device *d,int *a,int *p,int *r)
{(void)d;*a=extra_tx;*p=1;*r=extra_rx?2:0;return 0;}
static void tx_prepare(struct mbox_client *cl,void *m) {(void)cl;(void)m;}
static void rx_callback(struct mbox_client *cl,void *m)
{
	struct scmi_mailbox *s=container_of(cl,struct scmi_mailbox,cl);
	(void)m;assert(s->cinfo==expected && expected->transport_info==s && s->chan_lock.initialized);
}
static struct mbox_chan *mbox_request_channel(struct mbox_client *cl,int index)
{
	(void)index;requested++;
	if(fail_request==requested)return ERR_PTR(-EPROBE_DEFER);
	cl->rx_callback(cl,NULL); /* controller startup can immediately deliver RX */
	channels[requested].owned=true;return &channels[requested];
}
static void mbox_free_channel(struct mbox_chan *c)
{assert(c->owned && expected->transport_info);c->owned=false;freed++;}
/* DRIVER FUNCTIONS */
static void exercise(bool tx,int failure,bool mapfail)
{
	struct device dev={0};struct scmi_chan_info c={.dev=&dev};
	expected=&c;allocated=mapped=requested=freed=0;fail_request=failure;map_error=mapfail?-ENOSPC:0;
	extra_tx=extra_rx=true;
	int ret=mailbox_chan_setup(&c,&dev,tx);
	if(failure || mapfail) {
		assert(ret==(mapfail?-ENOSPC:-EPROBE_DEFER));
		assert(!allocated && !mapped && !c.transport_info);
		assert(freed==(failure==2 && !mapfail));
	} else {
		struct scmi_mailbox *s=c.transport_info;
		assert(!ret && allocated==1 && mapped==1 && requested==2);
		mbox_free_channel(s->chan);
		mbox_free_channel(tx?s->chan_receiver:s->chan_platform_receiver);
		devm_iounmap(&dev,s->shmem);devm_kfree(&dev,s);c.transport_info=NULL;
	}
}
int main(void)
{
	for(int tx=0;tx<2;tx++) {
		exercise(tx,0,true);exercise(tx,1,false);exercise(tx,2,false);exercise(tx,0,false);
	}
	puts("PASS SCMI mailbox: immediate RX context, TX/RX partial allocation rollback and retry-safe resource cleanup");
}
