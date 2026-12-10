// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#define EPROBE_DEFER 517
#define GFP_KERNEL 0
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) > (uintptr_t)-4096)
#define ERR_CAST(p) ((void *)(p))
#define dev_err(d,...) ((void)(d))
#define dev_err_probe(d,...) ((void)(d))
struct device_node { int unused; };
struct device { struct device_node *of_node; };
struct of_phandle_args { struct device_node *np; int args; };
struct icc_node { const char *name; };
struct icc_node_data { struct icc_node *node; unsigned int tag; };
struct icc_path { char *name; unsigned int tag; };
static struct icc_node nodes[]={{"src"},{"dst"}};
static struct icc_path *live;
static unsigned int refs, put_count, wrappers;
static bool icc_lock, fail_name, fail_path;
static void mutex_lock(bool *l) { assert(!*l); *l=true; }
static void mutex_unlock(bool *l) { assert(*l); *l=false; }
static bool of_property_present(struct device_node *n, const char *p) { (void)n; (void)p; return true; }
static int of_parse_phandle_with_args(struct device_node *n, const char *p,
	const char *c, int idx, struct of_phandle_args *a)
{ (void)p; (void)c; a->np=n; a->args=idx; return 0; }
static void of_node_put(struct device_node *n) { (void)n; }
static struct icc_node_data *of_icc_get_from_provider(struct of_phandle_args *a)
{
	struct icc_node_data *d=malloc(sizeof(*d)); assert(d);
	d->node=&nodes[a->args]; d->tag=7; wrappers++; return d;
}
static struct icc_node *node_find_by_name(const char *name)
{ for (int i=0;i<2;i++) if (!strcmp(nodes[i].name,name)) return &nodes[i]; return NULL; }
static struct icc_path *path_find(struct device *d, struct icc_node *s, struct icc_node *t)
{
	(void)d; (void)s; (void)t; assert(icc_lock && !live);
	if (fail_path) return ERR_PTR(-EINVAL);
	live=calloc(1,sizeof(*live)); assert(live); refs=2; return live;
}
static void icc_set_tag(struct icc_path *p, unsigned int tag) { p->tag=tag; }
static char *kasprintf(int gfp, const char *fmt, ...)
{ (void)gfp; (void)fmt; return fail_name ? NULL : strdup("src-dst"); }
static void icc_put(struct icc_path *p)
{
	/* Real teardown locks icc_lock and drops node request/provider references. */
	assert(!icc_lock && p==live && refs==2);
	mutex_lock(&icc_lock); refs=0; put_count++; live=NULL;
	free(p->name); free(p); mutex_unlock(&icc_lock);
}
static void kfree(void *p)
{ assert(p != (void *)live && wrappers); wrappers--; free(p); }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device_node np={0}; struct device d={&np};
	for (int dt=0;dt<2;dt++) {
		for (int failure=0;failure<3;failure++) {
			put_count=0; fail_name=failure==1; fail_path=failure==2;
			struct icc_path *p=dt ? of_icc_get_by_index(&d,0) : icc_get(&d,"src","dst");
			assert(!icc_lock && !wrappers);
			if (!failure) {
				assert(p==live && refs==2 && !put_count && !strcmp(p->name,"src-dst"));
				if (dt) assert(p->tag==7);
				icc_put(p);
			} else {
				assert(PTR_ERR(p)==(failure==1 ? -ENOMEM : -EINVAL));
				assert(put_count==(unsigned int)(failure==1));
			}
			assert(!refs && !live && !icc_lock);
		}
	}
	printf("PASS ICC path cleanup: DT/name acquisition, failed naming drops refs outside lock, failed path and successful release\n");
}
