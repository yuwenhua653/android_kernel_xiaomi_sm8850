// SPDX-License-Identifier: GPL-2.0-only
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
typedef uint32_t u32; typedef int32_t s32;
#define APM_CMD_GET_SPF_STATE 0x01001021
#define APM_CMD_CLOSE_ALL 0x01001013
#define APM_CMD_RSP_GET_SPF_STATE 0x02001007
#define GPR_IBASIC_RSP_RESULT 0x02001005
#define GPR_PKT_GET_PAYLOAD_BYTE_SIZE(h) (h)
#define GPR_PKT_GET_PAYLOAD(t,p) ((t *)((struct gpr_hdr *)(p)+1))
#define WRITE_ONCE(x,v) ((x)=(v))
#define smp_store_release(p,v) (*(p)=(v))
#define spin_lock_irqsave(p,flags) do { (flags)=0; assert(!(*(p))++); } while(0)
#define spin_unlock_irqrestore(p,flags) do { assert(--(*(p))==0); (void)(flags); } while(0)
#define dev_info_ratelimited(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
struct spf_core { int response_lock,wait; bool resp_received; s32 status; u32 pending_opcode,token; };
struct device { void *data; };
struct gpr_device { struct device dev; };
struct gpr_hdr {u32 header,token,opcode;};
struct spf_cmd_basic_rsp {u32 opcode; s32 status;};
struct apm_cmd_rsp_get_spf_status_t {u32 status;};
static void wake_up(int *w) {++*w;}
static void *dev_get_drvdata(struct device *d) {return d->data;}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct spf_core c={}; struct gpr_device d={.dev.data=&c};
	struct {struct gpr_hdr hdr; union {struct spf_cmd_basic_rsp basic; struct apm_cmd_rsp_get_spf_status_t status;} p;} pkt={};
	u32 tok=spf_core_begin_request(&c,APM_CMD_GET_SPF_STATE);
	pkt.hdr=(struct gpr_hdr){.header=4,.token=tok-1,.opcode=APM_CMD_RSP_GET_SPF_STATE};
	pkt.p.status.status=1;
	assert(!spf_core_callback(&d,&pkt) && !c.resp_received);
	pkt.hdr.token=tok; pkt.hdr.header=3;
	assert(spf_core_callback(&d,&pkt)==-EINVAL && !c.resp_received);
	pkt.hdr.header=8; pkt.hdr.opcode=GPR_IBASIC_RSP_RESULT; pkt.p.basic.opcode=APM_CMD_CLOSE_ALL;
	assert(!spf_core_callback(&d,&pkt) && !c.resp_received);
	pkt.hdr.header=4; pkt.hdr.opcode=APM_CMD_RSP_GET_SPF_STATE; pkt.p.status.status=1;
	assert(!spf_core_callback(&d,&pkt) && c.resp_received && c.status==1 && c.wait==1);
	pkt.p.status.status=7; assert(!spf_core_callback(&d,&pkt) && c.status==1 && c.wait==1);
	spf_core_end_request(&c); tok=spf_core_begin_request(&c,APM_CMD_CLOSE_ALL);
	assert(!spf_core_callback(&d,&pkt) && !c.resp_received);
	pkt.hdr=(struct gpr_hdr){.header=8,.token=tok,.opcode=GPR_IBASIC_RSP_RESULT};
	pkt.p.basic=(struct spf_cmd_basic_rsp){APM_CMD_CLOSE_ALL,-EIO};
	assert(!spf_core_callback(&d,&pkt) && c.resp_received && c.status==-EIO && c.wait==2);
	puts("PASS SPF response opcode/token/length matching, stale or duplicate reply rejection and real remote error");
}
