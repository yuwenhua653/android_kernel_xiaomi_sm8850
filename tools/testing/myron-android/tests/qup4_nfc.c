// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define GENMASK(h,l) (((2U << (h)) - 1) & ~((1U << (l)) - 1))
#define IS_ENABLED(config) (config)
#define I2C_M_RD 1
#define I2C_M_DMA_SAFE 0x200
#define I2C_MAX_FAST_MODE_PLUS_FREQ 1000000
#define QCOM_GPI_SPI 1
#define QCOM_GPI_I2C 3
#define CHAN_TRES 64
#define MAX_CHANNELS_PER_GPII 2
#define IORESOURCE_MEM 0
#define EPROBE_DEFER 517
#define resource_size(r) ((r)->size)
#define for_each_available_child_of_node(parent, child) \
	for (child = (parent)->child; child; child = child->next)
struct i2c_msg { u32 addr, flags, len; void *buf; };
struct resource { u32 start, size; };
struct device_node {
	const char *compatible;
	struct device_node *child, *next;
	bool shared;
	u32 reg, rate;
};
struct of_phandle_args { struct device_node *np; int args_count; u32 args[5]; };
struct device { struct device_node *of_node; struct device *parent; };
struct platform_device { struct device dev; struct resource mem; };
struct iommu_domain { bool dma; };

