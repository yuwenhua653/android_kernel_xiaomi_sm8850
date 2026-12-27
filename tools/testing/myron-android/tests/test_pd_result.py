# SPDX-License-Identifier: GPL-2.0-only
"""Replay PD sysfs transactions, stale replies, errors and revocation without hardware."""
from pathlib import Path
import re
import sys
from run import check, definitions


def test_pd_result(root):
    mca = root / 'drivers/power/supply/mca'
    base = mca / 'mca_protocol/protocol_pd'
    pd = base / 'qcom_tcpc/qcom_adsp_pd_protocol.c'
    cls = base / 'mca_protocol_pd_class.c'
    auth = mca / 'mca_strategy/strategy_pd/mca_pd_auth.c'
    common = mca / 'include/mca/common/mca_event.h'
    proto = mca / 'include/mca/protocol/protocol_class.h'

    def extract(src, pattern):
        return re.search(pattern, src.read_text(), re.M | re.S)[0] + '\n'

    types = extract(common, r'enum mca_event_code \{.*?^\};')
    types += extract(proto, r'enum xm_charger_type \{.*?^\};')
    types += extract(proto, r'enum typec_port_index \{.*?^\};')
    types += extract(pd, r'enum adsp_pd_prop \{.*?^\};')
    types += extract(pd, r'struct adsp_pd_protocol \{.*?^\};')
    types += extract(pd, r'struct adsp_pd_status \{.*?^\};')
    types += extract(cls, r'struct protocol_class_pd_ops_data \{.*?^\};')
    types += extract(cls, r'^#define protocol_class_pd_invalid_ops[^\n]+')
    types += '\n'.join(re.findall(r'^#define ADSP_(?:GLINK_DOWN_CODE|REAL_TYPE_PD|PD_TYPE_PD(?:_PPS)?) [^\n]+',
                                   pd.read_text(), re.M)) + '\n'
    source = definitions(pd, ['adsp_pd_invalidate_session', 'adsp_pd_protocol_event_cb',
        'adsp_pd_protocol_abnormal_cb', 'adsp_pd_protocol_set_verify_process',
        'adsp_pd_protocol_get_verify_process', 'adsp_pd_protocol_set_pd_verifed',
        'adsp_pd_protocol_get_pd_verifed', 'adsp_pd_protocol_get_pd_type',
        'adsp_pd_protocol_set_fixed_pd_volt', 'adsp_pd_protocol_select_pps_pdo',
        'adsp_pd_protocol_get_pps_status', 'adsp_pd_protocol_get_pdos'])
    source += definitions(cls, ['protocol_pd_write_result', 'protocol_class_pd_set_verify_process',
        'protocol_class_pd_get_verify_process', 'protocol_class_pd_set_pd_verifed',
        'protocol_class_pd_get_pd_verifed', 'protocol_class_pd_set_adapter_verified',
        'protocol_class_pd_get_port_num'])
    check("pd_result", auth, ["strategy_pd_auth_is_pd_adapter", "strategy_pd_auth_sysfs_show",
                              "strategy_pd_auth_sysfs_store"], types=types + STATE + source)


STATE = """
static struct adsp_pd_protocol pd;
static struct adsp_pd_status adsp_pd_status;
static spinlock_t adsp_pd_status_lock;
static struct protocol_class_pd_ops_data *g_protocol_pd_data[TYPEC_PORT_MAX];
static struct mutex g_pd_result_lock;
static unsigned int g_cur_port;
"""
if __name__ == "__main__":
    test_pd_result(Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[4])
