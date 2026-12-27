#!/usr/bin/env python3
"""Host regression for the real DWC3/UCSI callbacks, with mock class/UDC APIs."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile


kernel = Path(sys.argv[1])
usb = kernel / 'drivers/usb'
dw = (usb / 'dwc3/dwc3-qcom.c').read_text()
uc = (usb / 'typec/ucsi/ucsi.c').read_text()
header = (usb / 'typec/ucsi/ucsi.h').read_text()
for field, offset, width in [('CONNECTED', 19, 1), ('PARTNER_FLAG_USB', 21, 1), ('PARTNER_TYPE', 29, 3)]:
    if not any('UCSI_CONSTAT_' + field in line and f'UCSI_DECLARE_BITFIELD(0, {offset}, {width})' in line
               for line in header.splitlines()):
        raise RuntimeError('recheck status bit layout')
if 'ucsi_sync_myron_peripheral(con, ret);' not in uc or 'if (!ucsi_myron_peripheral(con))' not in uc:
    raise RuntimeError('missing UCSI hook')
if 'dwc3_qcom_register_peripheral(qcom);' not in dw or 'dwc3_qcom_unregister_peripheral(qcom);' not in dw:
    raise RuntimeError('missing DWC3 hook')

src = r'''
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct fwnode_handle { int refs; };
struct device { bool tagged; bool of_node; };
struct ucsi { struct device *dev; };
struct ucsi_connector { struct ucsi *ucsi; int num; uint32_t status; };
struct usb_gadget { bool pulled_up; int changes; };
enum usb_role { USB_ROLE_NONE, USB_ROLE_HOST, USB_ROLE_DEVICE };
struct usb_role_switch;
struct usb_role_switch_desc {
	struct device *fwnode;
	int (*set)(struct usb_role_switch *, enum usb_role);
	void *driver_data;
};
struct usb_role_switch {
	struct usb_role_switch_desc desc;
	enum usb_role current;
	int refs;
	bool registered;
};
struct dwc3_qcom {
	struct device *dev;
	struct { struct usb_gadget *gadget; } dwc;
	struct usb_role_switch *peripheral_sw;
	int mode;
	bool data_seen, data_attached;
};

static struct usb_role_switch controller;
static struct fwnode_handle connector;
static bool has_node = true, fail_register;
static int changes;
#define USB_DR_MODE_PERIPHERAL 2
#define dev_fwnode(dev) (dev)
#define of_device_is_compatible(ok, str) ((ok) && !strcmp((str), "qcom,kaanapali-dwc3"))
#define device_property_read_bool(d,k) ((d)->tagged)
#define DEFINE_MUTEX(var) int var
#define mutex_lock(m) assert((*m)++ == 0)
#define mutex_unlock(m) assert(--(*m) == 0)
#define dev_warn_ratelimited(...) ((void)0)
#define dev_warn(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_info_ratelimited(...) ((void)0)
#define IS_ERR(p) ((intptr_t)(p) == -1)
#define IS_ERR_OR_NULL(p) (!(p) || IS_ERR(p))
#define usb_role_switch_get_drvdata(s) ((s)->desc.driver_data)
#define usb_role_switch_set_drvdata(s,v) ((s)->desc.driver_data = (v))
#define UCSI_CONSTAT_PARTNER_TYPE_DFP 1
#define CONNECTED(v) (((v) >> 19) & 1u)
#define PARTNER_FLAG_USB(v) (((v) >> 21) & 1u)
#define PARTNER_TYPE(v) (((v) >> 29) & 7u)
#define UCSI_CONSTAT(con, name) name((con)->status)

static struct fwnode_handle *ucsi_find_fwnode(struct ucsi_connector *con)
{
	assert(con->num == 1);
	if (!has_node) return NULL;
	connector.refs++;
	return &connector;
}
static void fwnode_handle_put(struct fwnode_handle *node) { assert(--node->refs == 0); }
static struct usb_role_switch *fwnode_usb_role_switch_get(struct fwnode_handle *node)
{
	assert(node->refs == 1);
	if (!controller.registered) return (void *)-1;
	controller.refs++;
	return &controller;
}
static void usb_role_switch_put(struct usb_role_switch *sw) { assert(--sw->refs == 0); }
static enum usb_role usb_role_switch_get_role(struct usb_role_switch *sw) { return sw->current; }
static int usb_role_switch_set_role(struct usb_role_switch *sw, enum usb_role role)
{
	int ret = sw->desc.set(sw, role);
	if (!ret) { sw->current = role; changes++; }
	return ret;
}
static struct usb_role_switch *usb_role_switch_register(struct device *dev,
							struct usb_role_switch_desc *desc)
{
	assert(dev == desc->fwnode);
	if (fail_register) return (void *)-1;
	controller.desc = *desc;
	controller.registered = true;
	return &controller;
}
static void usb_role_switch_unregister(struct usb_role_switch *sw)
{
	assert(sw->desc.driver_data == NULL);
	sw->registered = false;
}
static void usb_udc_vbus_handler(struct usb_gadget *gadget, bool on)
{
	assert(gadget->pulled_up != on);
	gadget->pulled_up = on;
	gadget->changes++;
}
'''
src += dw[dw.index('static DEFINE_MUTEX(dwc3_qcom_peripheral_lock)'):dw.index('static int dwc3_qcom_probe(')]
src += uc[uc.index('static bool ucsi_myron_peripheral('):uc.index('static int ucsi_get_connector_status(')]
src += r'''
#define CONN (1u << 19)
#define USB (1u << 21)
#define DFP (1u << 29)
#define UFP (2u << 29)
#define DATA (CONN | USB | DFP)
#define STEP(bits, length) do { \
	c.status = (bits); ucsi_sync_myron_peripheral(&c, (length)); \
	assert(!connector.refs && !controller.refs); \
} while (0)
int main(void)
{
	struct device dev = { .tagged = true, .of_node = true };
	struct usb_gadget g = { .pulled_up = true };
	struct dwc3_qcom q = { .dev = &dev, .dwc = { .gadget = &g } };
	struct ucsi u = { .dev = &dev };
	struct ucsi_connector c = { .ucsi = &u, .num = 1 };

	/* No provider, wrong mode, failed registration, and no UCSI in recovery. */
	STEP(DATA, 16);
	dwc3_qcom_register_peripheral(&q);
	assert(!controller.registered);
	q.mode = USB_DR_MODE_PERIPHERAL;
	fail_register = true;
	dwc3_qcom_register_peripheral(&q);
	assert(!controller.registered && !q.peripheral_sw);
	fail_register = false;
	dwc3_qcom_register_peripheral(&q);
	assert(controller.registered && g.pulled_up && !g.changes);

	/* Unknown initial state, wall charging, late node, other board/port. */
	STEP(0, 16); STEP(CONN, 16); STEP(CONN | USB, 16); STEP(CONN | DFP, 16);
	STEP(DATA, 3); STEP(DATA, -ETIMEDOUT); STEP(CONN | USB | UFP, 16);
	dev.tagged = false; STEP(DATA, 16); dev.tagged = true;
	c.num = 2; STEP(DATA, 16); c.num = 1;
	has_node = false; STEP(DATA, 16); has_node = true;
	assert(!changes && !q.data_seen && g.pulled_up && !g.changes);

	/* Initial handover never tears down existing ADB. */
	STEP(DATA, 16); STEP(DATA, 16);
	assert(changes == 1 && q.data_seen && g.pulled_up && !g.changes);
	STEP(CONN, 16); STEP(CONN | DFP, 16); STEP(0, 0); STEP(0, -EIO);
	assert(changes == 1 && g.pulled_up && !g.changes);
	assert(controller.desc.set(&controller, USB_ROLE_HOST) == -EOPNOTSUPP);

	/* Stale flags on detach, repeated disconnect, wall, data reconnect. */
	STEP(USB | DFP, 16); STEP(0, 16);
	assert(changes == 2 && !g.pulled_up && g.changes == 1);
	STEP(CONN, 16); STEP(CONN | DFP, 16); STEP(CONN | USB | UFP, 16);
	assert(changes == 2 && !g.pulled_up && g.changes == 1);
	STEP(DATA, 16); STEP(DATA, 16);
	assert(changes == 3 && g.pulled_up && g.changes == 2);
	for (int i = 0; i < 128; ++i) { STEP(0, 16); STEP(DATA, 16); }
	assert(g.pulled_up && g.changes == 258);
	dwc3_qcom_unregister_peripheral(&q);
	assert(!controller.registered && controller.desc.set(&controller, USB_ROLE_NONE) == -ENODEV);
	STEP(0, 16);
	assert(g.pulled_up && g.changes == 258);
	puts("PASS myron USB callback simulation: recovery, late/unknown UCSI, stale flags, detach, wall, reconnect, unbind");
}
'''
with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / 'test'
    subprocess.run([os.environ.get('HOSTCC', 'cc'), '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    '-x', 'c', '-', '-o', str(exe)], input=src, text=True, check=True)
    subprocess.run([str(exe)], check=True)