static bool CONFIG_I2C_MYRON_QUP4_NFC = true;
static bool CONFIG_MYRON_MCA_WIRELESS_I2C;
static const char *machine = "qcom,canoe";
static struct iommu_domain domain = {true};
static bool parent_ready = true;
static struct device_node provider = {.compatible="qcom,gpi-dma"};
static struct resource region = {0x1a00000, 0x60000};
static struct of_phandle_args dma[] = {
	{&provider, 5, {0,2,3,64,0}}, {&provider, 5, {1,2,3,64,0}},
};
static int n_dmas = 2, dma_refs;
static bool of_machine_is_compatible(const char *s) { return !strcmp(machine, s); }
static bool of_device_is_compatible(struct device_node *d, const char *s)
{ return d && !strcmp(d->compatible, s); }
static bool of_device_is_available(struct device_node *d) { return d != NULL; }
static int of_property_match_string(struct device_node *d, const char *p, const char *s)
{ assert(!strcmp(p, "dma-names")); return !strcmp(s, "rx"); }
static int of_count_phandle_with_args(struct device_node *d, const char *p, const char *a)
{ assert(!strcmp(p,"dmas") && !strcmp(a,"#dma-cells")); return n_dmas; }
static int of_parse_phandle_with_args(struct device_node *d, const char *p,
				      const char *a, int index, struct of_phandle_args *out)
{ assert(index >= 0 && index < 2); *out=dma[index]; dma_refs++; return 0; }
static int of_address_to_resource(struct device_node *d, int index, struct resource *out)
{ assert(d==&provider && index==0); *out=region; return 0; }
static void of_node_put(struct device_node *d) { if (d==&provider) assert(dma_refs-- > 0); }
static struct resource *platform_get_resource(struct platform_device *p, int kind, int index)
{ return &p->mem; }
static bool of_property_read_bool(struct device_node *d, const char *k)
{ assert(!strcmp(k,"qcom,shared")); return d->shared; }
static int of_property_read_u32(struct device_node *d, const char *k, u32 *out)
{
	if (!strcmp(k,"reg")) *out=d->reg;
	else if (!strcmp(k,"qcom,clk-freq-out")) *out=d->rate;
	else return -EINVAL;
	return 0;
}
static struct iommu_domain *iommu_get_domain_for_dev(struct device *d) { return &domain; }
static bool iommu_is_dma_domain(struct iommu_domain *d) { return d->dma; }
static void *dev_get_drvdata(struct device *d) { return parent_ready ? d : NULL; }

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
	struct device_node child = {.compatible="qcom,sn-nci", .reg=0x28}, extra = child;
	struct device_node bus = {.child=&child, .rate=1000000};
	struct device_node wrapper = {.compatible="qcom,geni-se-qup"};
	struct device parent = {.of_node=&wrapper};
	struct platform_device p = {{&bus, &parent}, {0x1a88000,0x4000}};
	bool nfc=false;
	u32 touch[] = {0,0,1,64,2}, charger[] = {0,3,3,64,0};
	char data[4101] = {};
	struct i2c_msg m = {0x28, I2C_M_RD, 258, data};

	assert(!myron_qup4_board(&p,&nfc) && nfc);
	machine="qcom,canoep"; assert(!myron_qup4_board(&p,&nfc) && nfc);
	machine="qcom,other"; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	machine="qcom,canoe";
	parent_ready=false; assert(myron_qup4_board(&p,&nfc)==-EPROBE_DEFER);
	parent_ready=true; domain.dma=false;
	assert(myron_qup4_board(&p,&nfc)==-EPROBE_DEFER);
	domain.dma=true;
	CONFIG_I2C_MYRON_QUP4_NFC=false; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	CONFIG_I2C_MYRON_QUP4_NFC=true;
	bus.shared=true; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	bus.shared=false; bus.rate=400000; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	bus.rate=1000000;
	region.start=0xa00000; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	region.start=0x1a00000; n_dmas=1;
	assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	n_dmas=2;
	for(int d=0;d<2;d++) {
		assert(!myron_gpi_client_mask(dma[d].args,5,false,false));
		assert(!myron_gpi_client_mask(dma[d].args,5,true,false));
		assert(myron_gpi_client_mask(dma[d].args,5,false,true)==0x1e);
		assert(myron_gpi_client_mask(dma[d].args,5,true,true)==0x1e);
		assert(!myron_gpi_client_mask(dma[d].args,4,true,true));
		for(int i=0;i<5;i++) {
			dma[d].args[i]^=4;
			assert(myron_qup4_board(&p,&nfc)==-ENODEV);
			assert(!myron_gpi_client_mask(dma[d].args,5,true,true));
			dma[d].args[i]^=4;
		}
	}
	assert(myron_gpi_client_mask(touch,5,false,true)==1);
	assert(!myron_gpi_client_mask(charger,5,false,true));
	assert(myron_gpi_client_mask(charger,5,true,true)==0x1e);
	bus.child=NULL; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	bus.child=&child; child.next=&extra; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	child.next=NULL; child.reg=0x33; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	child.reg=0x28; child.compatible="other"; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	assert(dma_refs==0);
	p.mem.start=0x1a8c000; child.reg=0x33; child.compatible="sc,sc96281-wireless-charger";
	assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	CONFIG_MYRON_MCA_WIRELESS_I2C=true;
	assert(!myron_qup4_board(&p,&nfc) && !nfc);
	p.mem.start=0xa94000; assert(myron_qup4_board(&p,&nfc)==-ENODEV);
	assert(myron_nfc_messages_allowed(&m,1));
	m.flags|=I2C_M_DMA_SAFE; assert(myron_nfc_messages_allowed(&m,1));
	m.len=259; assert(!myron_nfc_messages_allowed(&m,1));
	m.flags=0; m.len=4100; assert(myron_nfc_messages_allowed(&m,1));
	m.len=4101; assert(!myron_nfc_messages_allowed(&m,1));
	m.len=0; assert(!myron_nfc_messages_allowed(&m,1));
	m.len=1; assert(myron_nfc_messages_allowed(&m,1));
	m.flags=0x400; assert(!myron_nfc_messages_allowed(&m,1));
	m.flags=I2C_M_DMA_SAFE; assert(myron_nfc_messages_allowed(&m,1));
	assert(!myron_nfc_messages_allowed(&m,2));
	assert(!myron_nfc_messages_allowed(NULL,1));
	m.addr=0x33; assert(!myron_nfc_messages_allowed(&m,1));
	m.addr=0x28; m.buf=NULL; assert(!myron_nfc_messages_allowed(&m,1));
	puts("PASS Myron QUP4 NFC wiring, IOMMU deferral, SE0/SE2/SE3 isolation and bounded NXP I2C messages");
}
