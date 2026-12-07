// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#define GFP_KERNEL 0
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
struct device_node { const char *name; bool available; int refs; };
struct device { struct device_node *of_node; };
struct snd_soc_dai_link_component {
	const char *name, *dai_name; struct device_node *of_node;
};
struct snd_soc_dai_link {
	struct snd_soc_dai_link_component *cpus, *codecs, *platforms;
	unsigned int num_cpus, num_codecs, num_platforms;
};
static struct device_node lpass={"lpass-cdc",true}, disabled={"wcd939x_codec",false};
static struct device_node *mapped[]={&lpass,&disabled};
static void *allocated[32];
static struct device_node *refs[32];
static unsigned int na,nr;
static bool fail_alloc, fail_ref, missing;
static void *devm_kmemdup(struct device *dev, const void *p, size_t n, int gfp)
{ if (fail_alloc) return NULL; void *q=malloc(n); assert(q); memcpy(q,p,n); allocated[na++]=q; return q; }
static int of_property_match_string(struct device_node *np,const char *key,const char *name)
{ for (int i=0;i<2;i++) if(!strcmp(mapped[i]->name,name)) return i; return -ENODATA; }
static struct device_node *of_parse_phandle(struct device_node *np,const char *p,int i)
{ if(missing) return NULL; mapped[i]->refs++; return mapped[i]; }
static void of_node_put(void *p) { struct device_node *n=p; assert(n->refs>0); n->refs--; }
static int devm_add_action_or_reset(struct device *d,void (*fn)(void *),void *p)
{ if(fail_ref) {fn(p); return -ENOMEM;} refs[nr++]=p; return 0; }
static bool of_device_is_available(struct device_node *p) { return p->available; }
static void cleanup(void) { while(nr) of_node_put(refs[--nr]); while(na) free(allocated[--na]); }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device d={};
	struct snd_soc_dai_link_component c[]={
		{.name="lpass-cdc",.dai_name="rx_macro_rx1"},
		{.name="wcd939x_codec",.dai_name="wcd939x_cdc"},
		{.name="wcd937x_codec",.dai_name="wcd937x_cdc"}};
	struct snd_soc_dai_link_component cpu={.name="cpu"}, platform={.name="platform"};
	struct snd_soc_dai_link template={.codecs=c,.num_codecs=3,.cpus=&cpu,
		.num_cpus=1,.platforms=&platform,.num_platforms=1};
	for(int i=0;i<3;i++) {
		struct snd_soc_dai_link card=template;
		assert(!msm_audio_clone_link_components(&d,&card));
		assert(card.codecs!=c && card.cpus!=&cpu && card.platforms!=&platform);
		assert(!msm_resolve_link_codecs(&d,&card));
		assert(card.num_codecs==1 && card.codecs[0].of_node==&lpass);
		assert(!card.codecs[0].name && !strcmp(card.codecs[0].dai_name,"rx_macro_rx1"));
		assert(c[0].name && c[1].name && !c[0].of_node && !c[1].of_node);
		cleanup(); assert(!lpass.refs && !disabled.refs);
	}
	struct snd_soc_dai_link card=template;
	assert(!msm_audio_clone_link_components(&d,&card));
	missing=true; assert(msm_resolve_link_codecs(&d,&card)==-EINVAL); missing=false; cleanup();
	card=template; assert(!msm_audio_clone_link_components(&d,&card));
	fail_ref=true; assert(msm_resolve_link_codecs(&d,&card)==-ENOMEM); fail_ref=false; cleanup();
	assert(!lpass.refs);
	struct snd_soc_dai_link_component named={.name="btfmcodec_dev",.dai_name="btaudio_rx"};
	card=(struct snd_soc_dai_link){.codecs=&named,.num_codecs=1};
	assert(!msm_resolve_link_codecs(&d,&card) && card.num_codecs==1 && named.name);
	struct snd_soc_dai_link_component off={.of_node=&disabled,.dai_name="wcd939x_cdc"};
	card=(struct snd_soc_dai_link){.codecs=&off,.num_codecs=1};
	assert(msm_resolve_link_codecs(&d,&card)==-ENODEV);
	card=template; fail_alloc=true;
	assert(msm_audio_clone_link_components(&d,&card)==-ENOMEM);
	puts("PASS ASoC private DAI arrays, disabled codec selection, named BTFM, deferred probe references and allocation failure");
}
