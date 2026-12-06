// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* DRIVER TYPES */
struct callback_head { int unused; };
struct path { int unused; };
static const char *profile;
static const char *myron_audio = "/vendor/etc/audio/sku_canoe/audio_policy_configuration.xml";
static const char *myron_sensors = "/vendor/etc/sensors/hals.conf";
static int audio_calls, sensor_calls, pins, error;

#define unregister_trace_sched_process_exec(a, b) ((void)0)
#define pr_notice(...) ((void)0)
static void path_put(struct path *p) { assert(pins); pins--; }
static int checked_data(const char *name, const char *hash, struct path *p, bool dlkm)
{
	assert(dlkm && !strcmp(name, "/vendor_dlkm/etc/build.prop"));
	if (error)
		return error;
	if (strcmp(hash, profile))
		return -EBADMSG;
	pins++;
	return 0;
}
static int bind_data(const char *src, const char *src_hash, const char *dst, const char *dst_hash)
{
	if (dst == myron_audio) {
		assert(!strcmp(src, "/vendor_dlkm/etc/myron25_audio.xml"));
		assert(!strcmp(src_hash, SHA_AUDIO_XML) && !strcmp(dst_hash, SHA_ORIGINAL_XML));
		audio_calls++;
	} else {
		assert(dst == myron_sensors && !strcmp(src, "/vendor_dlkm/etc/myron25_sensors.conf"));
		assert(!strcmp(src_hash, SHA_SENSORS_CONF) && !strcmp(dst_hash, SHA_ORIGINAL_CONF));
		sensor_calls++;
	}
	return 0;
}
/* DRIVER FUNCTIONS */
static void expect(const char *hash, int audio, int sensor)
{
	profile = hash;
	audio_calls = sensor_calls = 0;
	bind_test_configs(NULL);
	assert(audio_calls == audio && sensor_calls == sensor && !pins);
}
int main(void)
{
	expect(SHA_DESKTOP_AUDIO_PROP, 1, 0);
	expect(SHA_NATIVE_PROP, 0, 0);
	expect(SHA_HARDWARE_PROP, 0, 1);
	expect(SHA_ORIGINAL_PROP, 1, 1);
	expect("foreign properties", 0, 0);
	error = -EIO;
	expect(SHA_DESKTOP_AUDIO_PROP, 0, 0);
	puts("PASS exact desktop audio and native sensor selection, native audio, previous profiles, read error and unknown input");
}
