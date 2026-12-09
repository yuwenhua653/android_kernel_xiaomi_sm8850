/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define CAM_SMMU_CB_MAX 6
#define BIT(i) (1U<<(i))
#define CAM_INFO(...) ((void)0)
static int panic_count, maps, dumps, lock_held, calls, found;
#define CAM_TRIGGER_PANIC(...) (panic_count++)
struct cam_smmu_pf_info {
 int bid,pid,mid;void *domain,*dev,*token;unsigned long iova;int flags;
 uint32_t buf_info;bool is_secure,in_map_region,fault_dev_found,must_notify;
};
struct cam_smmu_work_payload {struct cam_smmu_pf_info fault;int idx;void *domain,*dev;unsigned long iova;int flags;};
static struct {struct {int lock,cb_count;bool is_secure,non_fatal_faults_en;
 const char *name[1];void (*handler[6])(struct cam_smmu_pf_info *);void *token[6];} cb_info[1];
 struct {unsigned fatal_pf_mask;} debug_cfg;} iommu_cb_set;
static void mutex_lock(int *p) {assert(!lock_held);lock_held=1;}
static void mutex_unlock(int *p) {assert(lock_held);lock_held=0;}
static uint32_t cam_smmu_find_closest_mapping(int idx,void *va,bool *in_map)
{assert(lock_held && !idx && (uintptr_t)va==0x1000);maps++;*in_map=true;return 55;}
static void cam_smmu_dump_cb_info(int idx) {assert(lock_held && !idx);dumps++;}
#define kfree free
/* DRIVER FUNCTIONS */
static void callback(struct cam_smmu_pf_info *p)
{
 assert(!lock_held && p->domain==(void *)1 && p->dev==(void *)2);
 assert(p->bid==4 && p->pid==8 && p->mid==12 && p->flags==3);
 assert(p->buf_info==(p->iova?55:0));
 assert(p->token==(void *)(uintptr_t)(calls+1));
 calls++;assert(p->must_notify==(calls==2));
 if(found)p->fault_dev_found=true;
}
static void test(unsigned long iova)
{
 struct cam_smmu_work_payload *p=calloc(1,sizeof(*p));
 p->fault.bid=4;p->fault.pid=8;p->fault.mid=12;p->domain=(void *)1;p->dev=(void *)2;p->iova=iova;p->flags=3;
 calls=0;cam_smmu_process_fault(p);
}
int main(void)
{
 iommu_cb_set.cb_info[0].handler[0]=callback;iommu_cb_set.cb_info[0].token[0]=(void *)1;
 iommu_cb_set.cb_info[0].handler[3]=callback;iommu_cb_set.cb_info[0].token[3]=(void *)2;
 iommu_cb_set.cb_info[0].cb_count=2;
 test(0x1000);assert(calls==2 && maps==1 && dumps==1);
 test(0);assert(calls==2 && maps==1 && dumps==2);
 found=1;test(0x1000);assert(calls==1);
 iommu_cb_set.cb_info[0].cb_count=0;test(0);assert(!calls);
 iommu_cb_set.cb_info[0].non_fatal_faults_en=true;iommu_cb_set.debug_cfg.fatal_pf_mask=1;
 test(0);assert(panic_count==1);
 puts("PASS camera SMMU sparse callback slots, final-client notification, matched-device stop, zero IOVA, released handles and deferred fatal policy");
}
