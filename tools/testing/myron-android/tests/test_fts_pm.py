#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run actual FocalTech SPI/IRQ/PM and FOD paths on a simulated level IRQ."""
from pathlib import Path
import sys
from run import check


def main(kernel):
    touch = kernel / 'drivers/input/touchscreen/myron'
    source = touch / 'focaltech_myron.c'
    text = source.read_text()
    types = text[text.index('#include "fts_myron_frame.h"'):text.index('/* All controller I/O')]
    funcs = """fts_read fts_write_byte fts_identify fts_set_tic
               fts_mask_irq fts_unmask_irq fts_fod_notify fts_fod_wake
               fts_fod_wanted fts_fod_abort fts_fod_sync fts_fod_mode_work
               fts_fod_release_work fts_fod_request fod_press_status_show fod_press_status_store
               fod_longpress_gesture_enabled_show fod_longpress_gesture_enabled_store
               fts_fod_panel fts_irq_thread fts_recover_work fts_suspend fts_resume"""
    check('fts_pm', source, funcs.split(), cflags=['-I', str(touch)], types=types)


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
