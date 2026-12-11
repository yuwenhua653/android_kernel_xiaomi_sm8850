# Run the actual qcom_scm_pas_init_image function with synthetic DMA and PAS.
import os,subprocess,tempfile,sys
from pathlib import Path
kernel = Path(sys.argv[1] if len(sys.argv) > 1 else "kernel")
src = (kernel / "drivers/firmware/qcom/qcom_scm.c").read_text()
func=src[src.index("static int myron_pas_slot_index("):src.index("EXPORT_SYMBOL_GPL(qcom_scm_pas_metadata_release);")]
stubs=r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
typedef uint32_t u32;
typedef uintptr_t dma_addr_t;
#define IS_ENABLED(x) 1
#define GFP_KERNEL 1
#define __GFP_NOWARN 2
#define SZ_64K 65536
#define QCOM_SCM_ARGS(...) 0
#define QCOM_SCM_SVC_PIL 2
#define QCOM_SCM_PIL_PAS_INIT_IMAGE 1
#define ARM_SMCCC_OWNER_SIP 2
#define dev_info_ratelimited(dev, ...) printf(__VA_ARGS__)
#define dev_info(dev, ...) printf(__VA_ARGS__)
struct qcom_scm_pas_metadata {void *ptr; dma_addr_t phys;size_t size;};
struct qcom_scm_desc {int svc,cmd,arginfo,owner; uintptr_t args[2];};
struct qcom_scm_res {uint64_t result[3];};
#define EXPORT_SYMBOL_GPL(x)
#define READ_ONCE(x) (x)
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define cmpxchg(p,old,new) __sync_val_compare_and_swap(p,old,new)
#define smp_store_release(p,v) __atomic_store_n(p,v,__ATOMIC_RELEASE)
struct myron_pas_slot { void *buf; dma_addr_t dma; struct qcom_scm_pas_metadata *owner; };
struct device { int id; };
#define U32_MAX UINT32_MAX
static struct device low_dev;
static bool high_dma;
static void *last_cpu;
struct scm {struct myron_pas_slot dsp[4]; struct device *dev; int zap_lock; void *zap_buf; dma_addr_t zap_dma; bool zap_try_dynamic;} obj, *__scm=&obj;
static char pool[SZ_64K],md[SZ_64K+1];
static int alloc_fail, clk, bw, clkerr,bwerr,callerr,reply;
static int frees,calls;
static size_t n;
static bool used_pool;
static void mutex_lock(int *l){assert(!*l);*l=1;}
static void mutex_unlock(int *l){assert(*l);*l=0;}
static void *dma_alloc_coherent(struct device *d,size_t s,dma_addr_t *a,int f){
 if(alloc_fail)return NULL;
 void *p=malloc(s);last_cpu=p;*a=d==&low_dev?(high_dma ? (uint64_t)UINT32_MAX-1 : 0x1000):(uintptr_t)p;return p;}
static void dma_free_coherent(struct device *d,size_t s,void *p,dma_addr_t a){
 assert(p!=(void*)pool && ((void*)a==p || (d==&low_dev && p==last_cpu)));free(p);frees++;}
static int qcom_scm_clk_enable(void){if(!clkerr)clk++;return clkerr;}
static void qcom_scm_clk_disable(void){clk--;}
static int qcom_scm_bw_enable(void){if(!bwerr)bw++;return bwerr;}
static void qcom_scm_bw_disable(void){bw--;}
static int qcom_scm_call(struct device *d,struct qcom_scm_desc *desc,struct qcom_scm_res *r){
 assert(clk==1 && bw==1 && desc->cmd==QCOM_SCM_PIL_PAS_INIT_IMAGE);
 used_pool=desc->args[1]==(uintptr_t)pool;
 assert(!memcmp(desc->args[1]==0x1000?last_cpu:(void*)desc->args[1],md,n));calls++;r->result[0]=reply;return callerr;}
