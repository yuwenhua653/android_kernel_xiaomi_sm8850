#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise Canoe VIDC clocks through the shared CAMCC/MMRM entry point."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from test_eva_voltage import CHECKS, STUBS, controller, extract

VIDEO_TEST = r"""
int qcom_clk_get_voltage(struct clk *, unsigned long);

static void check_source(struct fake_clock *source, struct fake_clock *pll,
                         const unsigned long *mhz, const int *levels, size_t count)
{
    struct clk_hw *hw = &source->clkr.hw;
    struct clk_hw branch = { .parent = hw };
    struct clk clk = { &branch };
    struct canoe_vdd_clock *vote = canoe_clock_vote(hw);

    hw->parent = &pll->clkr.hw;
    assert(vote && vote->count == count);
    assert(vote->rails == (BIT(CANOE_CX) | BIT(CANOE_MXC)));
    for (size_t i = 0; i < count; i++) {
        unsigned long rate = mhz[i] * 1000000UL;
        assert(source->freq_tbl[i].freq == rate);
        assert(qcom_canoe_video_clk_get_voltage(hw, rate) == levels[i]);
        assert(qcom_clk_get_voltage(&clk, rate + 499) == levels[i]);
        assert(qcom_clk_get_voltage(&clk, rate + 500) ==
               (i + 1 == count ? -ERANGE : levels[i + 1]));
    }
    assert(!source->freq_tbl[count].freq);
    /* A valid PLL rate cannot excuse an out-of-range codec rate. */
    assert(qcom_clk_get_voltage(&clk, 2000000000UL) == -ERANGE);
    assert(qcom_clk_get_voltage(&clk, ULONG_MAX) == -ERANGE);
}

void check_video(void)
{
    const int base[] = { 56, 64, 128, 192, 256, 384, 416 };
    const int v2[] = { 56, 64, 128, 192, 256, 384, 400, 416 };
    const unsigned long mvs[] = { 240, 338, 420, 444, 533, 630, 800, 1000 };
    const unsigned long mvsb[] = { 240, 338, 420, 444, 533, 630, 850 };
    const unsigned long mvsc[] = { 360, 507, 630, 666, 800, 1104, 1260 };
    struct fake_clock *plls[] = {
        &video_cc_pll0, &video_cc_pll1, &video_cc_pll2, &video_cc_pll3
    };

    for (size_t i = 0; i < ARRAY_SIZE(plls); i++) {
        struct clk clk = { &plls[i]->clkr.hw };
        assert(qcom_clk_get_voltage(&clk, 480000000) == 52);
        assert(qcom_clk_get_voltage(&clk, 1305600000) == 56);
        assert(qcom_clk_get_voltage(&clk, 2000000000) == 256);
        assert(qcom_clk_get_voltage(&clk, 2500000000UL) == 384);
        assert(qcom_clk_get_voltage(&clk, 2500000500UL) == -ERANGE);
    }
    check_source(&video_cc_mvs0_clk_src, &video_cc_pll1, mvs, base, 7);
    check_source(&video_cc_mvs0a_clk_src, &video_cc_pll3, mvs, base, 6);
    check_source(&video_cc_mvs0b_clk_src, &video_cc_pll2, mvsb, base, 6);
    check_source(&video_cc_mvs0c_clk_src, &video_cc_pll0, mvsc, base, 7);
    video_cc_canoe_fixup_v2();
    check_source(&video_cc_mvs0_clk_src, &video_cc_pll1, mvs, v2, 8);
    check_source(&video_cc_mvs0a_clk_src, &video_cc_pll3, mvs, base, 6);
    check_source(&video_cc_mvs0b_clk_src, &video_cc_pll2, mvsb, base, 7);
    check_source(&video_cc_mvs0c_clk_src, &video_cc_pll0, mvsc, v2, 7);
}
"""


