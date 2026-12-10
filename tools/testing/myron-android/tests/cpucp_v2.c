// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef int irqreturn_t;
typedef unsigned int spinlock_t;
#define __iomem
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define BIT(i) (1U << (i))
#define BIT_ULL(i) (1ULL << (i))
#define GENMASK(h,l) ((~0U >> (31-(h))) & (~0U << (l)))
#define DEFINE_SPINLOCK(n) spinlock_t n
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define spin_lock_irqsave(l,f) do { assert(!*(l)); *(l)=1;(f)=0; } while (0)
#define spin_unlock_irqrestore(l,f) do { assert(*(l)); *(l)=0;(void)(f); } while (0)
#define mb() ((void)0)
struct mbox_controller;
struct mbox_chan { struct mbox_controller *mbox; };
struct mbox_controller { int unused; };
/* DRIVER TYPES */
static u64 bank[0x5000/8], tx0[0x300/8], tx1[0x300/8];
static unsigned int callbacks, writes;
static struct mbox_chan *last_chan;
static u64 last_value;
static u64 readq(void *p) { u64 v;memcpy(&v,p,8);return v; }
static void writeq(u64 v,void *p)
{
	writes++;
	if(p==(char *)bank+CPUCP_V2_CLEAR) bank[CPUCP_V2_STATUS/8]&=~v;
	else memcpy(p,&v,8);
}
static void writel(u32 v,void *p) {writes++;memcpy(p,&v,4);}
static void mbox_chan_received_data(struct mbox_chan *chan,void *value)
{
	callbacks++;last_chan=chan;last_value=*(u64 *)value;
}
/* DRIVER FUNCTIONS */
static void init(struct cpucp_v2 *cp,void *tx,u32 mask)
{
	memset(cp,0,sizeof(*cp));cp->rx=bank;cp->tx=tx;cp->rx_mask=mask;
	for(unsigned i=0;i<CPUCP_V2_CHANNELS;i++)cp->chans[i].mbox=&cp->mbox;
}
int main(void)
{
	struct cpucp_v2 a,b;
	u32 word=0x12345678,actual;
	init(&a,tx0,7);init(&b,tx1,8);
	bank[CPUCP_V2_ENABLE/8]=BIT(3);
	cpucp_v2_startup(&a.chans[0]);
	assert(bank[CPUCP_V2_ENABLE/8]==(BIT(0)|BIT(3)));
	cpucp_v2_startup(&b.chans[3]);
	bank[CPUCP_V2_STATUS/8]=BIT(0)|BIT(3);
	bank[CPUCP_V2_DATA(0)/8]=11;bank[CPUCP_V2_DATA(3)/8]=33;
	assert(cpucp_v2_irq(34,&a)==IRQ_HANDLED);
	assert(callbacks==1 && last_chan==&a.chans[0] && last_value==11);
	assert(bank[CPUCP_V2_STATUS/8]==BIT(3));
	assert(cpucp_v2_irq(34,&a)==IRQ_NONE);
	assert(cpucp_v2_irq(34,&b)==IRQ_HANDLED);
	assert(callbacks==2 && last_chan==&b.chans[3] && last_value==33);
	assert(!bank[CPUCP_V2_STATUS/8]);
	cpucp_v2_shutdown(&a.chans[0]);
	assert(bank[CPUCP_V2_ENABLE/8]==BIT(3));
	bank[CPUCP_V2_STATUS/8]=BIT(0);
	assert(cpucp_v2_irq(34,&a)==IRQ_HANDLED && callbacks==2);
	/* TX outside this instance's RX ownership cannot alter the peer mask. */
	cpucp_v2_startup(&a.chans[7]);
	assert(bank[CPUCP_V2_ENABLE/8]==BIT(3));
	assert(!cpucp_v2_send(&a.chans[7],&word));
	memcpy(&actual,(char *)tx0+CPUCP_V2_SEND(7),4);assert(actual==word);
	unsigned int previous=writes;
	assert(!cpucp_v2_send(&a.chans[7],NULL) && writes==previous);
	cpucp_v2_shutdown(&a.chans[7]);
	assert(bank[CPUCP_V2_ENABLE/8]==BIT(3));
	cpucp_v2_update(&a,CPUCP_V2_MAP,7,true);
	cpucp_v2_update(&b,CPUCP_V2_MAP,8,true);
	assert(bank[CPUCP_V2_MAP/8]==15);
	puts("PASS CPUCP v2: shared IRQ/mask isolation, callback shutdown, channel 7, native doorbell and NULL ACK");
}
