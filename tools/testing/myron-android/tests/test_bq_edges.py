#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Simulate USB notifications overlapping gauge PM, I2C and backoff."""
from pathlib import Path
import sys
from run import check

kernel = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else Path(__file__).resolve().parents[4]
source = kernel / 'drivers/i2c/busses/myron/myron_bq27z561.c'
text = source.read_text()
types = text[text.index('struct bq_sample {'):text.index('static int sample_read')]
probe = text[text.index('static int bq_probe('):]
order = ['power_supply_register(', 'devm_add_action_or_reset(dev, bq_unregister,',
         'devm_delayed_work_autocancel(', 'power_supply_reg_notifier(',
         'devm_add_action_or_reset(dev, bq_drop_notifier,', 'queue_delayed_work(']
assert [probe.index(term) for term in order] == sorted(probe.index(term) for term in order)
check('bq_edges', source, ['bq_read_supplier', 'bq_input_event', 'bq_drop_notifier',
                          'bq_poll', 'bq_resume'], types=types)
