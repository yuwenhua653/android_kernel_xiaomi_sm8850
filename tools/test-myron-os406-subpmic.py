#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host regression test for Myron OS4.0.6 sub-PMIC routing and legacy sync.

Run in the kernel root or pass --kernel-root PATH or --source FILE. Builds
extracted production functions against a synchronous mock, without kernel
headers, privileged operations, or a phone. Does not test actual ADSP firmware.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

DRIVER = Path("drivers/power/supply/mca/mca_qcom_subpmic_proxy/mca_qcom_subpmic_proxy.c")
# Paired property IDs checked independently against the original 6.12.118
# driver and Myron stock 6.12.69 mca_qcom_subpmic_proxy.ko GLINK call sites.
WIRE_IDS = {
    "OTG_CFG": (0x201A, 0x2010), "CID_CFG": (0x201B, 0x2011),
    "BOOST_VOLTAGE": (0x2010, 0x2012), "QC_VOLT": (0x2011, 0x2013),
    "AICL_ENABLE": (0x2012, 0x2014), "RERUN_AICL": (0x2013, 0x2015),
    "RESTART_AICL": (0x2014, 0x2016), "USB_AICL_CONT_THD": (0x2015, 0x2017),
    "OPT_FWS": (0x2016, 0x2019), "USB_ADAP_OVERRIDE": (0x2017, 0x201A),
    "QC3_VOLT": (0x2018, 0x201B), "INPUT_SUSPEND": (0x2019, 0x201C),
    "CP_STATE": (0x201C, 0x201D), "QC_VOLT_CMD": (0x201D, 0x201E),
    "LPD_SBU1": (0x201E, 0x201F), "LPD_SBU2": (0x201F, 0x2020),
    "LPD_CC1": (0x2020, 0x2021), "LPD_CC2": (0x2021, 0x2022),
    "LPD_DP": (0x2022, 0x2023), "LPD_DM": (0x2023, 0x2024),
    "LPD_CONTROL": (0x2024, 0x2025), "LPD_UART_CONTROL": (0x2025, 0x2026),
    "PACK_VBAT": (0x2026, 0x2027), "PACK_IBAT": (0x2027, 0x2028),
    "EU_MODEL": (0x2028, 0x2029), "AICL_STATUS": (0x2029, 0x202A),
    "PACK_TBAT": (0x202A, 0x202B),
    "CHG_STATUS": (0x2001, 0x2001), "ENABLE_CHARGING": (0x2003, 0x2003),
    "INPUT_CURR_LIMIT": (0x2008, 0x2008), "BUS_CURR": (0x20004, 0x20004),
}

PRELUDE = r"""
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint8_t u8;
typedef int spinlock_t;
struct device;
struct notifier_block { int dummy; };
struct list_head { void *next, *prev; };
struct work_struct { bool pending; };
struct delayed_work { struct work_struct work; };
#define mca_log_err(...) ((void)0)
#define mca_log_info(...) ((void)0)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define container_of(p,t,f) ((t *)((char *)(p)-offsetof(t,f)))
#define to_delayed_work(p) container_of(p,struct delayed_work,work)
#define system_wq NULL
#define msecs_to_jiffies(x) (x)
#define spin_lock_irqsave(l,f) do { assert(!*(l)); *(l)=1; (f)=1; } while(0)
#define spin_unlock_irqrestore(l,f) do { assert(*(l) && (f)); *(l)=0; } while(0)
_Static_assert(sizeof(bool) == 1 && sizeof(int) == 4, "host widths");
"""
MOCK = r"""
static struct qcom_subpmic dev;
static unsigned calls, fail_at, requeues;
static bool cp, remote_cid, change_generation, stop_mid_call;

static void queue_delayed_work(void *queue, struct delayed_work *w, unsigned delay)
{
    assert(!queue && w == &dev.sync_cfg_work && delay == 250);
    assert(!w->work.pending && !dev.stopping);
    w->work.pending = true;
    requeues++;
}

static int outcome(void)
{
    assert(!dev.sync_lock);
    if (++calls == fail_at) {
        if (change_generation) {
            dev.sync_generation++;
            dev.sync_retries = 0;
        }
        if (stop_mid_call)
            dev.stopping = true;
        return -EIO;
    }
    return 0;
}

static int platform_class_cp_get_present(unsigned role, bool *present)
{
    assert(!role && !calls);
    *present = cp;
    return outcome();
}

struct transfer {
    char op;
    unsigned id;
    size_t len;
    u32 word;
};
static struct transfer trace[5];
static unsigned count;

static int transfer(char op, unsigned id, void *value, size_t len)
{
    assert(count < 5 && (len == 1 || len == 4 || len == 16));
    struct transfer *t = &trace[count++];
    *t = (struct transfer){op, id, len, 0};
    int rc = outcome();
    if (op == 'W') {
        if (len == 16)
            assert(!memcmp(value, &dev.otg_cfg, len));
        memcpy(&t->word, value, len == 1 ? 1 : 4);
    } else if (!rc) {
        if (id == 0x2010) {
            assert(len == 4);
            u32 boost = 1;
            memcpy(value, &boost, 4);
        } else if (id == 0x2011) {
            assert(len == 1);
            memcpy(value, &remote_cid, 1);
        } else {
            assert(len == 4);
            int answer = 4075;
            memcpy(value, &answer, 4);
        }
    }
    return rc;
}
static int mca_adsp_glink_read_prop(int id, void *p, size_t n)
{
    return transfer('R', id, p, n);
}
static int mca_adsp_glink_write_prop(int id, void *p, size_t n)
{
    return transfer('W', id, p, n);
}
"""

