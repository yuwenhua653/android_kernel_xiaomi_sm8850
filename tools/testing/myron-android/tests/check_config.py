#!/usr/bin/env python3
"""Check the merged kernel config and DT aliases in the actual PAS module."""
import argparse
from pathlib import Path
import re
import subprocess

def config(p):
    return dict(re.findall(r"^(CONFIG_[A-Z0-9_]+)=(.*)$", p.read_text(), re.M))

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    for n in ("baseline","fragment","out"):
        p.add_argument(n, type=Path)
    a = p.parse_args()
    old = config(a.baseline)
    new = config(a.out / ".config")
    for name in ("CONFIG_ASHMEM", "CONFIG_ANDROID_BINDER_IPC", "CONFIG_ANDROID_BINDERFS", "CONFIG_QRTR",
                 "CONFIG_QRTR_SMD", "CONFIG_MODULE_SIG", "CONFIG_RUST", "CONFIG_TARGET_PRODUCT_MYRON", "CONFIG_ARCH_CANOE"):
        assert new.get(name) == old.get(name) == "y", name
    for name,value in config(a.fragment).items():
        assert new.get(name)==value, (name,value,new.get(name))
    for name in ("QCOM_Q6V5_COMMON","QCOM_RPROC_COMMON","QCOM_QMI_HELPERS","QCOM_PDR_HELPERS","QCOM_PDR_MSG","RPMSG_QCOM_GLINK"):
        assert new.get("CONFIG_"+name)=="m", name
    ko = a.out / "drivers/remoteproc/qcom_q6v5_pas.ko"
    aliases = subprocess.check_output(["modinfo","-F","alias",ko],text=True)
    assert "qcom,canoe-adsp-pas" in aliases
    cdsp = new.get("CONFIG_QCOM_MYRON_PAS_CDSP") == "y"
    assert ("qcom,canoe-cdsp-pas" in aliases) == cdsp
    modem = new.get("CONFIG_QCOM_MYRON_PAS_MODEM") == "y"
    assert ("qcom,canoe-modem-pas" in aliases) == modem
    print(f"PASS final .config: desktop/QRTR base, {len(config(a.fragment))} requested hardware entries and six selected providers")
    print(f"PASS linked PAS ELF: Canoe ADSP present, modem={modem}, CDSP={cdsp}")
