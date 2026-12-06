/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
#define ROOT_PD 1
#define SENSORS_STATICPD 3
#define FASTRPC_MAX_SPD 4
#define atomic_read(p) (*(p))
struct fastrpc_static_pd { char *servloc_name; int ispdup, pdrcount, prevpdrcount; };
struct fastrpc_channel_ctx { struct fastrpc_static_pd spd[FASTRPC_MAX_SPD]; };
struct fastrpc_user { struct fastrpc_channel_ctx *cctx; char *servloc_name; struct fastrpc_static_pd *spd; };
/* DRIVER FUNCTIONS */
int main(void)
{
	struct fastrpc_channel_ctx ctx = { .spd = {{"audio",1}, {"sensors_pdr_adsp",0,4}} };
	struct fastrpc_user user = { &ctx, "sensors_pdr_adsp" };
	assert(fastrpc_init_sensor_static_pd_status(&user) == -ENOTCONN && !user.spd);
	ctx.spd[1].ispdup = 1;
	assert(!fastrpc_init_sensor_static_pd_status(&user) && user.spd == &ctx.spd[1]);
	assert(user.spd->prevpdrcount == 4 && fastrpc_getpd_msgidx(SENSORS_STATICPD) == 2);
	ctx.spd[1].ispdup = 0;
	assert(fastrpc_init_sensor_static_pd_status(&user) == -ENOTCONN);
	ctx.spd[1].pdrcount++; ctx.spd[1].ispdup = 1;
	assert(!fastrpc_init_sensor_static_pd_status(&user) && user.spd->prevpdrcount == 5);
	user.servloc_name = "missing";
	assert(fastrpc_init_sensor_static_pd_status(&user) == -EUSERS);
	puts("PASS FastRPC sensor PD selection, modem-independent dispatch, down, restart and reattach");
}
