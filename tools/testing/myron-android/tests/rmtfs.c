#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t phys_addr_t, u64;
struct scatterlist { phys_addr_t phys; unsigned length; };
struct sg_table { unsigned orig_nents; struct scatterlist *sgl; };
#define for_each_sg(list,sg,n,i) for ((i)=0,(sg)=(list); (i)<(int)(n); (i)++,(sg)++)
#define sg_phys(s) ((s)->phys)
#define check_add_overflow(a,b,out) __builtin_add_overflow((a),(b),(out))
#define PAGE_ALIGNED(a) (!((a)&4095))
#define QCOM_SCM_VMID_HLOS 3
#define QCOM_SCM_VMID_MSS_MSA 15
#define QCOM_SCM_VMID_NAV 43
#define QCOM_SCM_PERM_RW 6
#define BIT_ULL(x) (UINT64_C(1)<<(x))
#define HZ 100
#define RMTFS_DMA_ATTRS 0x42
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; };
#define to_delayed_work(w) container_of(w,struct delayed_work,work)
struct qcom_scm_vmperm { unsigned vmid, perm; };
struct rmtfs_uio {
    struct { struct { phys_addr_t addr; size_t size; } mem[1]; } info;
    void *dev, *cpu; size_t allocated, dma; u64 owners;
    struct delayed_work reclaim;
};
static int reject, grants, frees, retries, puts_device;
static int qcom_scm_assign_mem(phys_addr_t addr, size_t len, u64 *owners,
                               struct qcom_scm_vmperm *perms, unsigned n)
{
    assert(addr == 0x308000 && len == 0x400000);
    if (reject) return -EACCES;
    assert(perms[0].vmid == QCOM_SCM_VMID_HLOS);
    assert(n == 1 ? *owners != BIT_ULL(3) : *owners == BIT_ULL(3));
    *owners = 0;
    for (unsigned i = 0; i < n; i++) {
        assert(perms[i].perm == QCOM_SCM_PERM_RW);
        *owners |= BIT_ULL(perms[i].vmid);
    }
    grants++;
    return 0;
}
#define dev_err_ratelimited(...) ((void)0)
#define schedule_delayed_work(w,delay) do { assert((delay) > 0); retries++; } while(0)
#define dma_free_attrs(d,n,c,a,flags) do { assert((n)==0x402000 && (flags)==RMTFS_DMA_ATTRS); frees++; } while(0)
#define put_device(dev) do { puts_device++; } while(0)
#define kfree(r) ((void)0)

/* DRIVER FUNCTIONS */

int main(void)
{
    struct scatterlist sg[] = {{0x307000,0x200000},{0x507000,0x202000}};
    struct sg_table t = {2,sg};
    phys_addr_t base = 0;
    assert(!rmtfs_phys_range(&t,0x402000,&base) && base == 0x307000);
    sg[1].phys++; assert(rmtfs_phys_range(&t,0x402000,&base) == -ERANGE);
    sg[1].phys--; assert(rmtfs_phys_range(&t,0x403000,&base) == -ERANGE);
    sg[0].phys = 0; assert(rmtfs_phys_range(&t,0x400000,&base) == -EINVAL);
    sg[0].phys = UINT64_MAX - 4095; assert(rmtfs_phys_range(&t,0x400000,&base) == -ERANGE);
    struct rmtfs_uio r = {.allocated=0x402000,.cpu=&t,.owners=BIT_ULL(3)};
    r.info.mem[0].addr = base+4096; r.info.mem[0].size=0x400000;
    reject=1; assert(rmtfs_share(&r,false)==-EACCES && r.owners==BIT_ULL(3));
    reject=0; assert(!rmtfs_share(&r,false) && r.owners==(BIT_ULL(3)|BIT_ULL(15)));
    reject=1; rmtfs_reclaim(&r.reclaim.work);
    assert(retries==1 && !frees && !puts_device && grants==1);
    reject=0; rmtfs_reclaim(&r.reclaim.work);
    assert(frees==1 && puts_device==1 && r.owners==BIT_ULL(3));
    assert(!rmtfs_share(&r,true) && r.owners==(BIT_ULL(3)|BIT_ULL(15)|BIT_ULL(43)));
    puts("PASS RMTFS physical extents, modem/NAV permissions, rejected grants and retained pages until successful reclaim");
}