def video_controller(path):
    src = (path / "videocc-canoe.c").read_text()
    hdr = (path / "clk-canoe-vdd.h").read_text()
    body = STUBS.replace("struct fake_clock {", "struct fake_clock { const struct freq_tbl *freq_tbl;")
    body += hdr[hdr.index("\n", hdr.index("#include <dt-bindings/regulator/")):
                hdr.index("static const struct canoe_supplies canoe_supplies;")]
    body += "struct freq_tbl { unsigned long freq; };\n#define F(hz, ...) { hz }\n"
    body += "".join(re.findall(r"^static const struct freq_tbl ftbl_video_cc_mvs\w+\[\] = \{.*?^\};\n",
                               src, re.M | re.S))
    votes = extract(src, r"^static struct canoe_vdd_clock video_votes\[\] = \{.*?^\};")
    for name in re.findall(r"CANOE_VOTE\((\w+),", votes):
        body += f"static struct fake_clock {name}"
        if name.startswith("video_cc_mvs"):
            rcg = extract(src, rf"^static struct clk_rcg2 {name} = \{{.*?^\}};")
            body += " = { " + extract(rcg, r"\.freq_tbl = \w+,") + "}"
        body += ";\n"
    body += src[src.index("static const struct canoe_rate_limit video_pll_limits"):src.index(votes)]
    body += votes + "static const struct canoe_supplies canoe_supplies = {\n"
    body += extract(src, r"^\s*\.votes = [^,]+,\s*\.nvotes = [^,]+,") + "};\n"
    body += extract(hdr, r"^static int canoe_rate_level\(.*?^\}")
    body += extract(hdr, r"^static struct canoe_vdd_clock \*canoe_clock_vote\(.*?^\}")
    body += extract(src, r"^int qcom_canoe_video_clk_get_voltage\(.*?^\}")
    body += extract(src, r"^static void video_cc_canoe_fixup_v2\(.*?^\}")
    return body + VIDEO_TEST


def sources(kernel):
    path = kernel / "drivers/clk/qcom"
    src = (path / "videocc-canoe.c").read_text()
    binding = (kernel / "include/dt-bindings/clock/qcom,videocc-canoe.h").read_text()
    names = re.findall(r"^#define (VIDEO_CC_\w+)\s+\d+", binding, re.M)
    assert len(names) == 43 and all(src.count(f"[{name}]") == 1 for name in names)
    assert "CLK_IS_CRITICAL" not in src
    assert "EXPORT_SYMBOL_GPL(qcom_canoe_video_clk_get_voltage);" in src
    assert src.index("\t\tvideo_cc_canoe_fixup_v2();") < src.index("canoe_init_voltage(dev, regmap)")
    cam = controller(path, "cam", False)
    checks = CHECKS.replace("int main(void)", "void check_video(void);\nint main(void)")
    checks = checks.replace("    return 0;", "    check_video();\n    return 0;")
    return {"cam.c": cam.replace(CHECKS, checks), "eva.c": controller(path, "eva", False),
            "video.c": video_controller(path)}


def run(kernel):
    files = sources(kernel)
    with tempfile.TemporaryDirectory() as tmp:
        for name, body in files.items():
            (Path(tmp) / name).write_text(body)
        cmd = ["cc", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=undefined",
               "-fno-sanitize-recover=all", "-iquote", str(kernel.resolve() / "include"),
               "-DBUILD_MODULE=1", "-DCONFIG_SM_EVACC_CANOE=1", "-DCONFIG_SM_VIDEOCC_CANOE=1",
               "-DLINK_EVA=1", "-DLEGACY=0"]
        subprocess.run(cmd + list(files) + ["-o", "test"], cwd=tmp, check=True)
        subprocess.run(["./test"], cwd=tmp, check=True)
    print("PASS Canoe VIDEOCC: 43 binding IDs, v1/v2 OPPs, MMRM over-range and CAMCC/EVACC lookup")


if __name__ == "__main__":
    run(Path(sys.argv[1] if len(sys.argv) > 1 else "kernel"))
