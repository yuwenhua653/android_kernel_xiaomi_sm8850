// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t irq_hw_number_t;
typedef uint64_t resource_size_t;
#define __iomem
#define BIT(n) (1u << (n))
#define PDC_MAX_GPIO_IRQS 256
#define IRQ_i_CFG 0x110
#define IRQ_i_CFG_TYPE_MASK 7u
#define IRQ_TYPE_EDGE_RISING 1u
#define IRQ_TYPE_EDGE_FALLING 2u
#define IRQ_TYPE_EDGE_BOTH 3u
#define IRQ_TYPE_LEVEL_HIGH 4u
#define IRQ_TYPE_LEVEL_LOW 8u
#define IRQ_TYPE_LEVEL_MASK 12u
#define IRQCHIP_STATE_PENDING 1
#define IS_ALIGNED(v,a) (!((v) % (a)))
#define WARN_ON(x) ((void)(x))
#define raw_spin_lock_irqsave(l,f) do { (void)(l); (f)=0; assert(!locked); locked=true; } while (0)
#define raw_spin_unlock_irqrestore(l,f) do { (void)(l); (void)(f); assert(locked); locked=false; } while (0)
struct resource { uint64_t start, end; };
struct device_node { bool canoe, secure, missing; struct resource res; };
struct irq_data { irq_hw_number_t hwirq; struct irq_data *parent_data; };
static u32 bank[61], cfg[PDC_MAX_GPIO_IRQS];
static void *pdc_spi_base;
static resource_size_t pdc_spi_size;
static int pdc_lock, parent_error, parent_calls, writes, clears, maps;
static bool locked, map_fail;
static unsigned int parent_type;
static bool of_device_is_compatible(struct device_node *n, const char *s)
{ assert(!strcmp(s,"qcom,canoe-pdc")); return n->canoe; }
static bool of_property_read_bool(struct device_node *n,const char *s)
{ assert(!strcmp(s,"qcom,scm-spi-cfg")); return n->secure; }
static int of_address_to_resource(struct device_node *n,int i,struct resource *r)
{ assert(i==1); if(n->missing)return -ENOENT; *r=n->res; return 0; }
static uint64_t resource_size(struct resource *r) { return r->end-r->start+1; }
static void *ioremap(uint64_t start,uint64_t size)
{ assert(start==0x179600f0 && size==sizeof(bank)); maps++; return map_fail?NULL:bank; }
static u32 readl(void *r) { assert(locked); assert(r >= (void*)bank && r < (void*)(bank+61)); return *(u32*)r; }
static void writel(u32 v,void *r) { assert(locked); assert(r >= (void*)bank && r < (void*)(bank+61)); *(u32*)r=v; writes++; }
static u32 pdc_reg_read(int reg,u32 pin) { assert(reg==IRQ_i_CFG&&pin<256&&locked); return cfg[pin]; }
static void pdc_reg_write(int reg,u32 pin,u32 v) { assert(reg==IRQ_i_CFG&&pin<256&&locked); cfg[pin]=v; writes++; }
static int irq_chip_set_type_parent(struct irq_data *d,unsigned int t)
{ (void)d; assert(!locked); parent_calls++; parent_type=t; return parent_error; }
static void irq_chip_set_parent_state(struct irq_data *d,int which,bool value)
{ (void)d; assert(which==IRQCHIP_STATE_PENDING&&!value&&!locked); clears++; }
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
 struct device_node node={.canoe=true,.res={0x179600f0,0x179601e3}};
 assert(!pdc_spi_config_init(&node)&&pdc_spi_base==bank&&maps==1);
 struct irq_data parent={.hwirq=32+745}, irq={.hwirq=0,.parent_data=&parent};
 const unsigned int types[]={1,2,3,4,8};
 const unsigned int expected[]={6,2,7,4,0};
 for(unsigned int i=0;i<5;i++) {
  memset(bank,0xa5,sizeof(bank)); cfg[0]=0x18; writes=clears=0;
  u32 before=bank[745/32],mask=BIT(745%32);
  assert(!qcom_pdc_gic_set_type(&irq,types[i]));
  assert(cfg[0]==(0x18|expected[i]));
  assert(parent_type==(types[i]&IRQ_TYPE_LEVEL_MASK?4:1));
  assert(bank[745/32]==((before&~mask)|(types[i]&IRQ_TYPE_LEVEL_MASK?mask:0)));
  assert(writes==2); assert(!locked);
 }
 /* Exact final word/bit works; end-exclusive boundary and SGI/PPI refuse. */
 parent.hwirq=32+61*32-1;assert(!qcom_pdc_gic_set_type(&irq,4));
 for(int which=0;which<4;which++) {
  parent.hwirq=which==0?31:which==1?32+61*32:32+745;
  irq.hwirq=which==2?256:0;irq.parent_data=which==3?NULL:&parent;
  writes=parent_calls=0;assert(qcom_pdc_gic_set_type(&irq,4)==-EINVAL);
  assert(!writes&&!parent_calls);
 }
 irq.parent_data=&parent;irq.hwirq=0;parent.hwirq=32+745;
 parent_error=-EIO;writes=0;assert(qcom_pdc_gic_set_type(&irq,4)==-EIO);assert(!writes);
 parent_error=0;writes=parent_calls=0;assert(qcom_pdc_gic_set_type(&irq,0)==-EINVAL);assert(!writes&&!parent_calls);
 pdc_spi_base=NULL;writes=0;assert(!qcom_pdc_gic_set_type(&irq,4));assert(writes==1);
 maps=0;node.canoe=false;assert(!pdc_spi_config_init(&node));assert(!maps&&!pdc_spi_base);
 node.canoe=true;node.secure=true;assert(pdc_spi_config_init(&node)==-EOPNOTSUPP);assert(!maps);
 node.secure=false;node.missing=true;assert(pdc_spi_config_init(&node)==-ENOENT);assert(!maps);
 node.missing=false;node.res.end--;assert(pdc_spi_config_init(&node)==-EINVAL);assert(!maps);node.res.end++;
 map_fail=true;assert(pdc_spi_config_init(&node)==-ENOMEM);assert(!pdc_spi_base);
 puts("PASS Canoe PDC: all trigger types, translated GIC SPI index, adjacent bits and enable preserved, end boundary, refusal before MMIO, generic/no-bank path, secure-bank rejection and map failures");
}
