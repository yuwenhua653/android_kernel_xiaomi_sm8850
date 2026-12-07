// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
typedef uintptr_t dma_addr_t;
#define GFP_KERNEL 0
#define kmalloc(n,gfp) malloc(n)
#define kfree(p) free(p)
#define I2C_M_RD 1
#define I2C_PACK_TX 1
#define I2C_PACK_RX 2
#define I2C_WRITE 1
#define I2C_READ 2
#define XFER_TIMEOUT 100
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define THIS_MODULE 0
#define dev_err(...) ((void)0)
enum dma_data_direction {DMA_TO_DEVICE,DMA_FROM_DEVICE};
enum dma_transfer_direction {DMA_MEM_TO_DEV,DMA_DEV_TO_MEM};
enum {DMA_TRANS_NOERROR,DMA_TRANS_ABORTED};
struct dmaengine_result {int result;unsigned int residue;};
struct completion {bool done;};
struct device {struct device *parent;};
struct geni_i2c_clk_fld {int t_cycle_cnt,t_high_cnt,t_low_cnt,clk_div;};
struct gpi_i2c_config {int pack_enable,cycle_count,high_count,low_count,clk_div,set_config,stretch,addr,rx_len,op;bool multi_msg;};
struct dma_slave_config {void *peripheral_config;size_t peripheral_size;};
struct i2c_msg {unsigned int flags,addr,len;uint8_t *buf;};
struct geni_i2c_dev;
struct dma_chan {struct geni_i2c_dev *client;bool tx;};
struct geni_i2c_dev {
	struct {struct device *dev;} se;
	struct geni_i2c_clk_fld *clk_fld; struct dma_chan *tx_c,*rx_c;
	bool wireless_read,wireless_dma_faulted; int err;
	void *wireless_buf;dma_addr_t wireless_dma;size_t wireless_len;enum dma_data_direction wireless_dir;
	struct completion done,wireless_rx_done;
};
static unsigned int maps,unmaps,stops,gets,submits,rx_waits;
static bool fail_rx,lose_rx,stop_fail;
static struct geni_i2c_dev *live;
static void complete(struct completion *c) {c->done=true;}
static void reinit_completion(struct completion *c) {c->done=false;}
static dma_addr_t dma_map_single(struct device *d,void *p,size_t n,enum dma_data_direction dir)
{maps++;return (dma_addr_t)p;}
static bool dma_mapping_error(struct device *d,dma_addr_t a) {return !a;}
static void dma_unmap_single(struct device *d,dma_addr_t a,size_t n,enum dma_data_direction dir)
{assert(a && n);unmaps++;}
static void __module_get(int m) {gets++;}
static int dmaengine_terminate_sync(struct dma_chan *c) {assert(c->tx);stops++;return stop_fail?-EIO:0;}
static unsigned long wait_for_completion_timeout(struct completion *c,unsigned long n)
{if(c==&live->wireless_rx_done)rx_waits++;return c->done?n:0;}
static int myron_wireless_submit(struct dma_chan *c,struct dma_slave_config *cfg,
		dma_addr_t dma,size_t len,enum dma_transfer_direction dir,struct geni_i2c_dev *g)
{
	struct gpi_i2c_config *p=cfg->peripheral_config;submits++;c->client=g;
	assert(p->addr==0x33 && p->rx_len==(int)len);
	if(c->tx && g->wireless_read) {assert(!dma && p->op==I2C_WRITE && p->multi_msg);}
	else if(c->tx) {assert(dma && p->op==I2C_WRITE && !p->multi_msg);}
	else {assert(dma && p->op==I2C_READ && !p->set_config);}
	return 0;
}
static void myron_wireless_tx_complete(void *,const struct dmaengine_result *);
static void myron_wireless_rx_complete(void *,const struct dmaengine_result *);
static void dma_async_issue_pending(struct dma_chan *c)
{
	struct geni_i2c_dev *g=c->client;struct dmaengine_result r={};
	if(c->tx) {r.residue=g->wireless_read?g->wireless_len:0;myron_wireless_tx_complete(g,&r);}
	else if(!lose_rx) {r.result=fail_rx?DMA_TRANS_ABORTED:DMA_TRANS_NOERROR;
		memset(g->wireless_buf,0x5a,g->wireless_len);myron_wireless_rx_complete(g,&r);}
}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device parent={},dev={.parent=&parent};struct dma_chan tx={.tx=true},rx={};
	struct geni_i2c_clk_fld timing={22,5,11,2};
	struct geni_i2c_dev g={.se.dev=&dev,.clk_fld=&timing,.tx_c=&tx,.rx_c=&rx};live=&g;
	uint8_t reg[]={0,4},data[]={0,0,0,0};
	struct i2c_msg msg[]={{.addr=0x33,.len=2,.buf=reg},{.addr=0x33,.flags=I2C_M_RD,.len=4,.buf=data}};
	assert(myron_wireless_gpi_xfer(&g,msg,2)==2 && maps==2 && unmaps==2 && submits==3 && rx_waits==1);
	assert(data[0]==0x5a && data[3]==0x5a && !g.wireless_buf);
	memset(data,0,sizeof(data));fail_rx=true;
	assert(myron_wireless_gpi_xfer(&g,msg,2)==-EIO && !data[0] && stops==1 && maps==unmaps);
	fail_rx=false;lose_rx=true;stop_fail=true;
	assert(myron_wireless_gpi_xfer(&g,msg,2)==-ETIMEDOUT && g.wireless_dma_faulted && gets==1);
	assert(g.wireless_buf && g.wireless_buf!=data && !data[0] && maps==unmaps+1);
	/* Mock recovery for fixture cleanup only; the real driver keeps it reserved. */
	myron_wireless_release_mapping(&g,NULL);assert(maps==unmaps);
	puts("PASS SC96281 GPI read waits for both events, refuses failed reads and retains private DMA on uncertain stop");
}
