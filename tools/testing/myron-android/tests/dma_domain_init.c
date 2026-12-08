/* SPDX-License-Identifier: GPL-2.0-only */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
typedef uint64_t u64;
struct iova_domain { unsigned long start_pfn,granule; };
struct iommu_dma_cookie { struct iova_domain iovad; int options; };
struct bus_dma_region { u64 low,high; };
struct device { struct bus_dma_region *dma_range_map; bool partition; };
struct iommu_domain { struct iommu_dma_cookie *iova_cookie; int cookie_type,type; unsigned long pgsize_bitmap; struct {u64 aperture_start,aperture_end;} geometry; };
#define IOMMU_COOKIE_DMA_IOVA 1
#define IOMMU_DOMAIN_DMA 2
#define IOMMU_DOMAIN_DMA_FQ 3
#define IOMMU_CAP_DEFERRED_FLUSH 1
#define max_t(t,a,b) ((t)(a)>(t)(b)?(t)(a):(t)(b))
#define __ffs(x) __builtin_ctzl(x)
#define pr_warn(...) ((void)0)
static u64 dma_range_map_min(const struct bus_dma_region *m){return m->low;}
static u64 dma_range_map_max(const struct bus_dma_region *m){return m->high;}
static void init_iova_domain(struct iova_domain *i,unsigned long granule,unsigned long start){i->granule=granule;i->start_pfn=start;}
static void trace_android_rvh_iommu_iovad_init_alloc_algo(struct device*d,struct iova_domain*i){}
static int iova_domain_init_rcaches(struct iova_domain*i){return 0;}
static void iommu_dma_init_options(int*o,struct device*d){}
static bool device_iommu_capable(struct device*d,int c){return true;}
static int iommu_dma_init_fq(struct iommu_domain*d){return 0;}
static int calls;static bool reserved;
static int iova_reserve_iommu_regions(struct device*d,struct iommu_domain*i){calls++;reserved|=d->partition;return 0;}

/* DRIVER FUNCTIONS */

int main(void){
 for(int root_has_partition=0;root_has_partition<2;root_has_partition++){
  struct iommu_dma_cookie c={0};
  struct iommu_domain d={.iova_cookie=&c,.cookie_type=IOMMU_COOKIE_DMA_IOVA,.type=IOMMU_DOMAIN_DMA,.pgsize_bitmap=4096,.geometry={0,0xfffffffffULL}};
  struct device root={.partition=root_has_partition},endpoint={.partition=true};
  calls=0;reserved=false;
  assert(!iommu_dma_init_domain(&d,&root));
  assert(calls==1);assert(reserved==root_has_partition);
  assert(!iommu_dma_init_domain(&d,&endpoint));
  /* The second device never calls the reservation helper in this kernel. */
  assert(calls==1);assert(reserved==root_has_partition);
 }
 puts("PASS actual Linux 6.18 iommu_dma_init_domain control flow: endpoint reservation alone is skipped; root-port reservation is consumed once before endpoint setup");
 puts("The reservation helper is a call-tracking fixture; this is not an allocator or handset DMA test.");
 return 0;
}