TEST = r"""
static void reset(bool cid)
{
    dev = (struct qcom_subpmic) {
        .support_cid = cid, .cid_gpio_int = 0x11223344,
        .otg_cfg = {2, 3, 4, 5}, .eu_model = 1, .sync_generation = 9,
    };
    remote_cid = !cid;
    cp = true;
    fail_at = calls = count = requeues = 0;
    change_generation = stop_mid_call = false;
}

static void run(void)
{
    calls = count = requeues = 0;
    dev.sync_cfg_work.work.pending = false;
    qcom_subpmic_sync_cfg_work(&dev.sync_cfg_work.work);
    assert(!dev.sync_lock);
}

static void expect(unsigned i, char op, unsigned id, size_t len, unsigned value)
{
    assert(i < count && trace[i].op == op && trace[i].id == id);
    assert(trace[i].len == len && (op != 'W' || trace[i].word == value));
}

static void check_success(void)
{
    for (int bits = 0; bits < 8; ++bits) {
        bool cid = bits & 1;
        reset(cid);
        cp = !!(bits & 2);
        dev.eu_model = !!(bits & 4);
        dev.sync_retries = 9;
        run();
        assert(!requeues && !dev.sync_retries && calls == count + 1);
        assert(dev.cid_gpio_int == 0x11223344 && dev.otg_cfg.gpio_chip_type == 3);
        assert(dev.otg_cfg.vdd_boost_en == 4 && dev.otg_cfg.otg_ovp_en == 5);
        assert(dev.eu_model == !!(bits & 4));
#ifdef CONFIG_XIAOMI_MCA_MYRON_OS406
        assert(count == 4);
        expect(0,'W',0x201d,1,cp);
        expect(1,'R',0x2010,4,0);
        expect(2,'R',0x2011,1,0);
        expect(3,'W',0x2029,1,dev.eu_model);
        assert(dev.otg_cfg.otg_boost_src == 1 && dev.support_cid == remote_cid);
#else
        assert(count == (cid ? 4u : 2u));
        expect(0,'W',0x201c,1,cp);
        expect(1,'W',0x201a,16,2);
        if (cid) {
            expect(2,'W',0x201b,4,0x11223344);
            expect(3,'W',0x2028,1,dev.eu_model);
        }
        assert(dev.otg_cfg.otg_boost_src == 2 && dev.support_cid == cid);
#endif
    }
}

static void check_recovery(void)
{
    for (unsigned step = 1; step <= 5; ++step) {
        reset(true);
        fail_at = step;
        for (unsigned n = 0; n < 60; ++n) {
            run();
            assert(calls == step && requeues == 1 && dev.sync_retries == n + 1);
        }
        run();
        assert(calls == step && !requeues && dev.sync_retries == 60);
        fail_at = 0;
        run();
        assert(!dev.sync_retries && !requeues && count == 4);

        reset(true);
        dev.sync_retries = 8;
        fail_at = step;
        change_generation = true;
        run();
        assert(!requeues && !dev.sync_retries && calls == step);

        reset(true);
        stop_mid_call = true;
        fail_at = step;
        run();
        assert(!requeues && !dev.sync_retries && calls == step);
    }
    reset(true);
    dev.stopping = true;
    run();
    assert(!calls && !requeues);
}

static void check_callbacks(void)
{
    reset(false);
    assert(!qcom_subpmic_set_input_suspend(&dev, true));
    assert(!qcom_subpmic_set_input_suspend(&dev, false));
    assert(count == 2);
    expect(0,'W',SUBPMIC_PROP_INPUT_SUSPEND,1,1);
    expect(1,'W',SUBPMIC_PROP_INPUT_SUSPEND,1,0);
    count = 0;
    int v = 0;
    assert(!qcom_subpmic_get_pack_vbat(&dev, &v) && v == 4075);
    assert(!qcom_subpmic_get_pack_ibat(&dev, &v) && v == 4075);
    assert(!qcom_subpmic_get_pack_tbat(&dev, &v) && v == 4075);
    assert(count == 3);
    expect(0,'R',SUBPMIC_PROP_PACK_VBAT,4,0);
    expect(1,'R',SUBPMIC_PROP_PACK_IBAT,4,0);
    expect(2,'R',SUBPMIC_PROP_PACK_TBAT,4,0);

    /* A scalar callback must never receive the OS4 four-word ICL record. */
    reset(false);
    assert(qcom_subpmic_get_aicl_status(&dev, NULL) == -EINVAL && !calls);
    v = 17;
#ifdef CONFIG_XIAOMI_MCA_MYRON_OS406
    assert(qcom_subpmic_get_aicl_status(&dev, &v) == -EOPNOTSUPP);
    assert(!calls && !count && v == 17);
#else
    assert(!qcom_subpmic_get_aicl_status(&dev, &v) && v == 4075);
    expect(0,'R',0x2029,4,0);
    fail_at = 2;
    assert(qcom_subpmic_get_aicl_status(&dev, &v) == -EIO && v == 4075);
#endif
}

int main(void)
{
    check_success();
    check_recovery();
    check_callbacks();
    puts("PASS sync order, direction, payloads, field updates, bounded retries, generation, stop, suspend, pack reads and scalar AICL");
    return 0;
}
"""


