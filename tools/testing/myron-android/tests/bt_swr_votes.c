// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <errno.h>
#define CONFIG_PM 1
#ifndef ENOTSYNC
#define ENOTSYNC 522
#endif
#define LPASS_BT_SWR_AUTO_SUSPEND_DELAY 100
#define READ_ONCE(x) (x)
#define dev_dbg(...) ((void)0)
#define dev_err_ratelimited(...) ((void)0)
#define pr_err(...) ((void)0)
#define pr_err_ratelimited(...) ((void)0)
struct clk { int count; bool fail; };
struct device { void *drvdata; };
struct platform_device { struct device dev; };
#define to_platform_device(d) ((struct platform_device *)(d))
#define platform_get_drvdata(p) ((p)->dev.drvdata)
struct lpass_bt_swr_priv {
	struct device *dev; int vote_lock; bool dev_up, mclk_enabled;
	struct clk *lpass_core_hw_vote,*lpass_audio_hw_vote,*clk_handle,*clk_handle_2x;
	int core_hw_vote_count,core_audio_vote_count;
};
static int pm_refs,pm_error;
static void mutex_lock(int *p) { assert(!(*p)++); }
static void mutex_unlock(int *p) { assert(--(*p)==0); }
static int clk_prepare_enable(struct clk *c) { if(c->fail) return -EIO; c->count++; return 0; }
static void clk_disable_unprepare(struct clk *c) { assert(c->count>0); c->count--; }
static int digital_cdc_rsc_mgr_hw_vote_enable(struct clk *c,struct device *d) { return clk_prepare_enable(c); }
static void digital_cdc_rsc_mgr_hw_vote_disable(struct clk *c,struct device *d) { clk_disable_unprepare(c); }
static int pm_runtime_resume_and_get(struct device *d) { if(pm_error) return pm_error; pm_refs++; return 0; }
static void pm_runtime_put_autosuspend(struct device *d) { assert(pm_refs>0); pm_refs--; }
static void pm_runtime_mark_last_busy(struct device *d) {}
static void pm_runtime_set_autosuspend_delay(struct device *d,int n) {}
/* DRIVER FUNCTIONS */
int main(void)
{
	struct platform_device p={}; struct clk core={},audio={},base={},twox={};
	struct lpass_bt_swr_priv bt={.dev=&p.dev,.dev_up=true,.lpass_core_hw_vote=&core,
		.lpass_audio_hw_vote=&audio,.clk_handle=&base,.clk_handle_2x=&twox};
	p.dev.drvdata=&bt;
	core.fail=true; assert(lpass_bt_swr_runtime_resume(&p.dev)==-EIO && !core.count && !audio.count);
	core.fail=false; audio.fail=true;
	assert(lpass_bt_swr_runtime_resume(&p.dev)==-EIO && !core.count && !bt.core_hw_vote_count);
	audio.fail=false; assert(!lpass_bt_swr_runtime_resume(&p.dev) && core.count==1 && audio.count==1);
	assert(!lpass_bt_swr_core_vote(&bt,true) && pm_refs==1);
	assert(!lpass_bt_swr_core_vote(&bt,false) && !pm_refs);
	assert(!lpass_bt_swr_runtime_suspend(&p.dev) && !core.count && !audio.count);
	assert(!lpass_bt_swr_runtime_suspend(&p.dev));
	assert(lpass_bt_swr_core_vote(&bt,true)==-ENOTSYNC && !pm_refs);
	pm_error=-EIO; assert(lpass_bt_swr_core_vote(&bt,true)==-EIO && !pm_refs);
	twox.fail=true; assert(lpass_bt_swr_mclk_enable(&bt,true)==-EIO && !base.count && !bt.mclk_enabled);
	twox.fail=false; assert(!lpass_bt_swr_mclk_enable(&bt,true) && base.count==1 && twox.count==1);
	assert(!lpass_bt_swr_mclk_enable(&bt,true) && base.count==1);
	assert(!lpass_bt_swr_mclk_enable(&bt,false) && !base.count && !twox.count);
	assert(!lpass_bt_swr_mclk_enable(&bt,false));
	puts("PASS LPASS BT SoundWire PM/clock failure propagation and balanced vote rollback");
}
