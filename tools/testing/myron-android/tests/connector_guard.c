/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>

#define READ_ONCE(x) (x)
#define max(a,b) ((a) > (b) ? (a) : (b))
#define msecs_to_jiffies(n) (n)
#define time_after(a,b) ((long)((b) - (a)) < 0)
struct connector_antiburn {
	bool sensor_fault, triggered;
	unsigned long last_valid;
	int temperature[2];
	unsigned int trigger_temp;
};
struct myron_charge_temps { int battery, connector, connector2, charger; };
static struct connector_antiburn *g_conn;
static unsigned long jiffies;
static int connector_state_lock;
static void mutex_lock(int *lock) { assert(!(*lock)++); }
static void mutex_unlock(int *lock) { assert(--(*lock) == 0); }
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

int main(void)
{
	struct connector_antiburn conn = { .trigger_temp = 65,
		.temperature = { 30, 31 }, .last_valid = 100 };
	struct myron_charge_temps sample = { 26000, 30000, 31000, 33000 };

	jiffies = 100;
	assert(connector_antiburn_check_sample(NULL) == -EINVAL);
	assert(connector_antiburn_check_sample(&sample) == -EAGAIN);
	g_conn = &conn;
	assert(!connector_antiburn_is_triggered());
	assert(!connector_antiburn_check_sample(&sample));
	sample.connector2 = 65000;
	assert(connector_antiburn_check_sample(&sample) == -EAGAIN);
	sample.connector2 = 31000;
	conn.sensor_fault = true;
	assert(connector_antiburn_check_sample(&sample) == -EAGAIN);
	conn.sensor_fault = false;
	conn.triggered = true;
	assert(connector_antiburn_check_sample(&sample) == -EAGAIN);
	conn.triggered = false;
	jiffies = conn.last_valid + CONNECTOR_ANTIBURN_WORK_INTERVAL_NORMAL +
		CONNECTOR_ANTIBURN_WORK_INTERVAL_FAST + 1;
	assert(connector_antiburn_check_sample(&sample) == -EAGAIN);
	assert(!connector_state_lock);
	puts("PASS connector guard: absent, stale, fault, triggered and freshly hot sensor paths");
	return 0;
}
