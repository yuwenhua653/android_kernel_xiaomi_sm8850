/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
struct bq_fg_chip { int batt_volt,batt_curr,batt_temp,original_temp; };
#define mca_log_err(...) ((void)0)
#define mca_log_debug(...) ((void)0)
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
static void raw(u8 *b,u16 n) { b[0]=n&255; b[1]=n>>8; }
int main(void)
{
	struct bq_fg_chip b={0};
	u8 bytes[2];
	int out;
	raw(bytes,2980);
	assert(!fg_convert_bytes_to_temp(&b,bytes,&out) && out==250);
	raw(bytes,0);
	assert(fg_convert_bytes_to_temp(&b,bytes,&out)==-ERANGE && out==250);
	assert(fg_convert_bytes_to_original_temp(&b,bytes,&out)==-ERANGE);
	raw(bytes,3300);
	assert(!fg_convert_bytes_to_volt(&b,bytes,&out) && out==3300);
	raw(bytes,0);
	assert(fg_convert_bytes_to_volt(&b,bytes,&out)==-ERANGE && out==3300);
	raw(bytes,(u16)(s16)-100);
	assert(!fg_convert_bytes_to_curr(&b,bytes,&out) && out==100000);
	raw(bytes,0x8000);
	assert(fg_convert_bytes_to_curr(&b,bytes,&out)==-ERANGE && out==100000);
	puts("PASS native fuel gauge: genuine signed samples, no fabricated values on invalid readings");
}
