#!/usr/bin/env python3
"""Exercise the actual MCA functions with mocked GLINK, workqueue and uevents.
Usage: python3 test_usb_detach.py PATH_TO_KERNEL_TREE
No build products are written in the source tree. No device access.
"""
import os
import re
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sources = Path(sys.argv[1]) / "drivers/power/supply/mca" if len(sys.argv) == 2 else Path("drivers/power/supply/mca")
proxy = (sources / "mca_qcom_subpmic_proxy/mca_qcom_subpmic_proxy.c").read_text()
gauge = (sources / "mca_strategy/strategy_fg/mca_strategy_fg.c").read_text()

def fn(code, name):
    match = re.search(r"^static (?:void|bool|int) " + re.escape(name) + r"\([^;{}]*\)\s*\{.*?^\}", code, re.M|re.S)
    if not match:
        raise ValueError("Function not found: " + name)
    return match.group() + "\n"

pre = r"""
#include <stdbool.h>
#include <stddef.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned int u32;
#define READ_ONCE(x) (x)
#define container_of(p,t,f) ((t *)((char *)(p) - offsetof(t,f)))
#define to_delayed_work(p) container_of(p, struct delayed_work, work)
#define msecs_to_jiffies(x) (x)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
static int fails;
#define CHECK(expr) do { if (!(expr)) { \
  fprintf(stderr,"FAIL line %d: %s\n", __LINE__, #expr); ++fails; \
} } while(0)
enum {
 SUBPMIC_PROP_USB_ONLINE = 1, SUBPMIC_PROP_USB_REAL_TYPE,
 MCA_EVENT_TYPE_HW_INFO, MCA_EVENT_PMIC_INIT_DONE, MCA_EVENT_TYPE_CHARGER_CONNECT,
 MCA_EVENT_USB_CONNECT, MCA_EVENT_USB_DISCONNECT, MCA_EVENT_TYPE_CHARGE_TYPE,
 MCA_EVENT_CHARGE_TYPE_CHANGE, MCA_EVENT_CHARGE_STATUS, SUBPMIC_RAW_CODE_GLINK_DOWN,
 MCA_EVENT_TYPE_BATTERY_INFO, MCA_EVENT_BATTERY_STS_CHANGE,
 MAIN_BUCK_CHARGER,
};
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
       POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
       POWER_SUPPLY_STATUS_FULL };
struct work_struct { int dummy; };
struct delayed_work { int pending; int delay; struct work_struct work; };
struct qcom_subpmic {
  void *dev, *workqueue;
  struct delayed_work update_usb_type_work, sync_cfg_work;
  int state_lock, online, real_type, glink_down, init_ok;
  bool online_valid, stopping, support_multi_bc12, cfg_ready;
  u32 link_epoch;
};
struct strategy_fg {
  int batt_ui_soc, batt_temperature, chg_status, pack_vbat, pack_ibat, pack_tbat;
};
struct strategy_fg_device {
  int reported_status, reported_soc, reported_temp;
  struct strategy_fg fg;
};
static struct qcom_subpmic sc0;
static int link_up, wire, charger_type, online_error, type_error, pd_active, pd_other;
static int lose_epoch, stop_in_read, reads, type_reads, sends, disconnects, connects,
           stops, relaxations, battery_events, active_writes, ready;
static void mutex_lock(int *m) { CHECK(*m == 0); ++*m; }
static void mutex_unlock(int *m) { CHECK(*m == 1); --*m; }
static int mca_adsp_glink_is_up(void) { return link_up; }
static int mca_adsp_glink_read_prop(int id, int *p, size_t n)
{
  CHECK(sc0.state_lock == 0);
  CHECK(n == sizeof(*p));
  if (lose_epoch) { ++sc0.link_epoch; lose_epoch = 0; }
  if (stop_in_read) { sc0.stopping = true; stop_in_read = 0; }
  if (id == SUBPMIC_PROP_USB_ONLINE) { ++reads; *p = wire; return online_error; }
  CHECK(id == SUBPMIC_PROP_USB_REAL_TYPE);
  ++type_reads; *p = charger_type; return type_error;
}
static int queue_delayed_work(void *q, struct delayed_work *w, int ms)
{
  CHECK(!sc0.stopping);
  if (w->pending) return 0;
  w->pending = 1; w->delay = ms;
  return 1;
}
static void cancel_delayed_work(struct delayed_work *w) { w->pending = 0; }
static void qcom_subpmic_stop_charge(struct qcom_subpmic *sc)
{ CHECK(!sc->state_lock); ++stops; }
static void protocol_class_pd_get_pd_active(int port, int *v)
{ CHECK(port == 1); *v = pd_other; }
static void protocol_class_pd_set_pd_active(int port, int v)
{ CHECK(!sc0.state_lock && port == 0); pd_active = v; ++active_writes; }
static void pm_relax(void *dev) { CHECK(!sc0.state_lock); ++relaxations; }
static void mca_event_block_notify(int type, int event, void *data)
{
  CHECK(!sc0.state_lock);
  ++sends;
  if (event == MCA_EVENT_USB_DISCONNECT) {
    CHECK(type == MCA_EVENT_TYPE_CHARGER_CONNECT);
    CHECK(!pd_active);
    ++disconnects;
  }
  if (event == MCA_EVENT_USB_CONNECT) ++connects;
  if (event == MCA_EVENT_PMIC_INIT_DONE) ++ready;
  if (event == MCA_EVENT_BATTERY_STS_CHANGE) ++battery_events;
}
static void platform_class_buckchg_ops_get_pack_vbat(int id, int *v) {}
static void platform_class_buckchg_ops_get_pack_ibat(int id, int *v) {}
static void platform_class_buckchg_ops_get_pack_tbat(int id, int *v) {}
"""

