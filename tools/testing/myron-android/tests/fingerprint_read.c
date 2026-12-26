/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <fcntl.h>
#define __user
#define ERESTARTSYS 512
#define MINOR_NUM_IPC 2
#define FUNC_ENTRY() ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err(...) ((void)0)
#define pr_warn(...) ((void)0)
struct ipc_event { int ev; };
typedef int wait_queue_head_t;
struct fp_device { int ipc_events_mutex, ipc_events, read_wait_queue_ipc; };
struct inode { int minor; };
struct dentry { struct inode *d_inode; };
struct file { void *private_data; struct { struct dentry *dentry; } f_path; int f_flags; };
#define iminor(i) ((i)->minor)
#define mutex_lock(p) assert(!(*(p))++)
#define mutex_unlock(p) assert((*(p))--==1)
static int fault;
static int get_events_fifo_len_locked(struct fp_device *d,int m) { return d->ipc_events; }
static int kfifo_get(int *fifo,struct ipc_event *e) { if(!*fifo)return 0;(*fifo)--;e->ev=3;return 1; }
static size_t copy_to_user(void *dst,const void *src,size_t n) { if(fault)return n;memcpy(dst,src,n);return 0; }
/* Simulate a wake, another reader winning, then a second real event. */
static int wakes, interrupted;
static int wait_ipc(struct fp_device *d)
{
 assert(!d->ipc_events_mutex);
 if (interrupted) return 1;
 assert(++wakes <= 2);
 d->ipc_events = wakes == 2;
 return 0;
}
#define wait_event_interruptible(q,c) ((c) ? 0 : wait_ipc(fp_dev))
/* DRIVER FUNCTIONS */
static void test_vendor_info(void)
{
 const char vendor[] = "P11U_n2_132_431\0unrelated DT bytes";
 const char expected[30] = "P11U_n2_132_431";
 const char full[] = "012345678901234567890123456789EXTRA";
 char out[31];
 memset(out, '!', sizeof(out));
 assert(fp_copy_vendor_info(out, vendor) == 0);
 assert(!memcmp(out, expected, 30) && out[30] == '!');
 assert(fp_copy_vendor_info(out, full) == 0);
 assert(!memcmp(out, full, 30) && out[30] == '!');
 assert(fp_copy_vendor_info(out, NULL) == -ENODEV);
 fault = 1;
 assert(fp_copy_vendor_info(out, vendor) == -EFAULT);
 fault = 0;
 puts("PASS fingerprint vendor 30-byte ABI, padding, bounds and copy failure");
}
int main(void)
{
 struct fp_device d={.ipc_events=1};
 struct inode i={2};struct dentry dent={&i};
 struct file f={.private_data=&d,.f_path.dentry=&dent,.f_flags=O_NONBLOCK};
 int event=0;loff_t pos=0;
 test_vendor_info();
 assert(fp_read(&f,(void *)&event,4,&pos)==0 && event==3 && !d.ipc_events);
 assert(fp_read(&f,(void *)&event,4,&pos)==-EAGAIN);
 d.ipc_events=1;fault=1;
 assert(fp_read(&f,(void *)&event,4,&pos)==-EFAULT && !d.ipc_events_mutex);
 assert(fp_read(&f,(void *)&event,1,&pos)==-EINVAL);
 fault=0;f.f_flags=0;event=0;
 assert(fp_read(&f,(void *)&event,4,&pos)==0 && event==3 && wakes==2);
 assert(!d.ipc_events && !d.ipc_events_mutex);
 interrupted=1;event=42;
 assert(fp_read(&f,(void *)&event,4,&pos)==-ERESTARTSYS && event==42);
 assert(!d.ipc_events_mutex);
 puts("PASS fingerprint IPC count, empty FIFO, bounds, copy failure, race and signal");
}
