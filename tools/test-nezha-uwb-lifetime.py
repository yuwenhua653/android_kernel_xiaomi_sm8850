#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the kernel module's endpoint registry and removal with held files."""
import os
import re
import subprocess
import tempfile
from pathlib import Path

source = (Path(__file__).resolve().parents[2] / "sm8850-modules/qcom/opensource/bt-kernel/spi/spi_cnss_proto.c").read_text()


def function(name):
    match = re.search(r"^static (?:int|void) " + name + r"\([^;{]*\)\s*\{", source, re.M)
    assert match, name
    return source[match.start():source.index("\n}", match.end()) + 2]


model = r"""
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define MAX_DEV 2
#define UWB_MINOR_DEV_NUM 1
#define CONFIG_SLEEP
#define CONFIG_AGGRESSIVE_SLEEP
#define THIS_MODULE 1
#define READ_ONCE(x) __atomic_load_n(&(x),__ATOMIC_ACQUIRE)
#define xchg(p,n) __atomic_exchange_n(p,n,__ATOMIC_ACQ_REL)
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
struct mutex {pthread_mutex_t real;};
struct rwsem {pthread_rwlock_t real;};
static struct mutex *take_mutex(struct mutex *m){assert(!pthread_mutex_lock(&m->real));return m;}
static void drop_mutex(struct mutex **m){assert(!pthread_mutex_unlock(&(*m)->real));}
static struct rwsem *take_rwsem_read(struct rwsem *s){assert(!pthread_rwlock_rdlock(&s->real));return s;}
static struct rwsem *take_rwsem_write(struct rwsem *s){assert(!pthread_rwlock_wrlock(&s->real));return s;}
static void drop_rwsem_read(struct rwsem **s){assert(!pthread_rwlock_unlock(&(*s)->real));}
#define drop_rwsem_write drop_rwsem_read
#define guard(k) __attribute__((cleanup(drop_##k))) __auto_type lock_##k=take_##k
#define scoped_guard(k,p) for(bool more=true;more;more=false) for(guard(k)(p);more;more=false)
struct cdev { int owner,kobj; int *ops; };
struct class {int n;}; struct device {int n;};
struct spi_cnss_chrdev {unsigned spidev,nodes;struct cdev *cdev;struct class *spi_cnss_class;};
struct spi_cnss_user {unsigned id;int readq,readwq;};
struct kref {int refs;};
struct spi_cnss_priv {
    struct kref ref;struct rwsem io_lock;bool stopping;
    struct spi_cnss_chrdev chrdev;struct spi_cnss_user user[MAX_DEV];
    int dev,irq,kwriter,kreader,client_sleep_timer,sleep_wq,bh_work_wq,sleep_work,bh_work,client_init,ipc;
    void *client_irq_buf;
};
struct spi_device {struct spi_cnss_priv *drv;};
struct inode {unsigned minor;struct cdev *i_cdev;};
struct file {struct spi_cnss_user *private_data;};
static struct mutex spi_cnss_bind_lock={PTHREAD_MUTEX_INITIALIZER};
static struct spi_cnss_priv *spi_cnss_live;
static int spi_cnss_fops,fail,regions,classes,cdevs,published,calls,opens,closes,put_count,irq_stops,worker_stops;
static int wakeups,flushes,frees;
static struct cdev cdev_storage;static struct class cls;static struct device node;
static int alloc_chrdev_region(unsigned *v,int minor,int count,const char *name) {
    assert(!minor && count==2);if(fail==1)return -ENOSPC;*v=256;regions++;return 0;
}
static void unregister_chrdev_region(unsigned v,int count){assert(v==256 && count==2 && regions==1);regions--;}
static struct class *class_create(const char *name){if(fail==2)return ERR_PTR(-ENOMEM);classes++;return &cls;}
static void class_destroy(struct class *c){assert(c==&cls && classes==1 && !published);classes--;}
static struct cdev *cdev_alloc(void){if(fail==3)return NULL;cdevs++;return &cdev_storage;}
static int cdev_add(struct cdev *c,unsigned v,int count){assert(count==2);return fail==4?-EBUSY:0;}
static void kobject_put(int *obj){assert(cdevs==1);cdevs--;}
static void cdev_del(struct cdev *c){assert(cdevs==1 && !published);cdevs--;}
static struct device *device_create(struct class *c,void *d,unsigned dev,void *data,const char *fmt,const char *name){
    unsigned minor=dev-256;assert(minor<2 && !strcmp(name,minor?"spiuwb":"spibt"));
    if(fail==5+minor)return ERR_PTR(-ENODEV);published++;return &node;
}
static void device_destroy(struct class *c,unsigned dev){assert(dev==256+published-1);published--;}
#define spi_get_drvdata(s) ((s)->drv)
#define spi_set_drvdata(s,p) ((s)->drv=(p))
#define iminor(i) ((i)->minor)
static void kref_get(struct kref *r){assert(r->refs>0);r->refs++;}
static void spi_cnss_put(void *p){struct spi_cnss_priv *d=p;assert(d->ref.refs>0);d->ref.refs--;put_count++;}
static int spi_cnss_open_user(struct spi_cnss_priv *d,int minor,struct file *f){
    opens++;if(fail==7)return -EIO;f->private_data=&d->user[minor];return 0;
}
static void spi_cnss_close_user(struct spi_cnss_priv *d,struct spi_cnss_user *u){closes++;}
static pthread_mutex_t wait_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static atomic_bool reading;
static void wake_up_all(int *q){pthread_mutex_lock(&wait_lock);wakeups++;pthread_cond_broadcast(&changed);pthread_mutex_unlock(&wait_lock);}
static void pm_runtime_disable(int d){calls++;}
static void devm_free_irq(int d,int irq,struct spi_cnss_priv *p){assert(!atomic_load(&reading));irq_stops++;}
static void timer_shutdown_sync(int *t){calls++;}
static void cancel_work_sync(int *w){flushes++;}
static void kthread_destroy_worker(int t){worker_stops++;}
static void destroy_workqueue(int w){calls++;}
static void spi_cnss_clear_fifo(struct spi_cnss_priv *d,struct spi_cnss_user *u){frees++;}
static void spi_cnss_kfree(struct spi_cnss_priv *d,void **p){*p=NULL;}
static void spi_cnss_free_allocated_memory(struct spi_cnss_priv *d){frees++;}
static void ipc_log_context_destroy(int ipc){calls++;}
"""
checks = r"""
static void *reader(void *p){
    struct spi_cnss_priv *d=p;
    guard(rwsem_read)(&d->io_lock);
    pthread_mutex_lock(&wait_lock);atomic_store(&reading,true);pthread_cond_broadcast(&changed);
    while(!READ_ONCE(d->stopping))pthread_cond_wait(&changed,&wait_lock);
    atomic_store(&reading,false);pthread_mutex_unlock(&wait_lock);return NULL;
}
int main(void) {
    for(fail=1;fail<=6;fail++){
        struct spi_cnss_priv d={0};assert(spi_cnss_create_chrdev(&d)<0);
        assert(!spi_cnss_live && !regions && !classes && !cdevs && !published);
    }
    struct spi_cnss_priv d={.ref.refs=1,.io_lock={PTHREAD_RWLOCK_INITIALIZER},.client_init=1,.ipc=1};
    d.user[1].id=1;struct spi_device spi={&d};struct inode inode={1,&cdev_storage};struct file radio={0},stale={0};
    fail=0;assert(!spi_cnss_create_chrdev(&d) && published==2);
    struct spi_cnss_priv other={0};assert(spi_cnss_create_chrdev(&other)==-EBUSY);
    inode.i_cdev=NULL;assert(spi_cnss_open(&inode,&radio)==-ENODEV);inode.i_cdev=&cdev_storage;
    fail=7;assert(spi_cnss_open(&inode,&radio)==-EIO && d.ref.refs==1);
    fail=0;assert(!spi_cnss_open(&inode,&radio) && d.ref.refs==2);
    assert(!spi_cnss_release(&inode,&radio) && closes==1 && d.ref.refs==1);
    assert(!spi_cnss_open(&inode,&stale) && d.ref.refs==2);
    pthread_t t;assert(!pthread_create(&t,NULL,reader,&d));
    pthread_mutex_lock(&wait_lock);while(!atomic_load(&reading))pthread_cond_wait(&changed,&wait_lock);pthread_mutex_unlock(&wait_lock);
    spi_cnss_remove(&spi);assert(!pthread_join(t,NULL));spi_cnss_remove(&spi);
    assert(!spi_cnss_live && !spi.drv && !regions && !classes && !cdevs && !published);
    assert(wakeups==4 && irq_stops==1 && worker_stops==2 && flushes==2 && frees==3);
    spi_cnss_put(&d);assert(d.ref.refs==1 && spi_cnss_open(&inode,&radio)==-ENODEV);
    other=(struct spi_cnss_priv){.ref.refs=1,.io_lock={PTHREAD_RWLOCK_INITIALIZER}};
    assert(!spi_cnss_create_chrdev(&other));assert(!spi_cnss_release(&inode,&stale));
    assert(!d.ref.refs && other.ref.refs==1 && closes==1);
    spi.drv=&other;spi_cnss_remove(&spi);
    printf("PASS UWB endpoint failures, remove with blocked IO, stale handles, rebind and repeated shutdown\n");
}
"""
src = "\n".join([model, *(function(name) for name in ("spi_cnss_destroy_chrdev", "spi_cnss_create_chrdev",
                                                     "spi_cnss_open", "spi_cnss_release", "spi_cnss_remove")), checks])
with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "check.c").write_text(src)
    subprocess.run([os.getenv("CC", "cc"), "-pthread", "-O1", "-g", "-fsanitize=address,undefined",
                    str(path / "check.c"), "-o", str(path / "check")], check=True)
    subprocess.run([str(path / "check")], check=True, timeout=15)
