# SPDX-License-Identifier: GPL-2.0-only
"""Exercise actual Myron kernel functions with transport and IRQ faults."""
import re
from pathlib import Path
from run import check, definitions

kernel = Path(__file__).resolve().parents[4]
power = kernel / 'drivers/power/supply'
mca = power / 'mca'
bridge = power / 'myron_mca_readonly/myron_mca_readonly.c'
gauge = kernel / 'drivers/i2c/busses/myron/myron_bq27z561.c'
fp = kernel / 'drivers/input/fingerprint/mi_fp/fp_driver.c'
biz = mca / 'mca_business/business_charger'
strategy = mca / 'mca_strategy/strategy_charger'
bc = biz / 'mca_business_charger.c'
usb = biz / 'mca_charger_usb_psy.c'
buck = strategy / 'mca_strategy_buckchg.c'
quick = strategy / 'mca_strategy_quickchg.c'
proto = mca / 'include/mca/protocol/protocol_class.h'

def decl(file, name):
    return re.search(r'^' + name + r' \{.*?^\};', file.read_text(), re.S | re.M)[0] + '\n'

check('v66_fp', fp, ['fp_wait_for_probe', 'fp_irq_control', 'fp_end_session', 'fp_session_control'])
check('v66_battery', gauge, ['bq_read_supplier', 'bq_battery_status', 'bq_get'],
      types=decl(bridge, 'struct mr_supply_cache') + decl(gauge, 'struct bq_sample') +
            decl(bridge, 'struct mr_sample') + decl(bridge, 'struct mr_cache') +
            re.search(r'static const u32 mr_properties\[.*?\};', bridge.read_text(), re.S)[0] + '\n' +
            'struct mr_device { int lock; struct { int type; } supply_desc; struct mr_supply_cache supply; bool stopping, finished, link_up, '
            'notify_pending, reporting; u32 generation; struct { int state; } extra; };\n' +
            definitions(bridge, ['mr_invalidate', 'mr_supply_fresh', 'mr_status', 'mr_usb_type', 'mr_input_limit', 'mr_supply_get',
                                 'mr_keep_supply', 'mr_publish']))
wire_types = decl(proto, 'enum xm_charger_type') + decl(proto, 'struct adapter_power_cap')
wire_types += re.search(r'^#define ADAPTER_CAP_MAX_NR.*$', proto.read_text(), re.M)[0] + '\n'
wire_types += decl(proto, 'struct adapter_power_cap_info')
wire_types += '\n'.join(re.findall(r'^#define QUICK_CHG_TYPE_.*_POWER\s+\d+', bc.read_text(), re.M)) + '\n'
wire_types += definitions(usb, ['usb_psy_limit_ua', 'usb_psy_classify'])
wire_types += definitions(mca / 'mca_strategy/mca_strategy_class.c',
                          ['mca_strategy_publish_wired', 'mca_strategy_read_wired'])
wire_types += definitions(bc, ['business_charger_online_sample', 'business_charger_notifier_hw_cb', 'business_charger_notifier_chg_sts_cb',
                               'business_charger_pps_icon', 'business_charger_report_wired_quick_charge_type'])
wire_types += definitions(quick, ['mca_quick_charge_req_adp_volt_and_cur'])
check('v66_wired', buck, ['buck_pd_type', 'buck_valid_pdos', 'buck_refresh_pdos'], types=wire_types)
