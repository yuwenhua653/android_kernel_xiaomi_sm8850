/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#define FASTRPC_MAX_SPD 4
enum { FASTRPC_LPASS, FASTRPC_SDSP };
#define AUDIO_PDR_SERVICE_LOCATION_CLIENT_NAME "audio"
#define AUDIO_PDR_ADSP_SERVICE_NAME "tms/servreg"
#define ADSP_AUDIOPD_NAME "msm/adsp/audio_pd"
#define SENSORS_PDR_ADSP_SERVICE_LOCATION_CLIENT_NAME "sensor"
#define SENSORS_PDR_ADSP_SERVICE_NAME "tms/servreg"
#define ADSP_SENSORPD_NAME "msm/adsp/sensor_pd"
#define OIS_PDR_ADSP_SERVICE_LOCATION_CLIENT_NAME "ois"
#define OIS_PDR_ADSP_SERVICE_NAME "tms/servreg"
#define ADSP_OISPD_NAME "msm/adsp/ois_pd"
#define SENSORS_PDR_SLPI_SERVICE_LOCATION_CLIENT_NAME "slpi"
#define SENSORS_PDR_SLPI_SERVICE_NAME "tms/servreg"
#define SLPI_SENSORPD_NAME "msm/slpi/sensor_pd"
struct fastrpc_domain { int type; };
struct fastrpc_channel_ctx {
	struct fastrpc_domain *domain;
	struct { int *pdrhandle; } spd[FASTRPC_MAX_SPD];
};
static int fail_at, handles[FASTRPC_MAX_SPD], released;
static int fastrpc_setup_service_locator(struct fastrpc_channel_ctx *ctx, const char *client,
					 const char *service, const char *path, unsigned i)
{
	assert(i < FASTRPC_MAX_SPD && !strcmp(service, "tms/servreg"));
	assert(!strcmp(client, "sensor") == !strcmp(path, "msm/adsp/sensor_pd"));
	/* The real setup stores the handle before the fallible pdr_add_lookup. */
	ctx->spd[i].pdrhandle = &handles[i];
	return (int)i == fail_at ? -ENOMEM : 0;
}
static void pdr_handle_release(int *handle) { assert(!*handle); *handle = 1; released++; }
/* DRIVER FUNCTIONS */
int main(void)
{
	struct fastrpc_domain domain = { FASTRPC_LPASS };
	for (fail_at = -1; fail_at < 3; fail_at++) {
		struct fastrpc_channel_ctx ctx = { .domain = &domain };
		memset(handles, 0, sizeof(handles));
		released = 0;
		assert(fastrpc_configure_service_locator(&ctx) == (fail_at < 0 ? 0 : -ENOMEM));
		fastrpc_release_service_locators(&ctx);
		assert(released == (fail_at < 0 ? 3 : fail_at + 1));
	}
	puts("PASS FastRPC ADSP service locators, failure at each lookup, cleanup and clean retry");
}
