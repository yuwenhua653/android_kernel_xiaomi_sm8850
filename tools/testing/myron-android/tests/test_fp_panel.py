# SPDX-License-Identifier: GPL-2.0-only
"""Display notifier registration with a deferred physical panel."""
from pathlib import Path
import sys
from run import check

kernel = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
source = kernel / 'drivers/input/fingerprint/mi_fp/fp_driver.c'
for dual in (0, 1):
    check("fp_panel", source, ["fp_attach_panel", "fp_register_panel_notifier_work"],
          [f"-DCONFIG_FP_HAVE_MULTI_SCREEN={dual}"])
