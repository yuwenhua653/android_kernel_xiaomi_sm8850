#!/usr/bin/env python3
"""Run the driver's actual MDT loader over retained, unmodified Android firmware files."""
from pathlib import Path
import argparse,os,subprocess,tempfile
from check_hardware import board
p=argparse.ArgumentParser(description=__doc__)
for name in ("kernel","dtb","firmware"):
    p.add_argument(name,type=Path)
a=p.parse_args()
source=(a.kernel/"drivers/soc/qcom/mdt_loader.c").read_text()
source=source[source.index("static bool mdt_header_valid"):source.index('MODULE_DESCRIPTION')]
for kernel_type,host_type in (("elf32_hdr","Elf32_Ehdr"),("elf32_phdr","Elf32_Phdr"),("elf32_shdr","Elf32_Shdr")):
    source=source.replace("struct "+kernel_type,host_type)
wrapper=Path(__file__).with_name("mdt-firmware.c").read_text()
with tempfile.TemporaryDirectory() as d:
    c=Path(d)/"runner.c"; exe=c.with_suffix("")
    c.write_text(wrapper.replace("/* MDT FUNCTIONS */",source))
    subprocess.run([os.environ.get("TEST_CC","cc"),"-std=gnu11","-Wall","-Werror","-fsanitize=undefined","-fno-sanitize-recover=all",c,"-o",exe],check=True)
    regions=board(a.dtb.read_bytes())
    for name,pas in (("adsp.mdt",1),("adsp_dtb.mdt",0x24),("modem.mdt",4),("modem_dtb.mdt",0x26),("cdsp.mdt",18),("cdsp_dtb.mdt",0x25)):
        addr,size=regions[name]
        subprocess.run([exe,name,hex(addr),str(size),str(pas)],cwd=a.firmware,check=True)
