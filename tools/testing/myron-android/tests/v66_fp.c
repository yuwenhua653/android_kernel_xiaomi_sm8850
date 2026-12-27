/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#define guard(x) (void)
#define mutex_lock(p) assert(!(*(p))++)
#define mutex_unlock(p) assert((*(p))-- == 1)
#define READ_ONCE(x) (x)
#define smp_load_acquire(x) (*(x))
#define msecs_to_jiffies(x) (x)
#define wait_event_interruptible_timeout(w,cond,t) ((cond) ? 1 : wait_probe(t))
#define IRQF_TRIGGER_RISING 1
#define IRQF_ONESHOT 2
#define fp_irq 1
#define FP_IOC_REQUEST_RESOURCE 0x6725
#define FP_IOC_RELEASE_RESOURCE 0x6726
#define FP_IOC_ENABLE_IRQ 0x6703
#define FP_IOC_DISABLE_IRQ 0x6704
typedef unsigned char u8;
#define FP_IOC_INIT 0x80016700
#define FP_IOC_EXIT 0x6701
#define WRITE_ONCE(x,y) ((x)=(y))
#define __user
#define file_inode(f) (f)
#define iminor(f) ((f)->minor)
#define MINOR_NUM_MIFP 0
#define copy_to_user(ptr,src,len) (*(u8 *)(ptr)=*(src),0)
struct file { int minor; };
static int device_list_lock, fp_display_lock, live;
struct fp_device {
 bool ready, irq_request, fb_black, wait_finger_down, panel_notified;
 int irq_enabled, irq_gpio, irq_num, device_available, fp_netlink_enabled, fp_netlink_num;
};
static struct fp_device fp;
static bool fp_publishing;
static int fp_irq_lock, delay, gpio_error, irq_error, installs, frees, enabled;
static struct file *fp_irq_owner, *fp_session_owner;
static bool fp_irq_wake;
#define disable_irq_wake(n) 0
static int wait_probe(int timeout) {
 assert(timeout==1000);
 if (delay>0) fp.ready=true;
 return delay;
}
static int gpio_direction_input(int n) { return gpio_error; }
static int request_threaded_irq(int n, void *fn,int thread,int flags,const char *name,struct fp_device *d) {
 assert(n==7 && !d->irq_request && !enabled && flags==3);
 if (irq_error) return irq_error;
 enabled=1; installs++; return 0;
}
static void free_irq(int n,struct fp_device *d) { assert(!enabled && d->irq_request); frees++; }
static void fp_disable_irq(struct fp_device *d) { assert(d->irq_request); if (d->irq_enabled) { assert(enabled); enabled=d->irq_enabled=0; } }
static void fp_enable_irq(struct fp_device *d) { assert(d->irq_request); if (!d->irq_enabled) { assert(!enabled); enabled=d->irq_enabled=1; } }
static int fp_netlink_init(struct fp_device *d) { live=1; return 0; }
static int fp_netlink_destroy(struct fp_device *d) { live=0; return 0; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct file owner={0}, probe={0}, id={1};
 u8 route=0; fp.fp_netlink_num=25;
 assert(fp_wait_for_probe()==-ENODEV);
 fp_publishing=true; delay=-EINTR; assert(fp_wait_for_probe()==-EINTR);
 delay=0; assert(fp_wait_for_probe()==-ENODEV);
 delay=1; assert(!fp_wait_for_probe());
 fp_publishing=false; fp.irq_num=7;
 assert(!fp_irq_control(&fp,0x6704,&owner) && !enabled);
 gpio_error=-EINVAL; assert(fp_irq_control(&fp,0x6725,&owner)==-EINVAL);
 gpio_error=0; irq_error=-EBUSY; assert(fp_irq_control(&fp,0x6725,&owner)==-EBUSY && !fp.irq_request);
 irq_error=0;
 for(int i=0;i<3;i++) {
  assert(!fp_irq_control(&fp,0x6725,&owner) && enabled && fp.irq_enabled);
  assert(!fp_irq_control(&fp,0x6725,&owner) && installs==i+1);
  assert(fp_irq_control(&fp,0x6725,&probe)==-EBUSY);
  assert(!fp_session_control(&fp,&owner,FP_IOC_INIT,(unsigned long)&route) && route==25 && live);
  assert(fp_session_control(&fp,&id,0x6725,0)==-ENOTTY);
  assert(fp_session_control(&fp,&probe,0x6704,0)==-EBUSY && enabled);
  assert(fp_session_control(&fp,&probe,FP_IOC_EXIT,0)==-EBUSY && live && enabled);
  assert(!fp_session_control(&fp,&owner,FP_IOC_EXIT,0) && !live && !fp.device_available);
  assert(!fp_session_control(&fp,&owner,FP_IOC_INIT,(unsigned long)&route) && fp.device_available);
  assert(!fp_irq_control(&fp,0x6704,&owner) && !enabled);
  assert(!fp_irq_control(&fp,0x6703,&owner) && enabled);
  assert(!fp_irq_control(&fp,0x6726,&probe) && enabled && fp.irq_request);
  assert(!fp_irq_control(&fp,0x6726,i==2 ? NULL : &owner) && !enabled && !fp.irq_request);
  fp_end_session(&fp); assert(!live && !fp.device_available && !fp.fp_netlink_enabled);
 }
 assert(installs==3 && frees==3 && !fp_irq_owner);
 puts("PASS fingerprint probe readiness, IRQ setup faults, disable/init/enable and HAL reopen");
}
