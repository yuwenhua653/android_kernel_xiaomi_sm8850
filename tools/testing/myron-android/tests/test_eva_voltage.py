#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Link Canoe CAMCC and EVACC separately and exercise the public MMRM lookup.

Pass a second (unpatched) kernel tree to reproduce the old failure as a control.
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

STUBS = r"""
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include "dt-bindings/regulator/qcom,rpmh-regulator-levels.h"

#define BIT(x) (1u << (x))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define DIV_ROUND_CLOSEST(x, y) (((x) + (y)/2) / (y))
#define HZ_PER_KHZ 1000UL
#define pr_err_ratelimited(...) ((void)0)
#define IS_ERR_OR_NULL(p) (!(p) || (unsigned long)(p) >= -4095UL)
#define __clk_get_hw(c) ((c)->hw)
#define clk_hw_get_parent(h) ((h)->parent)
#define IS_REACHABLE(opt) ((opt) == 1 || ((opt) == 2 && BUILD_MODULE))
struct clk_hw { const char *name; struct clk_hw *parent; };
struct clk { struct clk_hw *hw; };
struct clk_ops {};
struct clk_init_data {};
struct notifier_block {};
struct fake_clock { struct { struct clk_hw hw; } clkr; };
"""

EVACC_TEST_API = r"""
struct clk_hw *eva_source(void)
{
    struct clk_hw *hw = &eva_cc_mvs0_clk_src.clkr.hw;
    hw->parent = &eva_cc_pll0.clkr.hw;
    assert(canoe_rate_level(canoe_clock_vote(hw), 1650000000UL) == 256);
    return hw;
}
"""

CHECKS = r"""
#if LINK_EVA
struct clk_hw *eva_source(void);
#endif

int main(void)
{
    struct clk_hw fake = { .name = "eva_cc_mvs0_clk_src" };
    struct clk_hw branch = { .parent = &cam_cc_icp_0_clk_src.clkr.hw };
    struct clk c = { &branch };
    assert(qcom_clk_get_voltage(NULL, 1) == -EINVAL);
    assert(qcom_clk_get_voltage((struct clk *)-1L, 1) == -EINVAL);
    assert(qcom_clk_get_voltage(&c, 740000000) == 128);
    assert(qcom_clk_get_voltage(&c, 1000000500) == -ERANGE);
    c.hw = &fake;
    assert(qcom_clk_get_voltage(&c, 1050000000) == -EOPNOTSUPP);
#if LINK_EVA
    const int corners[] = { 56, 64, 128, 192, 256 };
    branch.parent = eva_source();
    for (size_t i = 0; i < ARRAY_SIZE(corners); i++) {
        unsigned long hz = (350 + i * 50) * 3000000UL;
        c.hw = branch.parent;
        assert(qcom_clk_get_voltage(&c, hz) == (LEGACY ? -EOPNOTSUPP : corners[i]));
        c.hw = &branch;
        assert(qcom_clk_get_voltage(&c, hz + 499) == (LEGACY ? -EOPNOTSUPP : corners[i]));
        int next = i + 1 == ARRAY_SIZE(corners) ? -ERANGE : corners[i + 1];
        assert(qcom_clk_get_voltage(&c, hz + 500) == (LEGACY ? -EOPNOTSUPP : next));
    }
    /* An out-of-range core vote must not fall through to the higher-capacity PLL. */
    assert(qcom_clk_get_voltage(&c, 2000000000UL) == (LEGACY ? -EOPNOTSUPP : -ERANGE));
    assert(qcom_clk_get_voltage(&c, ULONG_MAX) == (LEGACY ? -EOPNOTSUPP : -ERANGE));
#endif
    return 0;
}
"""


def extract(text, pattern):
    found = re.search(pattern, text, re.MULTILINE | re.DOTALL)
    if not found:
        raise ValueError(pattern)
    return found.group() + "\n"


def controller(path, kind, legacy):
    hdr = (path / "clk-canoe-vdd.h").read_text()
    src = (path / (kind + "cc-canoe.c")).read_text()
    body = STUBS + hdr[hdr.index("\n", hdr.index("#include <dt-bindings/regulator/")):
                       hdr.index("static const struct canoe_supplies canoe_supplies;")]
    votes = extract(src, rf"^static struct canoe_vdd_clock {kind}_votes\[\] = \{{.*?^\}};")
    for name in re.findall(r"CANOE_VOTE\((\w+),", votes):
        body += f'static struct fake_clock {name} = {{ .clkr.hw.name = "{name}" }};\n'
    body += "".join(re.findall(r"^static const struct canoe_rate_limit \w+\[\] = \{.*?^\};\n",
                               src, re.MULTILINE | re.DOTALL)) + votes
    body += "static const struct canoe_supplies canoe_supplies = {\n"
    body += extract(src, r"^\s*\.votes = [^,]+,\s*\.nvotes = [^,]+,") + "};\n"
    body += extract(hdr, r"^static int canoe_rate_level\(.*?^\}")
    body += extract(hdr, r"^static struct canoe_vdd_clock \*canoe_clock_vote\(.*?^\}")
    if kind == "cam":
        return body + extract(src, r"^int qcom_clk_get_voltage\(.*?^\}") + CHECKS
    if not legacy:
        assert "EXPORT_SYMBOL_GPL(qcom_canoe_eva_clk_get_voltage);" in src
        body += extract(src, r"^int qcom_canoe_eva_clk_get_voltage\(.*?^\}")
    return body + EVACC_TEST_API


def run(kernel, legacy=False):
    path = kernel / "drivers/clk/qcom"
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for kind in ("cam", "eva"):
            (work / (kind + ".c")).write_text(controller(path, kind, legacy))
        # 0 = n, 1 = y, 2 = m. Omit the EVACC object when unreachable.
        for module, eva in ([(1, 1)] if legacy else [(1, 1), (1, 2), (0, 1), (0, 2), (1, 0)]):
            link = int(eva == 1 or (eva == 2 and module))
            cmd = ["cc", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=undefined",
                   "-fno-sanitize-recover=all", "-iquote", str(kernel.resolve() / "include"),
                   f"-DBUILD_MODULE={module}", f"-DCONFIG_SM_EVACC_CANOE={eva}",
                   f"-DLINK_EVA={link}", f"-DLEGACY={int(legacy)}", "cam.c"]
            subprocess.run(cmd + (["eva.c"] if link else []) + ["-o", "test"], cwd=tmp, check=True)
            subprocess.run(["./test"], cwd=tmp, check=True)
    if legacy:
        print("PASS baseline: all five valid EVA rates reproduce -EOPNOTSUPP through CAMCC")
    else:
        print("PASS separate CAMCC and EVACC: five corners, Fmax errors, parent lookup, unreachable EVACC")


if __name__ == "__main__":
    if len(sys.argv) > 2:
        run(Path(sys.argv[2]), legacy=True)
    run(Path(sys.argv[1] if len(sys.argv) > 1 else "kernel"))
