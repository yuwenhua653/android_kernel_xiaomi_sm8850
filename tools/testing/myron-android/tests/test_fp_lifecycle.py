# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the real Myron driver's IRQ -> netlink -> HAL session boundary."""
from pathlib import Path
import re
import sys

from run import check

root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
fp = root / "drivers/input/fingerprint/mi_fp"
header = (fp / "fp_driver.h").read_text()
commands = re.search(r"^enum fp_netlink_cmd \{.*?^\};", header, re.M | re.S)[0]
ioctls = re.findall(r"^#define FP_IOC_(?:MAGIC|INIT|EXIT|ENABLE_IRQ|DISABLE_IRQ|"
                    r"REQUEST_RESOURCE|RELEASE_RESOURCE)\s+.*$", header, re.M)
netlink = (fp / "fp_netlink.c").read_text().split('#include "fp_driver.h"', 1)[1]
check("fp_lifecycle", fp / "fp_driver.c",
      ["fp_irq", "fp_irq_control", "fp_end_session", "fp_session_control",
       "fp_release", "fp_screen_state_for_fingerprint_callback"],
      types="\n".join([commands, *ioctls, netlink]))
