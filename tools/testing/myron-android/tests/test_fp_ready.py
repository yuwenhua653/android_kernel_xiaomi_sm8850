# SPDX-License-Identifier: GPL-2.0-only
"""Host check of mi_fp open/INIT/close, shared physical GPIO and PM unwind."""
from pathlib import Path
import re
import sys
from run import check

kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
fp = kernel / "drivers/input/fingerprint/mi_fp"
header = (fp / "fp_driver.h").read_text()
source = fp / "fp_driver.c"
text = source.read_text()
defs = re.findall(r'^#define (?:FP_IOC_\w+|QBT_\w+)\s+.*$', header, re.M)
defs += re.findall(r'^static (?:struct file \*fp_\w+_owner|bool fp_\w+_wake);$', text, re.M)
check("fp_ready", source, [
    'setup_ipc_irq', 'free_ipc_irq', 'fp_ipc_control', 'fp_ipc_close', 'fp_wait_for_probe',
    'fp_irq_control', 'fp_end_session', 'fp_session_control', 'fp_open', 'fp_release',
    'fp_suspend', 'fp_resume'
], types='\n'.join(defs))