spec = r"""
static void reset(void)
{
  sc0 = (struct qcom_subpmic) {
    .link_epoch=3, .online=1, .online_valid=true, .real_type=2, .init_ok=1,
    .cfg_ready=true
  };
  wire = link_up = pd_active = 1;
  charger_type = 2;
  online_error = type_error = pd_other = lose_epoch = stop_in_read = 0;
  reads = type_reads = sends = disconnects = connects = stops = relaxations = 0;
  battery_events = active_writes = ready = 0;
}

static void run_worker(void)
{
  sc0.update_usb_type_work.pending = 0;
  qcom_subpmic_update_usb_type_work(&sc0.update_usb_type_work.work);
}
int main(void)
{
  int out = 17;
  struct delayed_work *w = &sc0.update_usb_type_work;
  struct strategy_fg_device fg1 = {.fg = {13, 250, POWER_SUPPLY_STATUS_CHARGING}};
  struct strategy_fg_device fg2 = fg1;
  reset();
  /* A notification runs too early. Subsequent polls must recheck offline. */
  run_worker();
  CHECK(!sends && !w->pending && sc0.online == 1);
  wire = 0; charger_type = 0;
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && out == 0);
  CHECK(w->pending && w->delay == 0 && !sends && !stops && sc0.online == 1);
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && w->pending == 1);
  run_worker();
  CHECK(sc0.online_valid && !sc0.online && !pd_active && disconnects == 1);
  CHECK(!connects && stops == 1 && relaxations == 1 && !w->pending);
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && !w->pending);
  run_worker();
  CHECK(disconnects == 1 && active_writes == 1 && stops == 1);
  wire = 1; charger_type = 2;
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && out == 1 && !w->pending);
  CHECK(!connects); /* A read alone must never start charging. */
  run_worker();
  CHECK(pd_active && connects == 1 && sc0.online);
  reset();
  wire = 0;
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && w->pending);
  wire = 1; /* No lasting falling edge. */
  run_worker();
  CHECK(sc0.online && !sends && !stops && !w->pending);
  reset();
  wire = 9; out = 17;
  CHECK(qcom_subpmic_get_online(&sc0, &out) == -EPROTO);
  CHECK(out == 17 && !w->pending && !sends);
  wire = 0; online_error = -ETIMEDOUT;
  CHECK(qcom_subpmic_get_online(&sc0, &out) == -ETIMEDOUT);
  CHECK(out == 17 && !w->pending && !sends && !stops);
  online_error = 0; lose_epoch = 1;
  CHECK(qcom_subpmic_get_online(&sc0, &out) == -ENOTCONN);
  CHECK(out == 17 && !w->pending && !sends && !sc0.state_lock);
  out = 17; stop_in_read = 1;
  CHECK(qcom_subpmic_get_online(&sc0, &out) == -ENOTCONN);
  CHECK(out == 17 && !w->pending && !sends && !sc0.state_lock);
  reset();
  sc0.glink_down = 1;
  CHECK(qcom_subpmic_get_online(&sc0, &out) == -ENOTCONN && reads == 0);
  reset();
  sc0.support_multi_bc12 = true; pd_other = 1; wire = 0;
  run_worker();
  CHECK(!sends && !reads && !stops);
  reset();
  wire = 0; type_error = -EIO;
  run_worker();
  CHECK(!sc0.online_valid && !sc0.init_ok && !ready && !connects && !pd_active);
  CHECK(disconnects == 1 && stops == 1 && relaxations == 1);
  CHECK(w->pending && w->delay == 500 && type_reads == 1);
  run_worker();
  CHECK(disconnects == 1 && active_writes == 1 && relaxations == 1);
  reset();
  wire = 0;
  CHECK(!qcom_subpmic_get_online(&sc0, &out) && w->pending);
  link_up = 0;
  qcom_subpmic_glink_down_cb(&sc0);
  CHECK(!w->pending && !sc0.online_valid && !sc0.cfg_ready && !sc0.init_ok);
  CHECK(!pd_active && disconnects == 1 && stops == 1 && relaxations == 1);
  run_worker();
  CHECK(disconnects == 1 && !connects);
  reset();
  strategy_fg_report_battery_status_changed(&fg1.fg);
  strategy_fg_report_battery_status_changed(&fg1.fg);
  CHECK(battery_events == 1);
  fg1.fg.chg_status = POWER_SUPPLY_STATUS_DISCHARGING;
  strategy_fg_report_battery_status_changed(&fg1.fg);
  CHECK(battery_events == 2);
  fg1.fg.chg_status = POWER_SUPPLY_STATUS_UNKNOWN;
  strategy_fg_report_battery_status_changed(&fg1.fg);
  fg1.fg.chg_status = POWER_SUPPLY_STATUS_DISCHARGING;
  strategy_fg_report_battery_status_changed(&fg1.fg);
  CHECK(battery_events == 2);
  fg1.fg.chg_status = POWER_SUPPLY_STATUS_CHARGING;
  strategy_fg_report_battery_status_changed(&fg1.fg);
  CHECK(battery_events == 3);
  strategy_fg_report_battery_status_changed(&fg2.fg);
  CHECK(battery_events == 4);
  ++fg2.fg.batt_ui_soc;
  strategy_fg_report_battery_status_changed(&fg2.fg);
  fg2.fg.batt_temperature += 10;
  strategy_fg_report_battery_status_changed(&fg2.fg);
  CHECK(battery_events == 6);
  if (fails) { fprintf(stderr, "%d checks failed\n", fails); return 1; }
  puts("PASS: early notify, detach/reattach, transient sample, bad input, epoch, teardown, secondary PD, type fault, GLINK down, gauge notifications");
  return 0;
}
"""

production = ''.join(fn(proxy, "qcom_subpmic_" + s) for s in (
    "read_usb_online", "session_valid", "get_online", "update_usb_type_work", "glink_down_cb"))
production += fn(gauge, "strategy_fg_report_battery_status_changed")
with TemporaryDirectory(prefix="mca-detach-") as temp:
    c = Path(temp)/"test.c"
    exe = Path(temp)/"test"
    c.write_text(pre + production + spec)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    str(c), "-o", str(exe)], check=True)
    sys.exit(subprocess.run([str(exe)]).returncode)
