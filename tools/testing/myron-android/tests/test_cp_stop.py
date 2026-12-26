#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise master CP stop/readback and PMIC rollback without device access."""
from pathlib import Path
import re
import sys

from run import check, definitions


def test_stop(kernel):
    native = kernel / "drivers/power/supply/mca"
    cp = native / "mca_platform/mca_platform_cp_class.c"
    text = cp.read_text()
    header = (native / "include/mca/platform/platform_cp_class.h").read_text()
    sub = native / "mca_qcom_subpmic_proxy/mca_qcom_subpmic_proxy.c"
    types = "\n".join((
        re.search(r"enum mca_cp_role \{.*?\n\};", header, re.S)[0],
        re.search(r"enum mca_cp_status_type \{.*?\n\};", header, re.S)[0],
        re.search(r"#define MCA_CP_STOP_PENDING [^\n]+\n#define MCA_PMIC_STOP_PENDING [^\n]+", header)[0],
        re.search(r"#define platform_cp_ops_invalid.*?\n\n", text, re.S)[0],
        re.search(r"#define platform_cp_ext_ops_invalid.*?\n\n", text, re.S)[0],
        re.search(r"struct platform_cp_class_ops_data \{.*?\n\};", text, re.S)[0],
        "static struct platform_cp_class_ops_data *platform_cp_class_get_ic_ops(unsigned int role);",
        definitions(cp, ["platform_class_cp_stop_state", "platform_class_cp_hold_for_pmic",
                         "platform_cp_stop_master", "platform_class_cp_set_charging_enable"])))
    check("cp_stop", sub, ["qcom_subpmic_session_valid", "qcom_subpmic_write_stop_locked",
        "qcom_subpmic_schedule_stop_retry", "qcom_subpmic_retry_stop",
        "qcom_subpmic_stop_charge", "qcom_subpmic_enable_charging"], types=types)


if __name__ == "__main__":
    test_stop(Path(sys.argv[1]))
