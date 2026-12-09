/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <linux/list.h>
#define GFP_KERNEL 0
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define IS_ERR_OR_NULL(p) (!(p)||IS_ERR(p))
#define PTR_ERR(p) ((intptr_t)(p))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
struct dentry { int dummy; };
struct mca_debugfs_attr_info { const char *file; int mode; };
struct mca_debugfs_attr_data { struct mca_debugfs_attr_info *attr_info;void *private; };
struct mca_debugfs_group {
 struct list_head node;struct dentry *dir;struct mca_debugfs_attr_data *attrs;char *name;void *owner;
};
static LIST_HEAD(mca_debugfs_groups);
static struct dentry root,dir,file;
static struct dentry *g_mca_dbg_dir=&root;
static int g_mca_debugfs_dir_lock,mca_debugfs_template_fops,live,creates,removes,fail_file,fail_dir;
static void mutex_lock(int *l) { assert(!(*l)++); }
static void mutex_unlock(int *l) { assert((*l)--==1); }
static void *kzalloc(size_t n,int f) { live++;return calloc(1,n); }
static void *kcalloc(size_t n,size_t size,int f) { return kzalloc(n*size,f); }
static char *kstrdup(const char *s,int f) { live++;return strdup(s); }
static void kfree(void *p) { if(p){live--;free(p);} }
static struct dentry *debugfs_create_dir(const char *n,struct dentry *d)
{ return fail_dir?ERR_PTR(-EIO):&dir; }
static struct dentry *debugfs_create_file(const char *n,int mode,struct dentry *d,void *data,void *ops)
{ creates++;return creates==fail_file?ERR_PTR(-ENOMEM):&file; }
static void debugfs_remove_recursive(struct dentry *d) { assert(d==&dir);removes++; }
/* DRIVER FUNCTIONS */
int main(void)
{
 int a,b;struct mca_debugfs_attr_info attrs[2]={{"a",0644},{"b",0644}};
 fail_file=2;
 assert(mca_debugfs_create_group("charge",attrs,2,&a)==-ENOMEM);
 assert(removes==1 && !live && list_empty(&mca_debugfs_groups));
 fail_file=0;fail_dir=1;
 assert(mca_debugfs_create_group("charge",attrs,2,&a)==-EIO && !live);
 fail_dir=0;
 assert(!mca_debugfs_create_group("charge",attrs,2,&a) && live==3);
 assert(mca_debugfs_create_group("charge",attrs,2,&b)==-EEXIST && live==3);
 assert(mca_debugfs_remove_group("charge",&b)==-ENOENT && live==3 && removes==1);
 assert(!mca_debugfs_remove_group("charge",&a) && !live && removes==2);
 assert(mca_debugfs_remove_group("charge",&a)==-ENOENT);
 assert(!mca_debugfs_create_group("charge",attrs,2,&b));
 assert(!mca_debugfs_remove_group("charge",&b) && !live);
 puts("PASS charge debugfs: partial creation cleanup, error pointers, duplicate/stale owner and clean recreation");
}