"""
tests=r"""
static int run(int id,struct qcom_scm_pas_metadata *ctx){
  int rc=qcom_scm_pas_init_image(id,md,n,ctx);assert(!obj.zap_lock && !clk && !bw);return rc;
}
int main(void){
 struct qcom_scm_pas_metadata ctx={};
 n=8192; memset(md,0x53,sizeof(md));
 alloc_fail=1;assert(run(13,NULL)==-ENOMEM && !calls);
 obj.zap_buf=pool;obj.zap_dma=(uintptr_t)pool;
 assert(run(13,NULL)==0 && calls==1 && used_pool && !frees);
 callerr=-ENOMEM;assert(run(13,NULL)==-ENOMEM && used_pool);
 callerr=0;alloc_fail=0;assert(run(13,NULL)==0 && !used_pool && frees==1);
 reply=-EPERM;assert(run(13,NULL)==-EPERM && used_pool && !obj.zap_try_dynamic);
 reply=0;clkerr=-EIO;assert(run(13,NULL)==-EIO);clkerr=0;
 bwerr=-EINVAL;assert(run(13,NULL)==-EINVAL);bwerr=0;
 n=sizeof(md);assert(run(13,NULL)==0 && !used_pool && frees==2);
 n=SZ_64K;assert(run(13,NULL)==0 && used_pool);
 assert(run(13,&ctx)==0 && !used_pool && ctx.size==n);free(ctx.ptr);
 assert(run(18,NULL)==0 && !used_pool && frees==3);
 alloc_fail=1;assert(run(1,NULL)==-ENOMEM);

 struct qcom_scm_pas_metadata a={}, b={}, c={};
 static char img[SZ_64K],dtb[SZ_64K];
 assert(run(1,&a)==-ENOMEM && !a.ptr);
 obj.dsp[0]=(struct myron_pas_slot){.buf=img, .dma=(uintptr_t)img};
 obj.dsp[1]=(struct myron_pas_slot){.buf=dtb, .dma=(uintptr_t)dtb};
 memset(img,0x27,sizeof(img));memset(dtb,0x27,sizeof(dtb));n=7890;
 assert(run(36,&a)==0 && !used_pool && a.ptr==dtb && a.size==n && dtb[n]==0);
 assert(run(1,&b)==0 && b.ptr==img && img[n]==0 && a.ptr==dtb);
 int count=calls;
 assert(run(1,&b)==-EBUSY && calls==count);
 assert(run(36,&c)==-EBUSY && !c.ptr && calls==count);
 assert(run(13,NULL)==0 && used_pool && obj.dsp[0].owner==&b);
 qcom_scm_pas_metadata_release(&a);qcom_scm_pas_metadata_release(&a);
 assert(!a.ptr && !obj.dsp[1].owner && b.ptr==img && obj.dsp[0].owner==&b);
 qcom_scm_pas_metadata_release(&b);
 clkerr=-EIO;assert(run(1,&b)==-EIO && !b.ptr && !obj.dsp[0].owner);clkerr=0;
 bwerr=-EINVAL;assert(run(36,&b)==-EINVAL && !b.ptr && !obj.dsp[1].owner);bwerr=0;
 callerr=-ENOMEM;assert(run(36,&b)==-ENOMEM && !b.ptr && !obj.dsp[1].owner);callerr=0;
 reply=-EPERM;assert(run(1,&a)==-EPERM && a.ptr==img);
 qcom_scm_pas_metadata_release(&a);reply=0;
 n=sizeof(md);
 assert(run(36,&a)==-ENOMEM && !a.ptr);
 alloc_fail=0;assert(run(36,&a)==0 && a.ptr!=dtb && a.size==n);
 qcom_scm_pas_metadata_release(&a);assert(!a.ptr && !a.phys);
 n=SZ_64K;assert(run(1,&a)==0 && a.ptr==img);
 qcom_scm_pas_metadata_release(&a);
 assert(run(18,&c)==0 && c.ptr!=img && c.ptr!=dtb);
 qcom_scm_pas_metadata_release(&c);
 static char cdsp_img[SZ_64K], cdsp_dtb[SZ_64K];
 obj.dsp[2]=(struct myron_pas_slot){.buf=cdsp_img,.dma=(uintptr_t)cdsp_img};
 obj.dsp[3]=(struct myron_pas_slot){.buf=cdsp_dtb,.dma=(uintptr_t)cdsp_dtb};
 struct qcom_scm_pas_metadata contexts[4]={}, busy={};
 int ids[]={1,0x24,18,0x25};
 n=4044;alloc_fail=1;
 for(int i=0;i<4;i++) {
  assert(run(ids[i],&contexts[i])==0 && contexts[i].ptr==obj.dsp[i].buf);
  count=calls;assert(run(ids[i],&busy)==-EBUSY && !busy.ptr && calls==count);
 }
 for(int i=0;i<4;i++) {
  qcom_scm_pas_metadata_release(&contexts[i]);
  assert(!obj.dsp[i].owner && !contexts[i].ptr);
 }
 for(int i=2;i<4;i++) {
  callerr=-ENOMEM;assert(run(ids[i],&c)==-ENOMEM && !c.ptr && !obj.dsp[i].owner);callerr=0;
  reply=-EPERM;assert(run(ids[i],&c)==-EPERM && c.ptr==obj.dsp[i].buf);
  qcom_scm_pas_metadata_release(&c);reply=0;
  clkerr=-EIO;assert(run(ids[i],&c)==-EIO && !c.ptr && !obj.dsp[i].owner);clkerr=0;
  bwerr=-EIO;assert(run(ids[i],&c)==-EIO && !c.ptr && !obj.dsp[i].owner);bwerr=0;
  n=SZ_64K+1;assert(run(ids[i],&c)==-ENOMEM && !c.ptr);n=SZ_64K;
  assert(run(ids[i],&c)==0);qcom_scm_pas_metadata_release(&c);
 }
 alloc_fail=0;
 puts("PASS independent ADSP/CDSP image+DTB slots under allocation failure, contention, PAS errors, release and reuse");
 n=32;assert(qcom_scm_pas_init_image_dma32(&low_dev,4,md,n,&c)==0 && c.phys==0x1000);
 assert(qcom_scm_pas_init_image_dma32(&low_dev,4,md,n,&c)==-EBUSY);
 qcom_scm_pas_release_dma32(&low_dev,&c);qcom_scm_pas_release_dma32(&low_dev,&c);
 high_dma=true;count=calls;assert(qcom_scm_pas_init_image_dma32(&low_dev,0x26,md,n,&c)==-ERANGE && calls==count && !c.ptr);
 assert(qcom_scm_pas_init_image_dma32(&low_dev,13,md,n,&c)==-EINVAL);
 high_dma=false;callerr=-EIO;assert(qcom_scm_pas_init_image_dma32(&low_dev,4,md,n,&c)==-EIO && !c.ptr);
 puts("PASS modem PAS 4 and 38: device-local CMA, 32-bit end bounds, busy context, release and transport failure");
 puts("MYRON31_ADSP_SCM_OK overlapping DTB and image, contention, reuse, size bounds, errors and GPU independence");
 puts("MYRON29_SCM_TEST_OK low-memory, bounds, transport, secure errors, clock, bandwidth, context and other peripherals");
}
"""
with tempfile.TemporaryDirectory() as d:
 f=Path(d)/'test.c';e=f.with_suffix('');f.write_text(stubs+func+tests)
 subprocess.run(['gcc','-std=gnu11','-O1','-Wall','-Werror','-fsanitize=undefined',str(f),'-o',str(e)],check=True)
 subprocess.run([str(e)],check=True)
