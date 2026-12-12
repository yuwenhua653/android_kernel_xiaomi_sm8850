// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define BIT(n) (1U<<(n))
#define GENMASK(h,l) (((2U<<(h))-1)&~((1U<<(l))-1))
#define CHAN_TRES 64
#define MAX_CHANNELS_PER_GPII 2
#define QCOM_GPI_SPI 1
#define QCOM_GPI_I2C 3
#define I2C_M_RD 1
#define I2C_M_DMA_SAFE 0x200
#define GFP_KERNEL 0
#define ALIGN(n,a) (((n)+(a)-1)&~((a)-1))
#define kmalloc(n,gfp) malloc(n)
#define kzalloc(n,gfp) calloc(1,n)
#define kfree(p) free(p)
struct i2c_msg { unsigned int addr,flags,len; u8 *buf; };
struct sc96281 { bool fw_program; int i2c_rw_lock; };
static u8 registers[512];
static unsigned int reads,writes;
static int fail_at;
static void mutex_lock(int *p) { assert(!(*p)++); }
static void mutex_unlock(int *p) { assert(--(*p)==0); }
static int __sc96281_read_block(struct sc96281 *s,u16 reg,u8 *data,size_t len)
{ assert(!(reg&3) && !(len&3) && reg+len<=512); reads++; if(fail_at==(int)reads) return -EIO; memcpy(data,registers+reg,len); return 0; }
static int __sc96281_write_block(struct sc96281 *s,u16 reg,u8 *data,size_t len)
{ assert(!(reg&3) && !(len&3) && reg+len<=512); writes++; memcpy(registers+reg,data,len); return 0; }
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
	u32 touch[]={0,0,1,64,2}, wireless[]={0,3,3,64,0};
	for(int dir=0;dir<2;dir++) { touch[0]=wireless[0]=dir;
		assert(myron_gpi_client_mask(touch,5,false,false)==1);
		assert(myron_gpi_client_mask(touch,5,true,false)==1);
		assert(!myron_gpi_client_mask(wireless,5,false,false));
		assert(myron_gpi_client_mask(wireless,5,true,false)==0x1e); }
	wireless[1]=0; assert(!myron_gpi_client_mask(wireless,5,true,false));
	wireless[1]=3; wireless[4]=2; assert(!myron_gpi_client_mask(wireless,5,true,false));
	touch[0]=2; assert(!myron_gpi_client_mask(touch,5,true,false));
	assert(myron_gpi_i2c_completion_ok(MSM_GPI_TCE_EOT,0));
	assert(myron_gpi_i2c_completion_ok(MSM_GPI_TCE_EOB,0));
	assert(!myron_gpi_i2c_completion_ok(MSM_GPI_TCE_EOT,BIT(6)));
	assert(!myron_gpi_i2c_completion_ok(MSM_GPI_TCE_EOT,BIT(8)));
	assert(!myron_gpi_i2c_completion_ok(MSM_GPI_TCE_EOT,BIT(9)));
	assert(!myron_gpi_i2c_completion_ok(MSM_GPI_TCE_UNEXP_ERR,0));
	u8 address[8]={1,0xfc}, data[8]={};
	struct i2c_msg msgs[]={{.addr=0x33,.len=2,.buf=address},
		{.addr=0x33,.len=4,.flags=I2C_M_RD,.buf=data}};
	assert(myron_wireless_messages_allowed(msgs,2));
	msgs[1].len=8; assert(!myron_wireless_messages_allowed(msgs,2));
	msgs[1].len=4; msgs[1].addr=0x34; assert(!myron_wireless_messages_allowed(msgs,2));
	msgs[1].addr=0x33; msgs[0].len=6; assert(myron_wireless_messages_allowed(msgs,1));
	address[0]=2; assert(!myron_wireless_messages_allowed(msgs,1));
	struct sc96281 sc={}; u8 out[8], src[5]={1,2,3,4,5};
	memset(registers,0x77,sizeof(registers));
	assert(!sc96281_write_block(&sc,1,src,5) && reads==2 && writes==1);
	assert(registers[0]==0x77 && !memcmp(registers+1,src,5) && registers[6]==0x77 && registers[7]==0x77);
	assert(!sc96281_read_block(&sc,1,out,5) && !memcmp(out,src,5));
	reads=writes=0; fail_at=2;
	assert(sc96281_write_block(&sc,1,src,5)==-EIO && !writes);
	fail_at=0; assert(sc96281_write_block(&sc,511,src,2)==-EINVAL);
	assert(sc96281_read_block(&sc,0,out,256)==-EMSGSIZE);
	sc.fw_program=true; assert(sc96281_write_block(&sc,0,src,4)==-EBUSY && !writes);
	puts("PASS QUP4 static touch reservation, native receiver DMA isolation, OEM GSI errors and bounded aligned SC96281 transactions");
}
