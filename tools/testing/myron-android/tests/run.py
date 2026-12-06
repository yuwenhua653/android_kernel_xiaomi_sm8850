#!/usr/bin/env python3
"""Compile the named driver functions verbatim and exercise their error paths."""
import argparse
from pathlib import Path
import os
import re
import subprocess
import tempfile

here = Path(__file__).resolve().parent

def definitions(source, names):
    text = source.read_text()
    bodies = []
    for name in names:
        m = re.search(r"^static [^\n]+\b" + re.escape(name) + r"\([^;{]*?\)\n\{.*?^\}", text, re.M | re.S)
        if m is None:
            raise RuntimeError(f"{name} is missing from {source}")
        line = text.count("\n", 0, m.start()) + 1
        bodies.append(f'#line {line} "{source}"\n' + m[0] + "\n")
    return "".join(bodies)

def check(label, source, names):
    wrapper = (here / f"{label}.c").read_text()
    assert wrapper.count("/* DRIVER FUNCTIONS */") == 1
    content = wrapper.replace("/* DRIVER FUNCTIONS */", definitions(source, names))
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp, "test.c")
        exe = Path(tmp, "test")
        c.write_text(content)
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11", "-Wall",
                        "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", c, "-o", exe], check=True)
        subprocess.run([exe], check=True)

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kernel", type=Path)
    p.add_argument("modules", type=Path)
    a = p.parse_args()
    check("display", a.modules / "qcom/opensource/display-drivers/msm/sde/sde_encoder.c", ["_sde_encoder_delay_kickoff_processing"])
    check("pas", a.kernel / "drivers/remoteproc/qcom_q6v5_pas.c",
          ["qcom_pas_handover", "qcom_pas_power_down", "qcom_pas_unprepare", "qcom_pas_prepare",
           "qcom_pas_load", "qcom_pas_start", "qcom_pas_stop"])
    check("audio", a.modules / "qcom/opensource/audio-kernel/dsp/msm_audio_ion.c",
          ["msm_audio_sg_phys_range", "msm_audio_set_ownership", "msm_audio_release_entry"])
    check("tlmm", a.kernel / "drivers/pinctrl/qcom/pinctrl-msm.c", ["msm_gpio_set_wake_match"])