def extract(text, pattern):
    match = re.search(pattern, text, re.M | re.S)
    if not match:
        raise ValueError("Cannot find production definition " + pattern)
    return match.group() + "\n"


def harness(text, myron):
    code = PRELUDE
    for item in ("enum mca_subpmic_prop", "struct qcom_subpmic_otg_cfg", "struct qcom_subpmic"):
        code += extract(text, r"^" + item + r"\s*\{.*?^\};")
    code += extract(text, r"^#define SUBPMIC_SYNC_RETRIES [^\n]+")
    for key, pair in WIRE_IDS.items():
        code += f'_Static_assert(SUBPMIC_PROP_{key} == {pair[myron]:#x}, "{key}");\n'
    code += MOCK
    for fn in ("sync_cfg_work", "set_input_suspend", "get_pack_vbat",
               "get_pack_ibat", "get_pack_tbat", "get_aicl_status"):
        code += extract(text, r"^static (?:void|int) qcom_subpmic_" + fn + r"\(.*?^\}")
    return code + TEST



def check_probe(root, exe):
    buck = root / "drivers/power/supply/mca/mca_strategy/strategy_charger/mca_strategy_buckchg.c"
    source = buck.read_text(encoding="utf-8")
    code = r"""
#include <assert.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdlib.h>
#define EPROBE_DEFER 517
#define MAIN_BUCK_CHARGER 0
#define pr_info(...) ((void)0)
typedef atomic_int atomic_t;
#define ATOMIC_INIT(x) (x)
#define atomic_xchg atomic_exchange
struct platform_device { int unused; };
static int ready_at, elapsed, probes, result;

static int platform_class_buckchg_ops_is_init_ok(int role)
{
    assert(role == MAIN_BUCK_CHARGER);
    return elapsed >= ready_at ? 1 : -ENODEV;
}
static void msleep(int ms)
{
    assert(ms == 20 && elapsed < 320 && !probes);
    elapsed += ms;
}
static int strategy_buckchg_class_probe(struct platform_device *pdev)
{
    assert(pdev && elapsed >= ready_at);
    probes++;
    return result;
}
"""
    code += extract(source, r"^static int myron_buckchg_probe\(.*?^\}")
    code += r"""
int main(int argc, char **argv)
{
    struct platform_device dev = {0};
    assert(argc == 3);
    ready_at = atoi(argv[1]);
    result = atoi(argv[2]);
    if (ready_at > 320) {
        assert(myron_buckchg_probe(&dev) == -EPROBE_DEFER);
        assert(elapsed == 320 && !probes);
        assert(myron_buckchg_probe(&dev) == -EPROBE_DEFER);
        assert(elapsed == 320 && !probes);
        elapsed = ready_at;
    }
    assert(myron_buckchg_probe(&dev) == result && probes == 1);
    if (ready_at <= 320)
        assert(elapsed == ((ready_at + 19) / 20) * 20);
    return 0;
}
"""
    subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Werror", "-x", "c",
                    "-", "-o", str(exe)], input=code, text=True, check=True)
    for ready_at in (0, 1, 20, 125, 319, 320, 321, 2000):
        for status in (0, -19, -517):
            subprocess.run([str(exe), str(ready_at), str(status)], check=True, timeout=5)
    print("PASS bounded first probe, immediate deferral on retry and probe return codes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel-root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--source", type=Path)
    args = parser.parse_args()
    src = args.source or args.kernel_root / DRIVER
    text = src.read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory() as folder:
        cfile, exe = Path(folder) / "test.c", Path(folder) / "test"
        if not args.source:
            check_probe(args.kernel_root, exe)
        for myron in (False, True):
            label = "Myron OS4.0.6" if myron else "Legacy"
            cfile.write_text(harness(text, myron), encoding="utf-8")
            flags = ["-DCONFIG_TARGET_PRODUCT_MYRON=1"]
            if myron:
                flags.append("-DCONFIG_XIAOMI_MCA_MYRON_OS406=1")
            subprocess.run([os.getenv("CC", "cc"), "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-parameter", *flags,
                            str(cfile), "-o", str(exe)], check=True)
            print(f"{label} ({len(WIRE_IDS)} property checks)", flush=True)
            subprocess.run([str(exe)], check=True, timeout=10)


if __name__ == "__main__":
    main()
