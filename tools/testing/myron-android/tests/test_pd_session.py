#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise session rollover during verification-state updates."""
from pathlib import Path
import re
import sys

from run import check


def test_session(kernel):
    source = kernel / "drivers/power/supply/mca/mca_protocol/protocol_pd/qcom_tcpc/qcom_adsp_pd_protocol.c"
    text = source.read_text()
    types = "\n".join(re.search(pattern, text, re.M | re.S)[0] for pattern in (
        r"enum adsp_pd_prop \{.*?\n\};",
        r"^#define ADSP_GLINK_DOWN_CODE [^\n]+",
        r"struct adsp_pd_protocol \{.*?\n\};"))
    check("pd_session", source, ["adsp_pd_invalidate_session",
          "adsp_pd_protocol_event_cb", "adsp_pd_protocol_abnormal_cb",
          "adsp_pd_protocol_set_verify_process", "adsp_pd_protocol_set_fixed_pd_volt"],
          types=types)


if __name__ == "__main__":
    test_session(Path(sys.argv[1]))
