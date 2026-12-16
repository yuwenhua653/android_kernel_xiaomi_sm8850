#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the production screen bridge against deterministic OF, work and panel mocks."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


MOCKS = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define EPROBE_DEFER 517
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((long)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define IS_ERR_OR_NULL(p) (!(p) || IS_ERR(p))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
typedef int atomic_t;
#define ATOMIC_INIT(v) (v)
#define atomic_read(p) (*(p))
#define atomic_set(p, v) (*(p) = (v))
static int atomic_xchg(atomic_t *p, int v) { int old = *p; *p = v; return old; }

struct device { int kobj; };
struct device_attribute { int unused; };
#define DEVICE_ATTR_RO(name) struct device_attribute dev_attr_##name
#define sysfs_emit(buf, ...) snprintf(buf, 32, __VA_ARGS__)
static struct device dev;
static int wakes, warnings;
#define dev_warn(d, ...) do { assert((d) == &dev); warnings++; } while (0)
static void sysfs_notify(int *obj, const char *dir, const char *name)
{
    assert(obj == &dev.kobj && !dir && !strcmp(name, "screen_state"));
    wakes++;
}

struct drm_panel { int unused; };
struct device_node { int refs; };
static struct drm_panel active;
static struct device_node root, nodes[5];
static int scans, count, active_index;
static bool missing, disabled, defer;

static struct device_node *of_find_node_by_path(const char *path)
{
    assert(!strcmp(path, "/soc/thermal-screen"));
    assert(++scans < 100);
    if (missing) return NULL;
    root.refs++;
    return &root;
}
static bool of_device_is_available(struct device_node *n)
{
    assert(n == &root && n->refs == 1);
    return !disabled;
}
static int of_count_phandle_with_args(struct device_node *n, const char *key,
                                      const char *args)
{
    assert(n == &root && n->refs == 1 && !strcmp(key, "panel") && !args);
    return count;
}
static struct device_node *of_parse_phandle(struct device_node *n, const char *key, int i)
{
    assert(n == &root && n->refs == 1 && !strcmp(key, "panel"));
    assert(i >= 0 && i < count);
    if (i == 1) return NULL;
    nodes[i].refs++;
    return &nodes[i];
}
static struct drm_panel *of_drm_find_panel(const struct device_node *n)
{
    int index = (int)(n - nodes);
    assert(n->refs == 1);
    if (index == active_index) return &active;
    return ERR_PTR(index == 0 && defer ? -EPROBE_DEFER : -ENODEV);
}
static void of_node_put(struct device_node *n) { assert(n && --n->refs == 0); }
static void check_refs(void)
{
    assert(!root.refs);
    for (int i = 0; i < 5; i++) assert(!nodes[i].refs);
}

struct work_struct { void (*run)(struct work_struct *); };
struct delayed_work { struct work_struct work; };
#define INIT_DELAYED_WORK(w, f) ((w)->work.run = (f))
#define msecs_to_jiffies(ms) (ms)
static struct delayed_work *pending;
static bool cancelled;
static void schedule_delayed_work(struct delayed_work *w, unsigned int delay)
{
    assert(!cancelled && !pending && delay == 1000);
    pending = w;
}
static void tick(void)
{
    struct delayed_work *w = pending;
    assert(w);
    pending = NULL;
    w->work.run(&w->work);
    check_refs();
}
static void cancel_delayed_work_sync(struct delayed_work *w)
{
    assert(!cancelled && (!pending || pending == w));
    cancelled = true;
    /* Model a worker that had already started as cancellation began. */
    if (pending) tick();
    assert(!pending);
}

enum panel_event_notifier_tag {
    PANEL_EVENT_NOTIFICATION_PRIMARY = 1, PANEL_EVENT_NOTIFICATION_SECONDARY
};
enum panel_event_notifier_client { PANEL_EVENT_NOTIFIER_CLIENT_THERMAL = 6 };
enum panel_event_notification_type {
    DRM_PANEL_EVENT_NONE, DRM_PANEL_EVENT_BLANK, DRM_PANEL_EVENT_UNBLANK,
    DRM_PANEL_EVENT_BLANK_LP, DRM_PANEL_EVENT_FPS_CHANGE,
    DRM_PANEL_EVENT_HBM_ON, DRM_PANEL_EVENT_HBM_OFF
};
struct panel_event_notification {
    enum panel_event_notification_type notif_type;
    struct { bool early_trigger; } notif_data;
    struct drm_panel *panel;
};
typedef void (*handler_t)(enum panel_event_notifier_tag,
                          struct panel_event_notification *, void *);
static handler_t handler;
static void *context;
static int attempts, releases, reg_error;
static bool inline_event, drain_event;
static void event(enum panel_event_notification_type type, bool early)
{
    struct panel_event_notification n = {type, {early}, &active};
    assert(handler);
    handler(PANEL_EVENT_NOTIFICATION_PRIMARY, &n, context);
}
static void *panel_event_notifier_register(enum panel_event_notifier_tag tag,
    enum panel_event_notifier_client client, struct drm_panel *panel, handler_t cb, void *data)
{
    assert(!handler && cb && data == &dev && panel == &active);
    assert(tag == PANEL_EVENT_NOTIFICATION_PRIMARY && client == PANEL_EVENT_NOTIFIER_CLIENT_THERMAL);
    attempts++;
    if (reg_error) return reg_error < 0 ? ERR_PTR(reg_error) : NULL;
    handler = cb;
    context = data;
    if (inline_event) event(DRM_PANEL_EVENT_UNBLANK, false);
    return &handler;
}
static void panel_event_notifier_unregister(void *cookie)
{
    assert(cancelled && handler && cookie == &handler && context == &dev);
    if (drain_event) event(DRM_PANEL_EVENT_BLANK, false);
    handler = NULL;
    context = NULL;
    releases++;
}
'''

TESTS = r'''
static void reset(void)
{
    check_refs();
    assert(!pending && !handler);
    missing = disabled = cancelled = inline_event = drain_event = false;
    attempts = releases = scans = warnings = wakes = reg_error = 0;
    count = 5;
    active_index = 4;
    defer = true;
}
static void expect(int value, int notifications)
{
    char buf[32];
    assert(screen_state_show(&dev, &dev_attr_screen_state, buf) == 2);
    assert(!strcmp(buf, value ? "1\n" : "0\n") && wakes == notifications);
}
static void stop(int registered)
{
    mi_screen_stop();
    check_refs();
    assert(cancelled && !pending && !handler && releases == registered);
}
int main(void)
{
    reset();
    expect(0, 0);
    mi_screen_start(&dev);
    check_refs();
    assert(scans == 1 && attempts == 1 && !warnings && !pending);
    struct panel_event_notification on = {.notif_type = DRM_PANEL_EVENT_UNBLANK};
    handler(PANEL_EVENT_NOTIFICATION_SECONDARY, &on, context);
    handler(PANEL_EVENT_NOTIFICATION_PRIMARY, NULL, context);
    handler(PANEL_EVENT_NOTIFICATION_PRIMARY, &on, NULL);
    event(DRM_PANEL_EVENT_UNBLANK, true);
    event(DRM_PANEL_EVENT_FPS_CHANGE, false);
    event(DRM_PANEL_EVENT_HBM_ON, false);
    event(DRM_PANEL_EVENT_HBM_OFF, false);
    expect(0, 0);
    event(DRM_PANEL_EVENT_BLANK, false);
    expect(0, 1);
    event(DRM_PANEL_EVENT_BLANK_LP, false);
    expect(0, 1);
    event(DRM_PANEL_EVENT_UNBLANK, false);
    event(DRM_PANEL_EVENT_UNBLANK, false);
    event(DRM_PANEL_EVENT_BLANK, true);
    event(DRM_PANEL_EVENT_BLANK_LP, true);
    expect(1, 2);
    event(DRM_PANEL_EVENT_BLANK_LP, false);
    expect(0, 3);
    event(DRM_PANEL_EVENT_UNBLANK, false);
    event(DRM_PANEL_EVENT_BLANK, false);
    expect(0, 5);
    stop(1);

    reset();
    active_index = -1;
    mi_screen_start(&dev);
    tick();
    assert(pending && !handler && !warnings);
    active_index = 3;
    inline_event = drain_event = true;
    tick();
    assert(scans == 3 && attempts == 1 && !pending && !warnings);
    expect(1, 1);
    stop(1);
    expect(0, 2);

    reset();
    active_index = -1;
    mi_screen_start(&dev);
    assert(pending);
    stop(0);
    assert(scans == 1 && !warnings && !attempts);

    reset();
    active_index = -1;
    mi_screen_start(&dev);
    while (pending) tick();
    assert(scans == 30 && warnings == 1 && !attempts);
    expect(0, 0);
    stop(0);

    for (int i = 0; i < 5; i++) {
        reset();
        active_index = -1;
        defer = false;
        if (i == 0) missing = true;
        if (i == 1) disabled = true;
        if (i == 2) count = 0;
        if (i == 3) count = -EINVAL;
        mi_screen_start(&dev);
        assert(!pending && !attempts && warnings == 1);
        expect(0, 0);
        stop(0);
    }
    int faults[] = {-EEXIST, -EINVAL, 1};
    for (int i = 0; i < 3; i++) {
        reset();
        reg_error = faults[i];
        mi_screen_start(&dev);
        assert(!pending && attempts == 1 && warnings == 1);
        expect(0, 0);
        stop(0);
    }
    puts("PASS: thermal screen ABI, late events, probe retries, registration and teardown");
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel-root', type=Path)
    parser.add_argument('--source', type=Path, help='path to mi_thermal_screen.h')
    parser.add_argument('--zig', type=Path, help='use zig cc for the host test')
    args = parser.parse_args()
    local = Path(__file__).resolve().with_name('mi_thermal_screen.h')
    source = args.source
    if source is None and not args.kernel_root and local.exists():
        source = local
    if source is None:
        root = args.kernel_root or local.parents[3]
        source = root / 'drivers/thermal/xiaomi/mi_thermal_screen.h'
    body = '\n'.join(line for line in source.read_text(encoding='utf-8').splitlines()
                     if not line.lstrip().startswith('#include'))
    cc = [str(args.zig), 'cc'] if args.zig else ['cc']
    flags = ['-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter']
    if not args.zig:
        flags += ['-fsanitize=undefined', '-fno-sanitize-recover=undefined']
    with tempfile.TemporaryDirectory() as tmp:
        code = Path(tmp) / 'screen.c'
        exe = Path(tmp) / ('screen.exe' if os.name == 'nt' else 'screen')
        code.write_text(MOCKS + body + '\n' + TESTS, encoding='utf-8')
        subprocess.run([*cc, *flags, str(code), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
