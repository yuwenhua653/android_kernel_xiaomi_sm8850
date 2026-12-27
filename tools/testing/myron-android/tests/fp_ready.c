/* SPDX-License-Identifier: GPL-2.0-only */
/* One physical GPIO on P11U. Mock transports, retain all driver transitions. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <errno.h>
#include <sys/ioctl.h>
#define __user
#define FP_ULTRA_QCOM
#define MINOR_NUM_MIFP 0
#define MINOR_NUM_MIFP_ID 1
#define MINOR_NUM_IPC 2
#define IRQF_TRIGGER_RISING 1
#define IRQF_TRIGGER_FALLING 2
#define IRQF_TRIGGER_HIGH 4
#define IRQF_ONESHOT 8
#define IRQF_NO_AUTOEN 16
#define fp_irq 1
#define qbt_ipc_irq_handler 2
#define FUNC_ENTRY()
#define pr_debug(...)
#define pr_err(...)
#define smp_load_acquire(x) (*(x))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define wait_event_interruptible_timeout(w,c,t) ((c) ? 1 : 0)
#define file_inode(f) ((f)->inode)
#define iminor(i) ((i)->minor)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define list_for_each_entry(d,l,m) for ((d)=&fp; (d); (d)=NULL)
#define nonseekable_open(...)
#define queue_delayed_work(...)
#define cancel_delayed_work_sync(...)
#define atomic_read(p) (*(p))
#define atomic_inc(p) (++*(p))
#define atomic_inc_return(p) (++*(p))
#define atomic_dec_and_test(p) (!--*(p))
#define atomic_xchg(p,v) ({ int prev=*(p); *(p)=(v); prev; })
#define mutex_lock(p) assert(!(*(p))++)
#define mutex_unlock(p) assert((*(p))-- == 1)
#define mutex_trylock(p) ((*(p)) ? 0 : (++*(p), 1))
static void unlock(int **p) { mutex_unlock(*p); }
#define guard(x) int *locked __attribute__((cleanup(unlock))) = lock_it
static int *lock_it(int *p) { mutex_lock(p); return p; }
typedef uint8_t u8;
typedef int pm_message_t;
struct platform_device { int id; };
struct inode { int minor, i_rdev; int *i_cdev; };
struct file { struct inode *inode; void *private_data; };
struct fp_device {
	int devt, fpid_cdev, qbt_ipc_cdev, ipc_available, ipc_events_mutex, ipc_events;
	int screen_state_wq, screen_state_dw, panel_retries, wakelock_acquired;
	int irq_gpio, irq_num, fp_netlink_num;
	bool ready, irq_request, irq_enabled, fp_netlink_enabled, device_available;
	bool fb_black, panel_notified, wait_finger_down, intr1_trigger_high;
	struct { int gpio, irq; bool work_init, irq_enabled, work; } fw_ipc;
};
static struct fp_device fp;
static unsigned int fp_open_count;
static bool fp_publishing, active, live, mask, awake, fail_copy;
static int device_list_lock, fp_display_lock, fp_irq_lock, fail_gpio, fail_enable;
static int wake_depth, off_calls, copies, closes, fail_disable;
#define copy_to_user(p,s,n) (copies++, fail_copy ? 1 : (*(u8 *)(p)=*(s),0))
#define INIT_WORK(p,f) (*(p)=false)
#define cancel_work_sync(p) atomic_xchg(p,0)
#define kfifo_reset(p) do { assert(device_list_lock && fp.ipc_events_mutex); *(p)=0; } while (0)
static int fp_netlink_init(struct fp_device *d) { live=true; return 0; }
static void fp_netlink_destroy(struct fp_device *d) { if (live) closes++; live=false; }
static int gpio_direction_input(int gpio) { assert(gpio==99); return fail_gpio; }
static int request_threaded_irq(int irq, void *top, int fn, unsigned long flags,
				const char *name, struct fp_device *d)
{
	assert(device_list_lock && irq==77 && !top && d==&fp);
	if (active) return -EBUSY;
	if (fn == 2)
		assert(flags == (IRQF_ONESHOT | IRQF_NO_AUTOEN |
				 (d->intr1_trigger_high ? IRQF_TRIGGER_HIGH : IRQF_TRIGGER_FALLING)));
	else
		assert(fn == 1 && flags == (IRQF_ONESHOT | IRQF_TRIGGER_RISING));
	active=true;
	mask=!!(flags & IRQF_NO_AUTOEN);
	return 0;
}
static void disable_irq(int n) { assert(n==77 && active && !mask); mask=true; }
static void enable_irq(int n) { assert(n==77 && active && mask); mask=false; }
static void fp_enable_irq(struct fp_device *d) { if (!d->irq_enabled) enable_irq(d->irq_num); d->irq_enabled=true; }
static void fp_disable_irq(struct fp_device *d) { if (d->irq_enabled) disable_irq(d->irq_num); d->irq_enabled=false; }
static void free_irq(int irq, struct fp_device *d)
{
	assert(device_list_lock && active && mask && irq==77 && !wake_depth);
	active=false;
}
static int enable_irq_wake(int irq)
{
	assert(device_list_lock && active && !mask && !wake_depth);
	if (fail_enable) return fail_enable;
	wake_depth++;
	return 0;
}
static int disable_irq_wake(int irq)
{
	assert(device_list_lock && wake_depth==1 && active);
	off_calls++;
	if (fail_disable) return fail_disable;
	wake_depth--;
	return 0;
}
static void fp_acquire_stay_wake(struct fp_device *d) { awake=true; }
static void fp_release_stay_wake(struct fp_device *d) { awake=false; }

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

static void pm(void)
{
	const int old = off_calls;
	fail_enable=-EINVAL;
	assert(!fp_suspend(NULL,0) && !wake_depth);
	assert(!fp_resume(NULL) && off_calls==old);
	fail_enable=0;
	assert(!fp_suspend(NULL,0) && wake_depth==1);
	assert(!fp_suspend(NULL,0) && wake_depth==1);
	fail_disable=-EIO;
	assert(!fp_resume(NULL) && wake_depth==1);
	fail_disable=0;
	assert(!fp_resume(NULL) && !wake_depth && off_calls==old+2);
	assert(!fp_resume(NULL) && off_calls==old+2);
}

int main(void)
{
	struct inode main_node={.i_rdev=200}, ipc_node={.minor=2,.i_cdev=&fp.qbt_ipc_cdev};
	struct file a={&main_node}, b={&main_node}, c={&ipc_node}, next={&ipc_node};
	u8 route=0;
	unsigned long arg=(unsigned long)&route;

	fp.devt=200;
	fp.fp_netlink_num=25;
	fp.irq_gpio=fp.fw_ipc.gpio=99;
	fp.irq_num=fp.fw_ipc.irq=77;
	fp.ipc_available=1;
	assert(fp_open(&main_node,&a)==-ENODEV);
	fp.ready=true;
	assert(!fp_open(&main_node,&a) && !fp_open(&main_node,&b));
	fail_copy=true;
	assert(fp_session_control(&fp,&a,FP_IOC_INIT,arg)==-EFAULT && !live);
	fail_copy=false;
	assert(!fp_session_control(&fp,&a,FP_IOC_INIT,arg) && route==25 && live);
	assert(fp_session_control(&fp,&b,FP_IOC_INIT,arg)==-EBUSY);
	assert(fp_session_control(&fp,&b,FP_IOC_EXIT,0)==-EBUSY && live);
	assert(fp_session_control(&fp,&b,FP_IOC_REQUEST_RESOURCE,0)==-EBUSY && !active);
	assert(!fp_release(&main_node,&a) && !live && !fp_session_owner && fp_open_count==1);
	assert(!fp_session_control(&fp,&b,FP_IOC_INIT,arg) && live);
	assert(!fp_session_control(&fp,&b,FP_IOC_REQUEST_RESOURCE,0) && active && !mask);
	pm();
	assert(fp_ipc_control(&fp,&b,FP_IOC_REQUEST_IPC)==-EBUSY && !fp.fw_ipc.work_init);
	assert(!fp_suspend(NULL,0) && wake_depth==1);
	assert(!fp_session_control(&fp,&b,FP_IOC_RELEASE_RESOURCE,0) && !active);
	assert(!fp_resume(NULL) && !wake_depth);
	assert(!fp_open(&main_node,&a));
	assert(!fp_release(&main_node,&b) && !live && !fp_session_owner);
	assert(!fp_session_control(&fp,&a,FP_IOC_INIT,arg) && live);
	puts("PASS mi_fp INIT before IRQ, failed copy, auxiliary fd, close and takeover");

	fail_gpio=-EIO;
	assert(fp_ipc_control(&fp,&a,FP_IOC_REQUEST_IPC)==-EIO && !active);
	fail_gpio=0;
	assert(!fp_ipc_control(&fp,&a,FP_IOC_REQUEST_IPC) && active && mask);
	assert(!fp_release(&main_node,&a) && !active && !fp_ipc_owner);
	assert(!fp_open(&main_node,&a));
	assert(!fp_open(&ipc_node,&c) && !fp.ipc_available);
	assert(fp_open(&ipc_node,&next)==-EBUSY && !next.private_data);
	assert(!fp_ipc_control(&fp,&a,FP_IOC_REQUEST_IPC) && mask);
	assert(!fp_ipc_control(&fp,&c,QBT_ENABLE_IPC) && !mask);
	assert(!fp_ipc_control(&fp,&c,QBT_ENABLE_IPC) && !mask);
	pm();
	assert(!fp_release(&main_node,&a) && active && !fp_ipc_owner);
	assert(!fp_suspend(NULL,0) && wake_depth==1);
	fp.ipc_events=2;
	fp.fw_ipc.work=true;
	awake=true;
	assert(!fp_release(&ipc_node,&c) && !active && !fp.ipc_events && fp.ipc_available);
	assert(!fp_resume(NULL) && !wake_depth);
	assert(!awake && !fp.fw_ipc.work);
	assert(!fp_open(&ipc_node,&next));
	fp.intr1_trigger_high=true;
	assert(!fp_ipc_control(&fp,&next,FP_IOC_REQUEST_IPC) && mask);
	assert(!fp_ipc_control(&fp,&next,QBT_ACQUIRE_WAKELOCK));
	assert(!fp_ipc_control(&fp,&next,QBT_ACQUIRE_WAKELOCK));
	assert(!fp_ipc_control(&fp,&next,QBT_RELEASE_WAKELOCK) && awake);
	assert(!fp_release(&ipc_node,&next) && !active && !awake && fp.ipc_available);
	assert(!fp_open_count && !device_list_lock && !fp_irq_lock && !fp_display_lock);
	puts("PASS mi_fp GPIO99 exclusion, IPC handoff, FIFO flush and balanced wake failures");
}
