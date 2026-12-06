// SPDX-License-Identifier: GPL-2.0-only
/* Userspace harness for the unmodified MDT parser and segment copier. */
#include <assert.h>
#include <elf.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
typedef uint64_t phys_addr_t;
struct device { int unused; };
struct firmware { size_t size; const unsigned char *data; };
struct qcom_scm_pas_metadata { int unused; };
#define PHYS_ADDR_MAX UINT64_MAX
#define SZ_4K 4096
#define QCOM_MDT_TYPE_MASK (7u << 24)
#define QCOM_MDT_TYPE_HASH (2u << 24)
#define QCOM_MDT_RELOCATABLE (1u << 27)
#define ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))
#define size_add(a,b) ((size_t)(a) + (b))
#define size_mul(a,b) ((size_t)(a) * (b))
#define dev_err(...) ((void)0)
#define EXPORT_SYMBOL_GPL(x)
#define GFP_KERNEL 0
#define kstrdup(s, f) strdup(s)
#define kmalloc(s,f) malloc(s)
#define kfree(p) free(p)
#define __free(x) __attribute__((cleanup(free_str)))
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
static void free_str(char **p) { free(*p); }
static struct firmware seg, header;
static unsigned calls;
static int expected_id;
static bool missing, want_low;
static int request_firmware_into_buf(const struct firmware **fw, const char *name,
				     struct device *d, void *buf, size_t len)
{
	FILE *fp = missing ? NULL : fopen(name, "rb");
	if (!fp) return -ENOENT;
	seg.size = fread(buf, 1, len, fp);
	assert(fgetc(fp) == EOF);
	fclose(fp);
	seg.data = buf;
	*fw = &seg;
	return 0;
}
static void release_firmware(const struct firmware *f) { assert(f == &seg); }
static int check_metadata(int id, const void *data, size_t len, bool low)
{
	assert(id == expected_id && want_low == low);
	assert(len == header.size && !memcmp(data, header.data, len));
	calls++;
	return 0;
}
static int qcom_scm_pas_init_image(int id,const void *p,size_t len,struct qcom_scm_pas_metadata *ctx)
{ return check_metadata(id,p,len,false); }
static int qcom_scm_pas_init_image_dma32(struct device *dev,int id,const void *p,size_t len,struct qcom_scm_pas_metadata *ctx)
{ return check_metadata(id,p,len,true); }
static int qcom_scm_pas_mem_setup(int id,phys_addr_t base,phys_addr_t size)
{ assert(id == expected_id && base && size); return 0; }
/* MDT FUNCTIONS */
int main(int argc, char **argv)
{
	assert(argc == 5);
	struct device dev = {};
	struct qcom_scm_pas_metadata ctx = {};
	phys_addr_t base = strtoull(argv[2], NULL, 0), relocate = 0;
	size_t capacity = strtoull(argv[3], NULL, 0);
	expected_id = atoi(argv[4]); want_low = expected_id == 4 || expected_id == 0x26;
	FILE *fp=fopen(argv[1],"rb"); assert(fp);
	assert(!fseek(fp,0,SEEK_END)); header.size=ftell(fp); rewind(fp);
	unsigned char *md = malloc(header.size);assert(md && fread(md,1,header.size,fp)==header.size);fclose(fp);
	header.data=md;
	assert(qcom_mdt_get_size(&header)>0 && qcom_mdt_get_size(&header)<=(ssize_t)capacity);
	assert(!(want_low ? qcom_mdt_pas_init_dma32(&dev,&header,argv[1],expected_id,base,&ctx) :
			    qcom_mdt_pas_init(&dev,&header,argv[1],expected_id,base,&ctx)) && calls==1);
	unsigned char *region = calloc(1,capacity + 16);assert(region);
	memset(region+capacity,0xaa,16);
	assert(qcom_mdt_load_no_init(&dev,&header,argv[1],region,base,1,&relocate)==-EINVAL);
	missing=true;
	assert(qcom_mdt_load_no_init(&dev,&header,argv[1],region,base,capacity,&relocate)==-ENOENT);
	missing=false;
	assert(!qcom_mdt_load_no_init(&dev,&header,argv[1],region,base,capacity,&relocate));
	for (int i=0;i<16;i++) assert(region[capacity+i]==0xaa);
	printf("PASS real MDT loader %s, signed metadata bytes %zu, split data and rejected missing segment/carveout\n",argv[1],header.size);
	free(region);free(md);
}
