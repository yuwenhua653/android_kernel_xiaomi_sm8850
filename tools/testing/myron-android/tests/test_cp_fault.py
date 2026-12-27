#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inject SC8585 mode, readback and shutdown faults through the CP provider API."""
from pathlib import Path
import re
import sys

from run import check


def test_fault(kernel):
    mca = kernel / 'drivers/power/supply/mca'
    cp = mca / 'mca_hardware_ic/charge_pump_ic/sc8581'
    source = cp / 'sc8581.c'
    text = source.read_text()
    inc = (cp / 'inc/sc8581.h').read_text()
    plt = (mca / 'include/mca/platform/platform_cp_class.h').read_text()
    types = '\n'.join((
        (cp / 'inc/sc8581_reg.h').read_text(),
        re.search(r'enum mca_cp_status_type \{.*?\n\};', plt, re.S)[0],
        re.search(r'#define ERROR_RECOVERY_COUNT .*?struct sc8581_cfg \{.*?\n\};', inc, re.S)[0],
        re.search(r'enum cp_reg_idx \{.*?\n\};', text, re.S)[0],
        *re.findall(r'^#define (?:RANGE_MIN_MAX|MCA_SET_OVPGATE_COUNT|CP_DUMP_REG_LEN) [^\n]+',
                    text, re.M)))
    # Even initial programming must check the effective hardware ratio.
    assert text.count('sc8581_set_operation_mode(') == 2
    init = text.split('static int sc8581_init_device(', 1)[1].split('\n}', 1)[0]
    assert 'sc8581_program_mode(cp, SC8581_FORWARD_2_1_CHARGER_MODE)' in init
    check('cp_fault', source, """
        sc8581_enable_batovp sc8581_enable_batocp sc8581_enable_busocp
        sc8581_enable_busucp sc8581_enable_pmid2outovp sc8581_enable_pmid2outuvp
        sc8581_enable_batovp_alarm sc8581_enable_busocp_alarm sc8581_set_batovp_th
        sc8581_set_batocp_th sc8581_set_batovp_alarm_th sc8581_set_busovp_th
        sc8581_set_usbovp_th sc8581_set_busocp_th sc8581_set_wpcovp_th
        sc8581_set_outovp_th sc8581_set_pmid2outuvp_th sc8581_set_pmid2outovp_th
        sc8581_init_protection sc8581_set_operation_mode sc8581_get_operation_mode
        sc8581_enable_charge sc8581_enable_qb sc8581_enable_adc sc8581_get_int_stat
        sc8581_stop_converter sc8581_reject_mode sc8581_program_mode
        sc8581_enable_ovpgate sc8581_get_ovpgate_enable sc8581_enable_wpcgate
        sc8581_enable_acdrv_manual sc8581_check_enable ops_cp_enable_charge ops_cp_enable_qb
        ops_cp_enable_ovpgate ops_cp_enable_wpcgate ops_enable_acdrv_manual
        ops_cp_set_mode ops_cp_get_mode ops_cp_set_revchg ops_cp_device_init
        ops_cp_set_pmid2outuvp_th ops_cp_enable_busucp ops_cp_set_busovp
        sc8581_dump_important_regs sc8581_quiesce_device sc8581_enforce_gate_off
    """.split(), types=types)


if __name__ == '__main__':
    test_fault(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
