/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#define CAM_MAX_VOTE 4
#define CAM_SOC_MAX_CLK 3
#define CAM_SOC_MAX_OPT_CLK 2
#define CAM_IS_VALID_CESTA_IDX(i) ((i)>=0 && (i)<2)
#define CAM_IS_BIT_SET(m,i) (((m)>>(i))&1)
#define CAM_ERR(...) ((void)0)
#define CAM_DBG(...) ((void)0)
struct clk { int unused; };
struct cam_hw_soc_info {
 struct clk *clk[3],*optional_clk[2];
 const char *clk_name[3],*optional_clk_name[2],*dev_name;
 unsigned long clk_rate[4][3],optional_clk_rate[2];
 uint32_t shared_clk_mask,optional_shared_clk_mask,clk_id[3],optional_clk_id[2];
 int src_clk_idx,current_main_src_clk_level;
 bool is_clk_drv_en,is_an_opp_device;
 struct { unsigned long sw_client;struct {unsigned long high,low;} hw_client[2]; } applied_src_clk_rates;
};
static int clk_ops_profiling_hw_and_sw_voting;
static int set_calls,switch_calls,prepare_calls,set_fail,switch_fail,prepare_fail,sw_fail;
static unsigned long last_high,last_low;
static int cam_soc_util_set_cesta_clk_rate(struct cam_hw_soc_info *s,uint32_t idx,unsigned long h,unsigned long l,unsigned long *ah,unsigned long *al)
{
 set_calls++;if(set_calls==set_fail)return -EBUSY;
 last_high=h;last_low=l;if(ah)*ah=h;if(al)*al=l;return 0;
}
static int cam_soc_util_cesta_channel_switch(uint32_t idx,const char *name)
{ switch_calls++;return switch_calls==switch_fail?-ETIMEDOUT:0; }
static int cam_soc_util_set_clk_rate(struct cam_hw_soc_info *s,struct clk *c,const char *n,unsigned long r,bool shared,bool src,uint32_t id,unsigned long *ap,uint32_t idx)
{ return sw_fail; }
static int cam_wrapper_clk_prepare_enable(struct clk *c,const char *n)
{ prepare_calls++;return prepare_fail; }
/* DRIVER FUNCTIONS */
static void reset(struct cam_hw_soc_info *s)
{
 set_calls=switch_calls=prepare_calls=set_fail=switch_fail=prepare_fail=sw_fail=0;
 clk_ops_profiling_hw_and_sw_voting=0;s->current_main_src_clk_level=1;
 s->applied_src_clk_rates.hw_client[0].high=10;s->applied_src_clk_rates.hw_client[0].low=5;
}
int main(void)
{
 struct clk c;struct cam_hw_soc_info s={.clk={&c},.clk_name={"src"},.dev_name="camera",
 .src_clk_idx=0,.is_clk_drv_en=true,.is_an_opp_device=true,.clk_rate={[2]={100}}};
 reset(&s);assert(cam_soc_util_clk_enable(&s,0,false,0,2)==0);
 assert(s.current_main_src_clk_level==2 && set_calls==1 && switch_calls==1 && prepare_calls==1);
 reset(&s);prepare_fail=-EIO;
 assert(cam_soc_util_clk_enable(&s,0,false,0,2)==-EIO);
 assert(set_calls==2 && switch_calls==2 && last_high==10 && last_low==5 && s.current_main_src_clk_level==1);
 reset(&s);switch_fail=1;
 assert(cam_soc_util_clk_enable(&s,0,false,0,2)==-ETIMEDOUT && !prepare_calls);
 assert(set_calls==2 && s.applied_src_clk_rates.hw_client[0].high==10);
 reset(&s);prepare_fail=-EIO;set_fail=2;
 assert(cam_soc_util_clk_enable(&s,0,false,0,2)==-EIO);
 assert(s.applied_src_clk_rates.hw_client[0].high==100 && s.current_main_src_clk_level==1);
 reset(&s);clk_ops_profiling_hw_and_sw_voting=1;sw_fail=-ERANGE;
 assert(cam_soc_util_clk_enable(&s,0,false,0,2)==-ERANGE && set_calls==2 && !prepare_calls);
 reset(&s);set_fail=1;
 assert(cam_soc_util_clk_enable(&s,0,false,0,2)==-EBUSY && set_calls==2 && switch_calls==1 && !prepare_calls);
 reset(&s);
 assert(cam_soc_util_clk_enable(&s,0,false,3,2)==-EINVAL);
 assert(cam_soc_util_clk_enable(&s,0,true,2,2)==-EINVAL);
 assert(cam_soc_util_clk_enable(&s,0,false,0,-2)==-EINVAL);
 assert(!set_calls && !prepare_calls);
 puts("PASS camera clock enable: HW vote rollback, original errors, failed rollback, level bookkeeping and array bounds");
}
