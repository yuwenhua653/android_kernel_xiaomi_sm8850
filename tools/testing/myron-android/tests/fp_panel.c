// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

struct work_struct { int value; };
struct delayed_work { struct work_struct work; };
struct fp_device { struct delayed_work screen_state_dw; unsigned panel_retries; int screen_state_wq; };
struct device_node { int role; };
struct drm_panel { int role; };
enum panel_event_notifier_tag { PANEL_EVENT_NOTIFICATION_PRIMARY, PANEL_EVENT_NOTIFICATION_SECONDARY };
enum panel_event_notifier_client { PANEL_EVENT_NOTIFIER_CLIENT_FINGERPRINT,
	PANEL_EVENT_NOTIFIER_CLIENT_FINGERPRINT_SECOND };
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define IS_ENABLED(x) (x)
#define IS_ERR_OR_NULL(v) (!(v) || (uintptr_t)(v) >= (uintptr_t)-4095)
#define HZ 250
static void *cookie, *cookie_sec;
static int refs, queued, available, attempts[2], fail;
static struct device_node root, nodes[] = {{0},{1}}, late;
static struct drm_panel panels[] = {{0},{1}};
static struct fp_device fp;
static void fp_screen_state_for_fingerprint_callback(void) {}
static struct device_node *of_find_node_by_name(void *np, const char *name)
{
	assert(!np && !strcmp(name, "fingerprint-screen"));
	refs++;
	return &root;
}
static int of_count_phandle_with_args(struct device_node *np, const char *prop, void *arg)
{
	assert(np == &root && !arg);
	return 5;
}
static struct device_node *of_parse_phandle(struct device_node *np, const char *prop, int i)
{
	assert(np == &root);
	if (!i) return NULL;
	refs++;
	return i == 4 ? &nodes[!strcmp(prop, "panel1")] : &late;
}
static struct drm_panel *of_drm_find_panel(struct device_node *np)
{
	assert(np);
	if (np == &late || !available) return (void *)-517;
	return &panels[np->role];
}
static void of_node_put(struct device_node *np) { assert(np && refs > 0); refs--; }
static void *panel_event_notifier_register(enum panel_event_notifier_tag tag,
	enum panel_event_notifier_client client, struct drm_panel *panel,
	void (*callback)(void), void *data)
{
	assert((int)tag == panel->role && (int)client == panel->role && data == &fp);
	assert(callback == fp_screen_state_for_fingerprint_callback);
	attempts[tag]++;
	if (fail && !tag) return fail == 1 ? (void *)-11 : NULL;
	return panel;
}
static void queue_delayed_work(int q, struct delayed_work *dw, int delay)
{
	assert(dw == &fp.screen_state_dw && delay == 5 * HZ);
	queued++;
}
/* DRIVER FUNCTIONS */
static void tick(void)
{
	fp_register_panel_notifier_work(&fp.screen_state_dw.work);
	assert(!refs);
}
int main(void)
{
	fp.panel_retries = 6;
	for (int i = 0; i < 7; i++) tick();
	assert(queued == 6 && !cookie && !attempts[0]);
	fp.panel_retries = 6;
	available = 1;
	fail = 1; tick();
	assert(!cookie && queued == 7);
	fail = 2; tick();
	assert(!cookie && queued == 8);
	fail = 0; tick(); tick();
	assert(cookie == &panels[0] && queued == 8 && attempts[0] == 3);
	assert(attempts[1] == CONFIG_FP_HAVE_MULTI_SCREEN);
	assert(!!cookie_sec == CONFIG_FP_HAVE_MULTI_SCREEN);
	printf("PASS fingerprint panel alternatives, deferred registration and retry bounds (dual=%d)\n",
	       CONFIG_FP_HAVE_MULTI_SCREEN);
}
