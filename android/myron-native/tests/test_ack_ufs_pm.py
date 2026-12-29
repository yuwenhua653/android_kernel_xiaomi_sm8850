#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile UFS, SCSI and block-layer callbacks with a simulated PM environment."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile


def function(source, name):
    pattern = r'^(?:static )?(?:bool|int|void|enum scsi_timeout_action) ' + name + r'\([^;{}]*\)\n\{.*?^\}'
    candidates = re.findall(pattern, source, re.M | re.S)
    if len(candidates) != 1:
        raise ValueError(f'Expected one {name} definition, got {len(candidates)}')
    return candidates[0]


PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>

typedef uint32_t u32;
typedef unsigned long ktime_t;
enum rpm_status { RPM_ACTIVE, RPM_SUSPENDING, RPM_RESUMING, RPM_SUSPENDED };
enum ufs_pm_op { UFS_SYSTEM_PM, UFS_RUNTIME_PM, UFS_SHUTDOWN_PM };
enum uic_link_state { LINK_H8, LINK_OFF, LINK_ACTIVE };
enum scsi_timeout_action { SCSI_EH_NOT_HANDLED, SCSI_EH_DONE, SCSI_EH_RESET_TIMER };
enum { UFSHCD_STATE_RESET, UFSHCD_STATE_ERROR, UFSHCD_STATE_OPERATIONAL };
struct device { struct { enum rpm_status runtime_status; } power; };
struct request_queue { struct device *dev; enum rpm_status rpm_status; int queue_lock, pm_only; };
struct Scsi_Host;
struct transport { void (*eh_strategy_handler)(struct Scsi_Host *); };
struct Scsi_Host {
    int *host_lock;
    bool eh_noresume;
    int host_failed, host_eh_scheduled;
    struct transport *transportt;
    void *ehandler;
    struct ufs_hba *hba;
};
struct scsi_device { struct device sdev_gendev; struct Scsi_Host *host; };
struct scsi_cmnd { struct scsi_device *device; };
struct ufs_hba {
    struct Scsi_Host *host;
    struct scsi_device *ufs_device_wlun;
    u32 saved_err, saved_uic_err;
    int ufshcd_state, host_sem, ee_usr_mask;
    bool force_reset, in_eh, system_suspending, is_sys_suspended;
    int pm_op_in_progress;
    struct { bool is_suspended; int active_reqs; } clk_gating;
    struct { bool b_rpm_dev_flush_capable; } dev_info;
    enum uic_link_state uic_link_state;
};
struct cq_entry { u32 command_desc_base_addr; };
struct ufs_hw_queue { u32 max_entries, head; int cq_lock; struct cq_entry cq[16]; };
static int lock, reset_error, reset_calls, early_resume_error, wl_suspend_error, h8_error;
static int pm_get, pm_put, pm_failure, eh_count, loop_count, completions;
static u32 injected, injected_uic;
static enum ufs_pm_op last_pm;
static struct Scsi_Host shost;
static struct scsi_device sd;
static struct ufs_hba hba;
static struct transport transport;
#define CONFIG_PM 1
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define spin_lock_irq(x) do { assert(!*(x)); *(x)=1; } while (0)
#define spin_unlock_irq(x) do { assert(*(x)); *(x)=0; } while (0)
#define spin_lock_irqsave(x,f) do { (f)=0; spin_lock_irq(x); } while (0)
#define spin_unlock_irqrestore(x,f) do { assert(!(f)); spin_unlock_irq(x); } while (0)
#define down(x) do { assert(*(x)==1); *(x)=0; } while (0)
#define up(x) do { assert(*(x)==0); *(x)=1; } while (0)
#define to_scsi_device(x) ((struct scsi_device *)(x))
#define shost_priv(x) ((x)->hba)
#define ktime_get() 1
#define trace_ufshcd_wl_resume(h,r,t,p,l) ((void)start)
#define trace_ufshcd_wl_suspend(h,r,t,p,l) ((void)start)
#define pm_runtime_suspended(dev) ((dev)->power.runtime_status==RPM_SUSPENDED)
#define ufshcd_set_eh_in_progress(h) do { assert(lock && !(h)->in_eh); (h)->in_eh=true; } while (0)
#define ufshcd_clear_eh_in_progress(h) do { assert(lock && (h)->in_eh); (h)->in_eh=false; } while (0)
#define ufshcd_device_reset(h) assert(!lock && (h)->in_eh)
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define trace_android_vh_ufs_eh_timed_out(...) ((void)0)
#define pm_runtime_mark_last_busy(...) ((void)0)
#define pm_request_autosuspend(...) ((void)0)
#define blk_clear_pm_only(q) do { assert((q)->pm_only==1); (q)->pm_only--; } while (0)
#define set_current_state(...) ((void)0)
#define __set_current_state(...) ((void)0)
#define kthread_should_stop() (loop_count++!=0)
#define scsi_host_busy(s) ((s)->host_failed)
#define SCSI_LOG_ERROR_RECOVERY(...) ((void)0)
#define schedule() assert(0)
#define scsi_autopm_get_host(s) (++pm_get,pm_failure)
#define scsi_autopm_put_host(s) (++pm_put)
#define scsi_restart_operations(s) ((void)0)
static void scsi_unjam_host(struct Scsi_Host *s) { ++eh_count; s->eh_noresume=!s->eh_noresume; }
static int ufshcd_host_reset_and_restore(struct ufs_hba *h) {
    assert(!lock && h->in_eh);
    ++reset_calls;
    h->saved_err|=injected;
    h->saved_uic_err|=injected_uic;
    if (!reset_error) h->ufshcd_state=UFSHCD_STATE_OPERATIONAL;
    return reset_error;
}
static int __ufshcd_wl_suspend(struct ufs_hba *h,enum ufs_pm_op op) {
    assert(!h->host_sem && h->system_suspending);
    last_pm=op;
    if (!wl_suspend_error) {
        h->clk_gating.is_suspended=true;
        h->clk_gating.active_reqs++;
    }
    return wl_suspend_error;
}
#define ufshcd_vops_resume(h,op) (early_resume_error)
#define WARN_ON(x) assert(!(x))
#define ufshcd_is_ufs_dev_deepsleep(h) false
#define ufshcd_is_link_off(h) ((h)->uic_link_state==LINK_OFF)
#define ufshcd_is_link_hibern8(h) ((h)->uic_link_state==LINK_H8)
#define ufshcd_is_link_active(h) ((h)->uic_link_state==LINK_ACTIVE)
#define ufshcd_set_link_active(h) ((h)->uic_link_state=LINK_ACTIVE)
#define ufshcd_uic_hibern8_exit(h) (h8_error)
#define ufshcd_reset_and_restore(h) (ufshcd_set_link_active(h),0)
#define ufshcd_is_ufs_dev_active(h) true
#define ufshcd_set_dev_pwr_mode(...) 0
#define ufshcd_set_timestamp_attr(...) ((void)0)
#define schedule_delayed_work(...) ((void)0)
#define ufshcd_keep_autobkops_enabled_except_suspend(h) false
#define ufshcd_enable_auto_bkops(...) ((void)0)
#define ufshcd_bkops_ctrl(...) ((void)0)
#define ufshcd_write_ee_control(...) ((void)0)
#define ufshcd_is_clkscaling_supported(h) false
#define ufshcd_clk_scaling_suspend(...) ((void)0)
#define cancel_delayed_work(...) ((void)0)
#define ufshcd_configure_auto_hibern8(...) ((void)0)
#define ufshcd_link_state_transition(h,old,x) ((h)->uic_link_state=(old))
#define ufshcd_vops_suspend(...) ((void)0)
#define ufshcd_update_evt_hist(...) ((void)0)
#define ufshcd_release(h) do { assert((h)->clk_gating.active_reqs==1); (h)->clk_gating.active_reqs--; } while (0)
#define ufshcd_mcq_cur_cqe(q) (&(q)->cq[(q)->head])
#define ufshcd_mcq_inc_cq_head_slot(q) ((q)->head=((q)->head+1)%(q)->max_entries)
#define ufshcd_mcq_get_tag(h,q) ((int)(q)->command_desc_base_addr)
#define ufshcd_compl_one_cqe(h,t,q) do { assert((t)>0); completions++; } while (0)
"""

SUFFIX = r"""
static void init(void) {
    lock=reset_error=reset_calls=early_resume_error=wl_suspend_error=h8_error=0;
    pm_get=pm_put=pm_failure=eh_count=loop_count=completions=0;
    injected=injected_uic=0;
    last_pm=UFS_RUNTIME_PM;
    sd=(struct scsi_device){.host=&shost};
    shost=(struct Scsi_Host){.host_lock=&lock,.hba=&hba,.transportt=&transport};
    hba=(struct ufs_hba){.host=&shost,.ufs_device_wlun=&sd,.host_sem=1,
                         .uic_link_state=LINK_ACTIVE};
}
static void test_recovery(void) {
    for (unsigned int i=0;i<512;i++) {
        init();
        u32 old_err=i&0x0f, old_uic=(i>>4)&0x0f;
        hba.saved_err=old_err;
        hba.saved_uic_err=old_uic;
        hba.force_reset=true;
        injected=(i+1)*17;
        injected_uic=(i+2)*13;
        reset_error=i&256?-EIO:0;
        assert(ufshcd_link_recovery(&hba)==reset_error);
        assert(!lock && !hba.in_eh && !hba.force_reset && reset_calls==1);
        assert(hba.saved_err==(injected|(reset_error?old_err:0)));
        assert(hba.saved_uic_err==(injected_uic|(reset_error?old_uic:0)));
        assert(hba.ufshcd_state==(reset_error?UFSHCD_STATE_ERROR:UFSHCD_STATE_OPERATIONAL));
    }
    for(int s=0;s<4;s++) for(int busy=0;busy<2;busy++) {
        init();
        sd.sdev_gendev.power.runtime_status=s;
        hba.pm_op_in_progress=busy;
        assert(ufshcd_in_wl_rpm_callback(&hba)==(busy&&(s==RPM_SUSPENDING||s==RPM_RESUMING)));
    }
    puts("PASS 512 link resets with injected errors and 8 PM status combinations");
}
static void test_runtime_resume(void) {
    for(int n=1;n<=16;n++) for(int h8=0;h8<2;h8++) {
        init();
        struct request_queue q={.dev=&sd.sdev_gendev,.rpm_status=RPM_SUSPENDED,.pm_only=1};
        hba.uic_link_state=h8?LINK_H8:LINK_ACTIVE;
        hba.clk_gating.active_reqs=1;
        hba.clk_gating.is_suspended=true;
        for (int i=0;i<=n;i++) {
            int err=(i<n)?-EIO:0;
            early_resume_error=h8?0:err;
            h8_error=reset_error=h8?err:0;
            blk_pre_runtime_resume(&q);
            assert(q.rpm_status==(i?RPM_ACTIVE:RPM_RESUMING));
            assert(__ufshcd_wl_resume(&hba,UFS_RUNTIME_PM)==err);
            blk_post_runtime_resume(&q);
            assert(!q.pm_only && !q.queue_lock && q.rpm_status==RPM_ACTIVE);
            assert(hba.clk_gating.active_reqs==(err!=0));
            assert(hba.clk_gating.is_suspended==(err!=0));
            assert(!hba.pm_op_in_progress);
        }
    }
    puts("PASS 32 failed runtime-resume retry sequences, balanced clock holds and queue pm_only");
}
static void test_scsi_eh(void) {
    for(int skip=0;skip<2;skip++) for(int fail=0;fail<2;fail++) for(int route=0;route<2;route++) {
        init();
        shost.eh_noresume=skip;
        shost.host_failed=1;
        pm_failure=fail?-EBUSY:0;
        transport.eh_strategy_handler=route?scsi_unjam_host:NULL;
        assert(!scsi_error_handler(&shost));
        assert(pm_get==!skip && pm_put==(!skip && !fail));
        assert(eh_count==(skip || !fail));
    }
    puts("PASS 8 SCSI EH get/put sequences including eh_noresume changes");
}
static void test_mcq(void) {
    for(u32 first=0;first<8;first++) for(unsigned int mask=0;mask<256;mask++) {
        init();
        struct ufs_hw_queue q={.max_entries=8,.head=first};
        for(int j=0;j<8;j++) q.cq[j].command_desc_base_addr=mask&(1u<<j)?(u32)j+1:0;
        ufshcd_mcq_compl_all_cqes_lock(&hba,&q);
        assert(q.head==first && !q.cq_lock);
        assert(completions==__builtin_popcount(mask));
        ufshcd_mcq_compl_all_cqes_lock(&hba,&q);
        assert(completions==__builtin_popcount(mask));
        for(int j=0;j<8;j++) assert(!q.cq[j].command_desc_base_addr);
    }
    puts("PASS 2048 MCQ wrap/empty/replay layouts without host register access");
}
static void test_timeout_during_suspend(void) {
    for (int busy=0;busy<2;busy++) {
        init();
        struct scsi_cmnd cmd={.device=&sd};
        hba.system_suspending=true;
        shost.host_failed=busy;
        assert(ufshcd_eh_timed_out(&cmd)==(busy?SCSI_EH_RESET_TIMER:SCSI_EH_DONE));
        assert(reset_calls==1);
    }
    puts("PASS 2 timeout routes while system suspend is in progress");
}
static void test_system_suspend(void) {
    int failed=0;
    const int errors[]={0,-EIO,1,-EBUSY};
    for(int shutdown=0;shutdown<2;shutdown++) for(int suspended=0;suspended<2;suspended++)
    for (int idx=0;idx<4;idx++) {
        init();
        struct device *dev=&sd.sdev_gendev;
        dev->power.runtime_status=suspended?RPM_SUSPENDED:RPM_ACTIVE;
        wl_suspend_error=errors[idx];
        int rc=shutdown?ufshcd_wl_poweroff(dev):ufshcd_wl_suspend(dev);
        assert(last_pm==(suspended?UFS_RUNTIME_PM:(shutdown?UFS_SHUTDOWN_PM:UFS_SYSTEM_PM)));
        assert(rc==(suspended?0:(errors[idx]>0?-EBUSY:errors[idx])));
        if(!rc) {
            assert(hba.is_sys_suspended && !hba.host_sem && hba.system_suspending);
            assert(ufshcd_wl_resume(dev)==0);
        }
        assert(hba.host_sem==1 && !hba.is_sys_suspended);
        assert(!hba.clk_gating.active_reqs && !hba.clk_gating.is_suspended);
        struct scsi_cmnd cmd={.device=&sd};
        enum scsi_timeout_action state=ufshcd_eh_timed_out(&cmd);
        if(hba.system_suspending || state!=SCSI_EH_NOT_HANDLED || reset_calls) {
            fprintf(stderr,"FAIL %s input=%d rc=%d stale=%d unexpected link resets=%d\n",
                    shutdown?"poweroff":"suspend",errors[idx],rc,hba.system_suspending,reset_calls);
            ++failed;
        }
    }
    assert(!failed);
    puts("PASS 16 suspend/poweroff/rollback cases and timeout routing after return");
}
int main(void) {
    setbuf(stdout,NULL);
    test_recovery();
    test_runtime_resume();
    test_scsi_eh();
    test_mcq();
    test_timeout_during_suspend();
    test_system_suspend();
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('kernel', type=Path, nargs='?', default=Path(__file__).resolve().parents[3])
    parser.add_argument('--ufshcd', type=Path)
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    core = args.kernel / 'drivers/ufs/core'
    sources = [
        (args.ufshcd or core/'ufshcd.c', [
            'ufshcd_link_recovery', 'ufshcd_in_wl_rpm_callback',
            '__ufshcd_wl_resume', 'ufshcd_wl_system_suspend',
            'ufshcd_wl_suspend', 'ufshcd_wl_poweroff', 'ufshcd_wl_resume',
            'ufshcd_eh_timed_out']),
        (args.kernel/'block/blk-pm.c', ['blk_pre_runtime_resume', 'blk_post_runtime_resume']),
        (args.kernel/'drivers/scsi/scsi_error.c', ['scsi_error_handler']),
        (core/'ufs-mcq.c', ['ufshcd_mcq_compl_cqe','ufshcd_mcq_compl_all_cqes_lock'])]
    bodies = []
    for source, names in sources:
        text = source.read_text()
        bodies.extend(function(text, n) for n in names)
    with tempfile.TemporaryDirectory(prefix='sm8850-ufs-') as folder:
        root = Path(folder)
        cfile, exe = root/'callbacks.c', root/'callbacks'
        cfile.write_text(PREFIX + '\n'.join(bodies) + SUFFIX)
        subprocess.run([args.cc, '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-fsanitize=undefined',
                        '-fno-sanitize-recover=all', str(cfile), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], cwd=root, check=True, timeout=10)


if __name__ == '__main__':
    main()
