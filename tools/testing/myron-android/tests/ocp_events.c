// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
typedef uint8_t u8;
typedef uint16_t u16;
#define EPROBE_DEFER 517
#define OCP_ENTRY_SIZE 2
#define OCP_MAX_LOG_BYTES 256
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define dev_warn_ratelimited(...) ((void)0)
#define kfree(p) free(p)
struct device {int unused;};
struct regulator {void *rdev;};
struct ocp_notifier {struct device *dev;};
struct ocp_log {struct ocp_notifier *owner;void *cell;const char *name;unsigned long event;int irq;};
static int lookup_error,read_error;
static unsigned calls,lookups;
static u16 ids[4];
static unsigned long delivered;
static struct regulator held={.rdev=&held};
static u8 blob[256];
static size_t size;
static struct regulator *ocp_get_regulator(struct ocp_notifier *o,u16 id)
{(void)o;ids[lookups++]=id;return lookup_error?ERR_PTR(lookup_error):&held;}
static void regulator_notifier_call_chain(void *r,unsigned long event,void *v)
{assert(r==held.rdev && !v);delivered=event;calls++;}
static void *nvmem_cell_read(void *cell,size_t *len)
{(void)cell;if(read_error)return ERR_PTR(read_error);*len=size;void *p=malloc(size?size:1);memcpy(p,blob,size);return p;}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct ocp_notifier owner={0};struct ocp_log log={.owner=&owner,.event=123};
	u16 ppid;u8 mode;
	u8 record[6]={0x13,0xc1,0x65,0xa7,0x37,0xad};
	memcpy(blob,record,6);size=6;
	assert(!ocp_decode(blob,size,1,&ppid,&mode) && ppid==0x6a7 && mode==5);
	assert(ocp_decode(blob,0,0,&ppid,&mode)==-EINVAL);
	assert(ocp_decode(blob,5,0,&ppid,&mode)==-EINVAL);
	assert(ocp_decode(blob,258,0,&ppid,&mode)==-EINVAL);
	assert(ocp_decode(blob,6,3,&ppid,&mode)==-EINVAL);
	assert(!ocp_read_log(&log,false) && lookups==3 && calls==0);
	assert(ids[0]==0x1c1 && ids[1]==0x6a7 && ids[2]==0x3ad);
	lookups=0;
	assert(!ocp_read_log(&log,true) && lookups==1 && calls==1 && delivered==123);
	lookup_error=-EPROBE_DEFER;lookups=0;
	assert(ocp_read_log(&log,false)==-EPROBE_DEFER && calls==1);
	lookup_error=-ENODEV;lookups=0;
	assert(!ocp_read_log(&log,true) && calls==1);
	lookup_error=0;read_error=-EIO;
	assert(ocp_read_log(&log,true)==-EIO && calls==1);
	read_error=0;size=5;
	assert(ocp_read_log(&log,true)==-EINVAL && calls==1);
	puts("PASS OCP/alarm: bounded PPID decode, boot scan without replay, latest runtime event, unmapped PPID and preserved deferral/read failures");
}
