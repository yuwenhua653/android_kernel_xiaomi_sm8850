#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
typedef uint64_t phys_addr_t;
typedef uint64_t u64;
struct scatterlist { phys_addr_t phys; size_t length; bool has_page; };
struct sg_table { struct scatterlist *sgl; unsigned count; };
#define for_each_sgtable_sg(t,s,i) for ((i)=0,(s)=(t)->sgl; (i)<(t)->count; (i)++,(s)++)
#define sg_phys(s) ((s)->phys)
#define sg_page(s) ((s)->has_page)
#define PAGE_ALIGNED(n) (((n) & 4095) == 0)
#define check_add_overflow(a,b,r) __builtin_add_overflow(a,b,r)
#define BIT_ULL(n) (1ULL << (n))
#define QCOM_SCM_VMID_HLOS 3
#define QCOM_SCM_VMID_LPASS 22
#define QCOM_SCM_VMID_ADSP_HEAP 37
#define QCOM_SCM_PERM_RW 6
#define QCOM_SCM_PERM_RWX 7
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
struct qcom_scm_vmperm { int vmid, perm; };
struct list_head { struct list_head *prev, *next; };
#define list_for_each_entry(v,h,m) for ((v)=(void *)((char *)(h)->next - offsetof(typeof(*(v)),m)); &(v)->m!=(h); (v)=(void *)((char *)(v)->m.next - offsetof(typeof(*(v)),m)))
static void init(struct list_head *h) { h->next=h->prev=h; }
static void add(struct list_head *n,struct list_head *h) { n->next=h; n->prev=h->prev; h->prev->next=n; h->prev=n; }
static void list_del(struct list_head *n) { n->prev->next=n->next; n->next->prev=n->prev; }
struct msm_audio_ion_private { int list_mutex; struct list_head alloc_list; };
struct msm_audio_alloc_data { void *dma_buf; struct sg_table *table; struct list_head list; };
struct msm_audio_fd_data { void *dev, *dma_buf; size_t plen; phys_addr_t paddr, hyp_phys; bool hyp_assign; struct list_head list; };
static struct { struct list_head fd_list; int list_mutex; } msm_audio_ion_fd_list;
#define lockdep_assert_held(m) assert(*(m) == 1)
static void mutex_lock(int *m) {assert(!*m);(*m)++;}
static void mutex_unlock(int *m) {assert(*m==1);(*m)--;}
#define dev_get_drvdata(d) (d)
static int refuse, scm_calls, frees;
static int msm_audio_ion_free(void *buf,void *ion) { frees++; return 0; }
#define kfree(p) ((void)0)
static int qcom_scm_assign_mem(phys_addr_t phys, size_t len, u64 *owners, struct qcom_scm_vmperm *dst, size_t n)
{
    assert(phys==0x220000 && len==8192);
    if (n==2) {
        assert(*owners==BIT_ULL(3) && dst[0].vmid==22 && dst[1].vmid==37);
    } else {
        assert(n==1 && *owners==(BIT_ULL(22)|BIT_ULL(37)) && dst[0].vmid==3);
    }
    scm_calls++;
    return refuse ? -EBUSY : 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
    phys_addr_t phys;
    struct scatterlist sg[]={{0x220000,4096,true},{0x221000,4096,true}};
    struct sg_table t={sg,2};
    assert(!msm_audio_sg_phys_range(&t,8192,&phys) && phys==0x220000);
    sg[1].phys+=4096; assert(msm_audio_sg_phys_range(&t,8192,&phys)<0); sg[1].phys-=4096;
    assert(msm_audio_sg_phys_range(&t,4096,&phys)<0);
    assert(msm_audio_sg_phys_range(&t,8193,&phys)<0);
    sg[0].has_page=false; assert(msm_audio_sg_phys_range(&t,8192,&phys)<0); sg[0].has_page=true;
    sg[0].phys=UINT64_MAX-4095; assert(msm_audio_sg_phys_range(&t,8192,&phys)<0); sg[0].phys=0x220000;
    struct msm_audio_ion_private ion={0};
    struct msm_audio_alloc_data allocation={&t,&t,{0}};
    struct msm_audio_fd_data e={&ion,&t,8192,0x500002900000ULL,0,false,{0}}, alias=e;
    init(&ion.alloc_list); add(&allocation.list,&ion.alloc_list);
    init(&msm_audio_ion_fd_list.fd_list); add(&e.list,&msm_audio_ion_fd_list.fd_list); add(&alias.list,&msm_audio_ion_fd_list.fd_list);
    mutex_lock(&msm_audio_ion_fd_list.list_mutex);
    assert(!msm_audio_set_ownership(&e,true) && e.hyp_assign && scm_calls==1);
    assert(!msm_audio_set_ownership(&alias,true) && alias.hyp_assign && scm_calls==1);
    assert(!msm_audio_release_entry(&e) && !e.hyp_assign && !frees);
    refuse=1; assert(msm_audio_release_entry(&alias)==-EBUSY && alias.hyp_assign && !frees);
    refuse=0; assert(!msm_audio_release_entry(&alias) && !alias.hyp_assign && frees==1);
    assert(msm_audio_ion_fd_list.fd_list.next==&msm_audio_ion_fd_list.fd_list);
    mutex_unlock(&msm_audio_ion_fd_list.list_mutex);
    puts("PASS audio: physical SG bounds and overflow, distinct SID-tagged IOVA, shared fd ownership, refused reclaim and retry");
}
