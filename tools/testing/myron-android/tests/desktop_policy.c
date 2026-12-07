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
static int audio_calls, sensor_calls, interface_calls, effect_calls, property_calls, pins, error;
static int failing_bind, shadow;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define LOOKUP_FOLLOW 1

#define unregister_trace_sched_process_exec(a, b) ((void)0)
#define pr_notice(...) ((void)0)
static void path_put(struct path *p) { assert(pins); pins--; }
static int kern_path(const char *name, unsigned int flags, struct path *path)
{
	assert(flags == LOOKUP_FOLLOW && strstr(name, "vendor_audio_interfaces.xml"));
	if (shadow == 1) {
		pins++;
		return 0;
	}
	return shadow == 2 ? -EACCES : -ENOENT;
}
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
		return failing_bind == 1 ? -EBADMSG : 0;
	} else if (!strcmp(dst, "/vendor/etc/vendor_audio_interfaces.xml")) {
		assert(audio_calls == 1 && !strcmp(src_hash, SHA_AUDIO_INTERFACES));
		assert(!strcmp(dst_hash, SHA_ORIGINAL_INTERFACES));
		interface_calls++;
		return failing_bind == 2 ? -EBADMSG : 0;
	} else if (!strcmp(dst, "/vendor/etc/audio/sku_canoe/audio_effects_config.xml")) {
		assert(interface_calls == 1 && !strcmp(src_hash, SHA_STUB_EFFECTS));
		assert(!strcmp(dst_hash, SHA_ORIGINAL_EFFECTS));
		effect_calls++;
		return failing_bind == 3 ? -EBADMSG : 0;
	} else if (!strcmp(dst, "/vendor_dlkm/etc/build.prop")) {
		assert(effect_calls == 1 && !strcmp(src_hash, SHA_AUDIO_SERVICES_PROP));
		assert(!strcmp(dst_hash, SHA_BLUETOOTH_PROP));
		property_calls++;
		return failing_bind == 4 ? -EACCES : 0;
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
	audio_calls = sensor_calls = interface_calls = effect_calls = property_calls = 0;
	bind_test_configs(NULL);
	assert(audio_calls == audio && sensor_calls == sensor && !pins);
}
int main(void)
{
	expect(SHA_DESKTOP_AUDIO_PROP, 1, 0);
	assert(!interface_calls && !property_calls);
	expect(SHA_BLUETOOTH_PROP, 1, 0);
	assert(interface_calls == 1 && property_calls == 1);
	for (failing_bind = 1; failing_bind <= 4; failing_bind++) {
		expect(SHA_BLUETOOTH_PROP, 1, 0);
		assert(interface_calls == (failing_bind > 1));
		assert(effect_calls == (failing_bind > 2));
		assert(property_calls == (failing_bind > 3));
	}
	failing_bind = 0;
	for (shadow = 1; shadow <= 2; shadow++) {
		expect(SHA_BLUETOOTH_PROP, 1, 0);
		assert(!interface_calls && !property_calls);
	}
	shadow = 0;
	expect(SHA_NATIVE_PROP, 0, 0);
	expect(SHA_HARDWARE_PROP, 0, 1);
	expect(SHA_ORIGINAL_PROP, 1, 1);
	expect("foreign properties", 0, 0);
	error = -EIO;
	expect(SHA_DESKTOP_AUDIO_PROP, 0, 0);
	puts("PASS Bluetooth audio selection, shadowed stock config, four bind failures, desktop fallback and prior profiles");
}
