// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t u32;
typedef uint8_t u8;
#define GFP_KERNEL 0
#define EPROBE_DEFER 517
#define SI_OT_USER 1
struct si_object { int refs; };
struct si_object_invoke_ctx { int unused; };
enum { SI_AT_END, SI_AT_IB, SI_AT_OB, SI_AT_IO, SI_AT_OO };
struct si_arg { int type; union { struct { void *addr; size_t size; } b; struct si_object *o; }; };
static struct si_object root, env, service;
#define ROOT_SI_OBJECT (&root)
static bool ready, short_reply, omit_object;
static int step, fail_step, transport, result, alloc_step, alloc_fail, contexts;
static u8 reply;
static bool si_core_ready(void) { return ready; }
static void *kzalloc(size_t n, int flags) { if (++alloc_step == alloc_fail) return NULL; contexts++; return calloc(1,n); }
static void kfree(void *p) { assert(p); contexts--; free(p); }
static int typeof_si_object(struct si_object *p) { return p ? SI_OT_USER : 0; }
static void put_si_object(struct si_object *p) { if(p) { assert(p->refs==1); p->refs--; } }
static int si_object_do_invoke(struct si_object_invoke_ctx *ctx, struct si_object *obj, u32 op, struct si_arg *a, int *status)
{
 step++; *status=0;
 assert(a[2].type==SI_AT_END);
 if(obj==&root) { assert(op==5 && a[0].type==SI_AT_IO && !a[0].o && a[1].type==SI_AT_OO); }
 else if(obj==&env) { assert(op==0 && a[0].type==SI_AT_IB && a[0].b.size==4 && *(u32*)a[0].b.addr==0x108 && a[1].type==SI_AT_OO); }
 else { assert(obj==&service && op==1 && a[0].type==SI_AT_IB && a[0].b.size==4 && *(u32*)a[0].b.addr==0x506 && a[1].type==SI_AT_OB && a[1].b.size==1); }
 if(step==fail_step) { *status=result; return transport; }
 if(obj==&service) { *(u8*)a[1].b.addr=reply; if(short_reply)a[1].b.size=0; }
 else if(!omit_object) { a[1].o=obj==&root?&env:&service; a[1].o->refs++; }
 return 0;
}
/* DRIVER FUNCTIONS */
static void reset(void) { assert(!env.refs && !service.refs && !contexts); step=alloc_step=fail_step=transport=result=alloc_fail=0; short_reply=omit_object=false; reply=2; ready=true; }
static void check(int expected, int value) { u8 out=99; assert(qcom_qtee_nfc_get_state(&out)==expected); assert(out==(expected?99:value)); assert(!env.refs && !service.refs && !contexts); }
int main(void)
{
 reset(); ready=false; check(-EPROBE_DEFER,0); assert(!step);
 reset(); assert(qcom_qtee_nfc_get_state(NULL)==-EINVAL && !step);
 for(int i=1;i<=3;i++) { reset(); alloc_fail=i; check(-ENOMEM,0); reset();fail_step=i;transport=-EIO;check(-EIO,0);reset();fail_step=i;result=7;check(7,0); }
 reset();omit_object=true;check(-ENODEV,0);
 reset();fail_step=2;result=12;check(0,0);
 reset();fail_step=3;result=10;check(0,0);
 reset();fail_step=1;result=12;check(12,0);
 reset();fail_step=2;result=10;check(10,0);
 reset();fail_step=3;result=12;check(12,0);
 reset();short_reply=true;check(-EMSGSIZE,0);
 for(int i=0;i<256;i++) { reset();reply=i;check((i==1||i==2)?0:-EPROTO,i); }
 for(int i=0;i<100;i++) { reset();check(0,2);reset();reply=1;check(0,1); }
 puts("PASS NFC QTEE: credential/service/peripheral ABI, secure denial, response length/state, allocation/transport faults and object lifetime");
}
