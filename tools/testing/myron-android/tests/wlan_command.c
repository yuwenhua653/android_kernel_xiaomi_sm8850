// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define __user
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define pr_err(...) ((void)0)
#define qdf_str_ncmp strncmp
enum { WLAN_OFF_STR, WLAN_ON_STR, WLAN_ENABLE_STR, WLAN_DISABLE_STR,
       WLAN_WAIT_FOR_READY_STR, WLAN_FORCE_DISABLE_STR };
static size_t write_count;
static int copy_from_user(void *buf, const char *src, size_t len)
{
	assert(len <= write_count);
	memcpy(buf, src, len);
	return 0;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	const char *cmd[] = {"OFF", "ON", "ENABLE", "DISABLE", "WAIT_FOR_READY", "FORCE_DISABLE"};
	for (size_t i = 0; i < ARRAY_SIZE(cmd); i++) {
		write_count = strlen(cmd[i]);
		assert(hdd_validate_wlan_string(cmd[i], write_count) == (int)i);
		write_count++;
		assert(hdd_validate_wlan_string(cmd[i], write_count) == (int)i);
	}
	write_count = 1;
	assert(hdd_validate_wlan_string("ON", write_count) == -EINVAL);
	write_count = 3;
	assert(hdd_validate_wlan_string("ON\n", write_count) == WLAN_ON_STR);
	puts("PASS six HAL state commands with and without a terminating NUL");
}
