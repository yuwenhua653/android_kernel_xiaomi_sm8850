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
#define wait_event_interruptible(q,c) 1
/* DRIVER FUNCTIONS */
int main(void)
{
 struct fp_device d={.ipc_events=1};
 struct inode i={2};struct dentry dent={&i};
 struct file f={.private_data=&d,.f_path.dentry=&dent,.f_flags=O_NONBLOCK};
 int event=0;loff_t pos=0;
 assert(fp_read(&f,(void *)&event,4,&pos)==4 && event==3 && !d.ipc_events);
 assert(fp_read(&f,(void *)&event,4,&pos)==-EAGAIN);
 d.ipc_events=1;fault=1;
 assert(fp_read(&f,(void *)&event,4,&pos)==-EFAULT && !d.ipc_events_mutex);
 assert(fp_read(&f,(void *)&event,1,&pos)==-EINVAL);
 puts("PASS fingerprint IPC byte count, empty FIFO, undersized read and copy failure");
}
