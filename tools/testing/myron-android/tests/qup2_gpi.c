// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
typedef uint32_t u32;
typedef uint64_t resource_size_t;
#define BIT(n) (1U << (n))
#define REQ_OF_DMA_ARGS 5
#define MAX_CHANNELS_PER_GPII 2
#define SE_PROTOCOL_I2C 3
struct of_phandle_args { int args_count; u32 args[5]; };
/* DRIVER FUNCTIONS */
int main(void)
{
	assert(myron_gpi_board_config(0x800000,0x60000,12,0x1f,0,0x10000,1));
	assert(myron_gpi_board_config(0xa00000,0x60000,12,0x1f,0,0x10000,1));
	assert(myron_gpi_board_config(0x1900000,0x60000,12,0x1e,1,0x10000,1));
	assert(!myron_gpi_board_config(0x1a00000,0x60000,12,0x1e,1,0x10000,1));
	assert(!myron_gpi_board_config(0x800000,0x60000,12,0x1f,1,0x10000,1));
	assert(!myron_gpi_board_config(0x800000,0x60000,12,0x1f,0,0,1));
	struct of_phandle_args a = { 5, { 0,0,3,0x400,0 } };
	for (u32 se=0;se<2;se++)
		for (u32 dir=0;dir<2;dir++) {
			a.args[0]=dir; a.args[1]=se;
			assert(myron_gpi_camera_args(&a));
		}
	a.args[1]=2; assert(!myron_gpi_camera_args(&a));
	a.args[1]=1; a.args[4]=1; assert(!myron_gpi_camera_args(&a));
	a.args[4]=0; a.args[3]=64; assert(!myron_gpi_camera_args(&a));
	a.args[3]=0x400; a.args_count=4; assert(!myron_gpi_camera_args(&a));
	puts("PASS QUP1/QUP2/QUP3 distinct GPI ownership and exact two camera DMA bindings");
	return 0;
}
