#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile the Myron PD provider against a host transport, without a kernel build."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

# Order from Myron OS4.0.6. The holes in this range must stay reserved.
COMMON = """VERIFY_PROCESS VDM_VERSION VDM_VOLTAGE VDM_TEMP VDM_SESSION_SEED VDM_AUTH
VDM_VERIFIED VDM_REMOVE_COMP VDM_REVERSE_AUTH SUPPORT_KEEP_PDO VDM_NAK DATA_ROLE
CURRENT_STATE ADAPTER_ID""".split()
PROFILE = """ADAPTER_SVID PD_VERIFIED PDOS VDM_STATE PPS_MAX_CUR PPS_APDO_MAX
TYPEC_MODE TYPEC_CC_ORIENT SELECT_PPS_PDO FIXED_PD_VOLT PPS_STATUS - PPS_MAX_POWER
- - HAS_DP CID_STATUS OTG_PLUGIN CC_TOGGLE SNK_SRC_MODE CC_STATUS CC_SHORT_VBUS
PPS_PTF SUSPEND_SUPPORT ZIMI_CYPRESS GEAR_SHIFT""".split()

PRE = r"""
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t u32;
#define IS_ENABLED(k) ((k) || k##_MODULE)
#define READ_ONCE(x) (x)
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define spin_lock_irqsave(l,f) ((f) = 0)
#define spin_unlock_irqrestore(l,f) ((void)(f))
struct adsp_pd_protocol { int verify_process; };
static struct { int pdo_count, pdo_errno, select_mv, select_ma, select_errno; } adsp_pd_status;
static int reads, writes, last_id, error;
static size_t last_size;
static u32 payload;

static int adsp_pd_read_prop(int id, void *buf, size_t size)
{
    reads++;
    last_id = id;
    last_size = size;
    if (!error)
        memset(buf, 0, size);
    return error;
}

static int adsp_pd_write_prop(int id, void *buf, size_t size)
{
    writes++;
    last_id = id;
    assert(size == sizeof(payload));
    memcpy(&payload, buf, size);
    return error;
}
"""

MAIN = r"""
_Static_assert(PROTOCOL_PD_MAX_PDO_NUMS == 7, "PDO count");
_Static_assert(sizeof(struct pd_pdo) == 16 && offsetof(struct pd_pdo, pdo_type) == 12,
               "ADSP PDO layout");
int main(void)
{
    struct pd_pdo caps[7];
    struct adsp_pd_protocol pd = {0};
    unsigned int svid;
    assert(adsp_pd_protocol_get_pdos(NULL, 7, &pd) == -EINVAL);
    assert(adsp_pd_protocol_get_pdos(caps, 0, &pd) == -EINVAL);
    assert(adsp_pd_protocol_get_pdos(caps, 8, &pd) == -EINVAL && reads == 0);
    assert(!adsp_pd_protocol_get_adapter_svid(&svid, &pd));
    assert(last_id == EXPECT_SVID && last_size == 4);
    assert(!adsp_pd_protocol_get_pdos(caps, 7, &pd));
    assert(last_id == EXPECT_SVID + 2 && last_size == 112 && reads == 2);
    error = -EIO;
    assert(adsp_pd_protocol_get_pdos(caps, 1, &pd) == -EIO);
    assert(last_size == 16 && adsp_pd_status.pdo_errno == error && !writes);
    error = 0;
    /* Nezha has separate selection callbacks in test-nezha-pd-auth.py. */
    if (!IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA)) {
        pd.verify_process = 1;
        assert(!adsp_pd_protocol_set_fixed_pd_volt(5000, &pd) && !writes);
        pd.verify_process = 0;
        assert(!adsp_pd_protocol_set_fixed_pd_volt(5000, &pd));
        assert(last_id == EXPECT_SVID + 9 && payload == 5000 && writes == 1);
        assert(!adsp_pd_protocol_select_pps_pdo(5000, 500, &pd));
        assert(last_id == EXPECT_SVID + 8 && payload == ((250u << 16) | 10) && writes == 2);
    }
}
"""


def extract(source, pattern):
    found = re.search(pattern, source, re.M | re.S)
    if not found:
        raise ValueError(f"Missing production declaration matching {pattern}")
    return found.group() + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel-root", type=Path, default=Path(__file__).resolve().parents[1])
    root = parser.parse_args().kernel_root / "drivers/power/supply/mca"
    pd = (root / "mca_protocol/protocol_pd/qcom_tcpc/qcom_adsp_pd_protocol.c").read_text()
    header = (root / "include/mca/protocol/protocol_pd_class.h").read_text()
    code = PRE + extract(header, r"^#define PROTOCOL_PD_MAX_PDO_NUMS[^\n]+")
    code += extract(header, r"^struct pd_pdo\s*\{.*?^\};")
    for enum in ("adsp_pd_prop", "nezha_pd_prop"):
        code += extract(pd, rf"^enum {enum}\s*\{{.*?^\}};")
    for name in ("read_profile_prop", "protocol_get_adapter_svid", "protocol_get_pdos",
                 "protocol_set_fixed_pd_volt", "protocol_select_pps_pdo"):
        code += extract(pd, rf"^static int adsp_pd_{name}\(.*?^\}}")
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "pd-test"
        for target, myron, os406, nezha in (("Myron OS4.0.6", 1, 1, 0), ("Myron OS3", 1, 0, 0),
                                            ("Nezha", 0, 0, 1), ("legacy", 0, 0, 0)):
            first = 0x21012 if os406 else 0x21010
            ids = {"USB_REAL_TYPE": 0x2000c}
            ids.update((name, i) for i, name in enumerate(COMMON, 0x21002))
            ids.update((name, i) for i, name in enumerate(PROFILE, first) if name != "-")
            checks = "".join(f'_Static_assert(PD_PROP_{k} == {v:#x}, "{k}");\n'
                             for k, v in ids.items())
            subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Werror",
                            f"-DCONFIG_TARGET_PRODUCT_MYRON={myron}",
                            "-DCONFIG_TARGET_PRODUCT_MYRON_MODULE=0",
                            *(["-DCONFIG_XIAOMI_MCA_MYRON_OS406=1"] if os406 else []),
                            f"-DCONFIG_TARGET_PRODUCT_NEZHA={nezha}",
                            "-DCONFIG_TARGET_PRODUCT_NEZHA_MODULE=0",
                            f"-DEXPECT_SVID={0x21012 if nezha else first}", "-x", "c",
                            "-", "-o", str(exe)], input=code + checks + MAIN, text=True, check=True)
            subprocess.run([str(exe)], check=True, timeout=15)
            print(f"PASS {target} PD routing, {len(ids)} property IDs and PDO layout")


if __name__ == "__main__":
    main()
