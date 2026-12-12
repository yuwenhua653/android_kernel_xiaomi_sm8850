#!/usr/bin/env python3
"""Validate Myron supplier phandles and userspace/firmware inputs from the matching ROM."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

from check_boards import nodes, strings

HYPEROS3_ROM = "OS3.0.306.0.WPMCNXM"
HYPEROS4_ROM = "OS4.0.0.15.XPMCNXM"
BLUETOOTH_HASHES = {
    HYPEROS3_ROM: (
        "2f28686d911ff182a77a6ea4aee80b44ba6bd2268a37582752c1eae54015956f",
        "bfe4c93c0361d52aaeac56f092eaaa04637ecd2014ae0107a40960923dd72ab9",
    ),
    HYPEROS4_ROM: (
        "11f144d5bd80f8f61efaefbef6331faded0b97b7ffe1e2a5f529e07797af56b6",
        "39be94062b4264585d66800df10716176d621f223ab90f0b1256b6415222c497",
    ),
}
HYPEROS3_WIFI_IPA = {
    "peach/amss20.bin": "bb3808a7ea5772f3c04dfb186ad96af84dde4e0cc59516360681fc569f399506",
    "peach/bd_p11u.elf": "9d36057aac5be23d57bad28dd5117ad6a2da1501b3553139f2103c000744e44d",
    "fw_ipa_gsi_5.5_p.elf": "8171956adc41222da2500e35afd6d567fac9edeac175d516e572f0ec6c57622b",
}


def cells(b):
    return struct.unpack(f">{len(b) // 4}I", b)

def board(blob):
    tree = nodes(blob)
    assert {"qcom,canoe", "qcom,canoep"}.intersection(strings(tree["/"]["compatible"]))
    refs = {cells(p["phandle"])[0]: (n, p) for n, p in tree.items() if "phandle" in p}
    def with_compat(name):
        return [(n, p) for n, p in tree.items() if name in strings(p.get("compatible", b""))]
    def one(name):
        (item,) = with_compat(name)
        return item
    _, heaps = one("qcom,dma-heaps")
    display_heap, = [props for props in tree.values()
                     if strings(props.get("qcom,dma-heap-name", b"")) == ["qcom,display"]]
    assert cells(display_heap["qcom,dma-heap-type"]) == (2,)
    assert cells(display_heap["qcom,max-align"]) == (9,)
    _, pool = refs[cells(display_heap["memory-region"])[0]]
    assert "shared-dma-pool" in strings(pool["compatible"]) and "reusable" in pool
    _, membuf = one("qcom,mem-buf")
    assert cells(membuf["qcom,vmid"]) == (3,)
    assert "supplier" in strings(membuf["qcom,mem-buf-capabilities"])
    _, mdp = one("qcom,sde-kms")
    assert cells(mdp["qti,smmu-proxy-cb-id"]) == (1,)
    eva, = [p for _, p in with_compat("qcom,msm-cvp,context-bank")
            if strings(p.get("label", b"")) == ["cvp_sec_nonpixel"]]
    assert cells(eva["qcom,iommu-vmid"]) == (11,) and cells(eva["iommus"])[1] == 0x1924
    _, pci = one("qcom,pci-msm")
    assert cells(pci["cell-index"]) == (0,) and cells(pci["qcom,boot-option"]) == (1,)
    assert strings(pci["interconnect-names"]) == ["icc_path"]
    src, src_id, dst, dst_id = cells(pci["interconnects"])
    assert (src_id, dst_id) == (4003, 4512)
    assert "qcom,canoe-pcie_anoc" in strings(refs[src][1]["compatible"])
    assert "qcom,canoe-mc_virt" in strings(refs[dst][1]["compatible"])
    voters = set()
    for fabric in ("pcie_anoc", "gem_noc", "mc_virt", "clk_virt"):
        _, provider = one("qcom,canoe-" + fabric)
        assert cells(provider["#interconnect-cells"]) == (1,)
        names = strings(provider["qcom,bcm-voter-names"])
        targets = cells(provider["qcom,bcm-voters"])
        assert len(names) == len(targets) and names.count("pcie_crm_hw_0") == 1
        voters.add(targets[names.index("pcie_crm_hw_0")])
    voter_id, = voters
    voter = refs[voter_id][1]
    assert strings(voter["compatible"]) == ["qcom,bcm-voter"]
    assert strings(voter["qcom,crm-name"]) == ["pcie_crm"]
    assert "qcom,crm-sw-client" not in voter
    assert cells(voter["qcom,crm-client-idx"]) == (0,)
    assert cells(voter["qcom,crm-pwr-states"]) == (5,)
    names = strings(pci["reg-names"])
    index = names.index("pcie_sm") * 4
    hi, base, size_hi, size = cells(pci["reg"])[index:index + 4]
    bootargs, = strings(tree["/chosen"]["bootargs"])
    args, = [arg.partition("=")[2] for arg in bootargs.split() if arg.startswith("pci-msm-drv.pcie_sm_regs=")]
    sm_base, ctrl, mask, stride, count = [int(v, 0) for v in args.split(",")]
    assert (hi, size_hi, base, size) == (0, 0, sm_base, 0x7000)
    assert (ctrl, mask, stride, count) == (0x1040, 0x1048, 0x3000, 1)
    assert mask + (count - 1) * stride + 4 <= size
    branch, = cells(pci["qcom,pcie-sm-branch-offset"])
    start, = cells(pci["qcom,pcie-sm-start-offset"])
    assert (branch, start) == (0x1000, 0x1090)
    assert len(pci["qcom,pcie-sm-seq"]) == 13 * 4 <= branch
    assert len(pci["qcom,pcie-sm-branch-seq"]) == 7 * 4 <= ctrl - branch
    assert start + 4 <= size
    assert cells(pci["qcom,pcie-clkreq-pin"]) == (103,)
    assert "qcom,canoe-tlmm" in strings(refs[cells(pci["wake-gpio"])[0]][1]["compatible"])
    for key, target in [("msi-map","arm,gic-v3-its"), ("iommu-map","arm,mmu-500")]:
        rid, supplier, sid, length, rid2, supplier2, sid2, length2 = cells(pci[key])
        assert (rid, sid, length, rid2, sid2, length2) == (0,0x1400,1,0x100,0x1401,1)
        assert supplier == supplier2 and target in strings(refs[supplier][1]["compatible"])
    gcc, core, gcc2, phy = cells(pci["resets"])
    assert gcc == gcc2 and (core, phy) == (6, 9) and cells(pci["power-domains"]) == (gcc, 1)
    assert "qcom,canoe-gcc" in strings(refs[gcc][1]["compatible"])
    assert cells(one("qcom,canoe-pcie-pdc")[1]["reg"]) == (0,0xb370000,0,0x10000)
    assert strings(one("qcom,pcie-crm-v3")[1]["label"]) == ["pcie_crm"]
    _, cpas = one("qcom,cam-cpas")
    assert cells(cpas["enable-cam-drv"]) == (3,)
    (rsc_path, rsc), = [(n, p) for n, p in with_compat("qcom,rpmh-rsc")
                         if strings(p.get("label", b"")) == ["cam_rsc"]]
    assert "qcom,hw-channel" in rsc and cells(rsc["qcom,drv-count"]) == (3,)
    assert strings(rsc["reg-names"]) == ["drv-0", "drv-1", "drv-2"]
    for index in range(3):
        path = f"{rsc_path}/drv@{index}"
        assert cells(rsc["reg"])[4*index:4*index+4] == (0, 0x9545000 + 0x1000 * index, 0, 0x1000)
        assert cells(tree[path]["qcom,drv-id"]) == (index,)
        assert cells(tree[path]["qcom,tcs-offset"]) == (0x520,)
        assert cells(tree[path]["qcom,tcs-distance"]) == (0x150,)
        voter_path = path + "/bcm_voter"
        assert "qcom,no-amc" in tree[voter_path]
        for fabric in ("gem_noc", "mc_virt", "mmss_noc"):
            _, fabric_node = one("qcom,canoe-" + fabric)
            pos = strings(fabric_node["qcom,bcm-voter-names"]).index(f"cam_ife_{index}")
            assert refs[cells(fabric_node["qcom,bcm-voters"])[pos]][0] == voter_path
        for channel in range(2):
            assert cells(tree[f"{path}/channel@{channel}"]["qcom,tcs-config"]) == (2, 0, 1, 1, 0, 1, 3, 0, 4, 0)
    _, fence = one("qcom,msm-hw-fence")
    assert "soccp" in refs[cells(fence["soccp_controller"])[0]][0]
    assert all(f"qcom,hw-fence-client-type-{client}" in fence for client in ("ife0", "ipe"))
    assert "qcom,canoe-mmrm" in strings(one("qcom,msm-mmrm")[1]["compatible"])
    one("smmu-proxy-sender")
    loaders = {strings(n["qcom,firmware-name"])[0]: cells(n["qcom,vmid"])[0]
               for _, n in with_compat("qcom,gh-secure-vm-loader")}
    assert loaders == {"trustedvm": 45, "oemvm": 49}
    secure_cb = tree["/soc/qcom,cam_smmu/msm_cam_smmu_secure"]
    assert cells(secure_cb["qti,smmu-proxy-cb-id"]) == (0,)
    apps, _ = one("qcom,kaanapali-smmu-500")
    assert apps.endswith("apps-smmu@15000000")
    cma = tree["/reserved-memory/linux,cma"]
    assert "linux,cma-default" in cma and "reusable" in cma
    display_heap = tree["/soc/qcom,dma-heaps/qcom,display"]
    pool_path, pool = refs[cells(display_heap["memory-region"])[0]]
    assert pool_path.endswith("/non_secure_display_region") and "reusable" in pool
    assert cells(display_heap["qcom,max-align"]) == (9,)
    _, cache = one("qcom,canoe-llcc")
    assert strings(cache["reg-names"]) == [
        "llcc0_base", "llcc1_base", "llcc2_base", "llcc3_base",
        "llcc_broadcast_or_base", "llcc_broadcast_and_base"]
    _, camcc = one("qcom,canoe-camcc")
    assert cells(camcc["reg"])[1] == 0x956d000
    for rail in ("vdd_mm", "vdd_mx", "vdd_mxc", "vdd_mm_mxc_voter"):
        assert cells(camcc[rail + "-supply"])[0] in refs
    _, mclk = one("qcom,canoe-cambistmclkcc")
    assert cells(mclk["reg"]) == (0, 0x1760000, 0, 0x6000)
    assert "regulator" in refs[cells(mclk["vdd_mx-supply"])[0]][0]
    assert strings(mclk["clock-names"]) == ["bi_tcxo", "sleep_clk", "iface"]
    sensors = with_compat("qcom,cam-sensor") + with_compat("qcom,cam-i2c-sensor")
    clocks = {}
    for path, sensor in sensors:
        assert strings(sensor["clock-names"]) == ["cam_clk"]
        supplier, index = cells(sensor["clocks"])
        assert supplier == cells(mclk["phandle"])[0]
        clocks[path.rsplit("/", 1)[1]] = index
    assert clocks == {f"qcom,cam-sensor{n}": idx for n, idx in enumerate((12, 10, 6, 8))}
    _, bt = one("qcom,wcn786x")
    assert strings(bt["clock-names"]) == ["bt_rf_clk1"]
    for prop, pin in (("qcom,bt-reset-gpio", 5), ("qcom,bt-fmd-clk-gpio", 6)):
        phandle, number, flags = cells(bt[prop])
        assert number == pin and "qcom,pmh0104-gpio" in strings(refs[phandle][1]["compatible"])
    uart = tree[strings(tree["/aliases"]["hsuart0"])[0]]
    assert "qcom,msm-geni-serial-hs" in strings(uart["compatible"])
    assert cells(uart["reg"]) == (0x1994000, 0x4000)
    assert strings(uart["clock-names"]) == ["se-clk"] and cells(uart["qcom,wakeup-byte"]) == (0xfd,)
    assert strings(uart["interconnect-names"]) == ["qup-core", "qup-config", "qup-memory"]
    _, cnss = one("qcom,cnss-peach")
    assert cells(cnss["supported-ids"]) == (0x110e,) and cells(cnss["qcom,wlan-rc-num"]) == (0,)
    assert cells(cnss["mpm_wake_set_gpios"]) == (18,19)
    partition, = [p for n,p in tree.items() if "/cnss_pci0/" in n and "iommu-addresses" in p]
    ranges = cells(partition["iommu-addresses"])
    assert ranges[0] == ranges[6] and refs[ranges[0]][0].endswith("/cnss_pci0")
    assert ranges[1:6] == (0,0,0,0,0x88000000) and ranges[7:] == (0,0,0xb0000000,0,0x50000000)
    assert cells(partition["phandle"])[0] in cells(refs[ranges[0]][1]["memory-region"])
    n,modem = one("qcom,canoe-modem-pas")
    adsp_name,adsp = one("qcom,canoe-adsp-pas")
    # The stock sscrpcd starts "sensorspd adsp" and needs the dedicated sensor CB.
    edge = adsp_name + "/glink-edge"
    assert strings(tree[edge]["qcom,glink-label"]) == ["lpass"]
    fast = tree[edge + "/qcom,fastrpc"]
    assert strings(fast["qcom,glink-channels"]) == ["fastrpcglink-apps-dsp"]
    assert cells(fast["dsp-type"]) == (2,) and cells(fast["instance-id"]) == (0,)
    banks = {cells(props["pd-type"])[0]: props for path, props in tree.items()
             if path.startswith(edge + "/qcom,fastrpc/") and "pd-type" in props}
    assert cells(banks[1]["reg"]) == (3,) and cells(banks[3]["reg"]) == (5,)
    assert cells(banks[3]["iommus"])[1::3] == (0x1005, 0x1045)
    assert strings(banks[3]["compatible"]) == ["qcom,fastrpc-compute-cb"]
    regions = [refs[x] for x in cells(modem["memory-region"])]
    assert [x.split("/")[-1].split("@")[0] for x,_ in regions] == [
        "mpss_region","q6_mpss_dtb_region","linux,cma","dsm_partition_1_region","dsm_partition_2_region"]
    assert cells(regions[2][1]["alloc-ranges"]) == (0,0,0,0xffffffff)
    assert strings(modem["firmware-name"]) == ["modem.mdt","modem_dtb.mdt"]
    assert strings(adsp["firmware-name"]) == ["adsp.mdt","adsp_dtb.mdt"]
    cdsp_name, cdsp = one("qcom,canoe-cdsp-pas")
    assert strings(cdsp["firmware-name"]) == ["cdsp.mdt", "cdsp_dtb.mdt"]
    assert [refs[h][0].split("/")[-1].split("@")[0] for h in cells(cdsp["memory-region"])] == [
        "cdsp_region", "q6_cdsp_dtb_region"]
    for rail in ("cx", "mx", "nsp"):
        assert cells(cdsp[rail + "-uV-uA"]) == (384, 100000)
        assert cells(cdsp[rail + "-supply"])[0] in refs
    assert "crypto_ddr" in strings(cdsp["interconnect-names"])
    for node in (n, adsp_name, cdsp_name):
        assert any("IPCRTR" in strings(p.get("qcom,glink-channels",b"")) for k,p in tree.items() if k.startswith(node+"/"))
    _, rmt = one("qcom,sharedmem-uio")
    assert strings(rmt["reg-names"]) == ["rmtfs"] and cells(rmt["qcom,client-id"]) == (1,)
    assert cells(rmt["reg"]) == (0,0,0,4*1024*1024)
    amps = with_compat("tfa,tfa98xx")
    assert sorted(cells(p["reg"])[0] for _,p in amps) == [0x34,0x35,0x36]
    buses = {path.rsplit("/",1)[0] for path,_ in amps}
    bus, = buses
    assert cells(tree[bus]["reg"])[0] == 0x01980000
    gpi = refs[cells(tree[bus]["dmas"])[0]][1]
    assert cells(gpi["reg"])[1] == 0x01900000 and cells(gpi["qcom,gpii-mask"]) == (0x1e,)
    gpios = {cells(p["reg"])[1]: p for _, p in with_compat("qcom,gpi-dma")}
    for address, mask, fixed in ((0x800000, 0x1f, 0), (0xa00000, 0x1f, 0),
                                  (0x1900000, 0x1e, 1), (0x1a00000, 0x1e, 1)):
        gpi = gpios[address]
        assert cells(gpi["reg"]) == (0, address, 0, 0x60000)
        assert cells(gpi["qcom,max-num-gpii"]) == (12,)
        assert cells(gpi["qcom,gpii-mask"]) == (mask,)
        assert cells(gpi.get("qcom,static-gpii-mask", bytes(4))) == (fixed,)
        assert cells(gpi["qcom,gpi-ee-offset"]) == (0x10000,)
        assert cells(gpi["qcom,ev-factor"]) == (1,)
    # The wireless receiver uses another SE on the same physical QUP4 as
    # touch. Its dynamic GPI channels must not take the fixed touch pair.
    qup4 = "/soc/qcom,qupv3_4_geni_se@1ac0000"
    assert cells(tree[qup4]["reg"]) == (0, 0x1ac0000, 0, 0x2000)
    assert cells(tree[qup4]["iommus"])[1] == 0x523
    gpi4 = gpios[0x1a00000]
    gpi_ph, = cells(gpi4["phandle"])
    assert cells(gpi4["iommus"])[1] == 0x536
    touch = tree[qup4 + "/spi@1a80000"]
    assert cells(touch["reg"]) == (0x1a80000, 0x4000)
    assert cells(touch["dmas"]) == (gpi_ph, 0, 0, 1, 64, 2, gpi_ph, 1, 0, 1, 64, 2)
    assert "qcom,la-vm" in touch and strings(touch["status"]) in (["ok"], ["okay"])
    assert strings(tree[qup4 + "/spi@1a80000/focaltech_ts@0"]["compatible"]) == ["focal,touch-spi"]
    nfc_bus = qup4 + "/i2c@1a88000"
    assert strings(tree["/aliases"]["i2c21"]) == [nfc_bus]
    adapter = tree[nfc_bus]
    assert cells(adapter["reg"]) == (0x1a88000, 0x4000)
    assert strings(adapter["compatible"]) == ["qcom,i2c-geni"]
    assert strings(adapter["status"]) in (["ok"], ["okay"])
    assert strings(adapter["clock-names"]) == ["se-clk"]
    assert cells(adapter["qcom,clk-freq-out"]) == (1000000,) and "qcom,shared" not in adapter
    assert strings(adapter["dma-names"]) == ["tx", "rx"]
    assert cells(adapter["dmas"]) == (gpi_ph, 0, 2, 3, 64, 0, gpi_ph, 1, 2, 3, 64, 0)
    nfc, = [p for n, p in tree.items() if n.rsplit("/", 1)[0] == nfc_bus
            and strings(p.get("status", b"okay\0")) in (["ok"], ["okay"])]
    assert strings(nfc["compatible"]) == ["qcom,sn-nci"] and cells(nfc["reg"]) == (0x28,)
    assert strings(nfc["qcom,sn-szone"]) == ["enable"]
    for key, pin in (("sn-irq", 75), ("sn-ven", 34), ("sn-clkreq", 35)):
        controller, gpio, flags = cells(nfc["qcom," + key])
        assert (gpio, flags) == (pin, 0) and (controller,) == cells(nfc["interrupt-parent"])
    assert strings(nfc["nvmem-cell-names"]) == ["nfc_bob1_cell"]
    assert refs[cells(nfc["nvmem-cells"])[0]][0].endswith("/sdam@7100/bob1-off-mode-enable@50")
    supply = refs[cells(nfc["qcom,sn-vdd-1p8-supply"])[0]][1]
    assert strings(supply["regulator-name"]) == ["pmh0110_g_l1"]
    receiver = qup4 + "/i2c@1a8c000"
    i2c4 = tree[receiver]
    assert cells(i2c4["reg"]) == (0x1a8c000, 0x4000)
    assert cells(i2c4["dmas"]) == (gpi_ph, 0, 3, 3, 64, 0, gpi_ph, 1, 3, 3, 64, 0)
    assert strings(i2c4["clock-names"]) == ["se-clk"] and "qcom,shared" not in i2c4
    assert strings(i2c4["status"]) in (["ok"], ["okay"])
    children = [(n, p) for n, p in tree.items() if n.rsplit("/", 1)[0] == receiver
                and strings(p.get("status", b"okay\0")) in (["ok"], ["okay"])]
    assert len(children) == 1
    path, sc = children[0]
    assert path.endswith("/sc96281@33") and cells(sc["reg"]) == (0x33,)
    assert strings(sc["compatible"]) == ["sc,sc96281-wireless-charger"]
    lpi_name, lpi = one("qcom,lpi-pinctrl")
    assert strings(lpi["clock-names"]) == ["lpass_core_hw_vote", "lpass_audio_hw_vote"]
    core, core_index, audio, audio_index = cells(lpi["clocks"])
    assert core_index == audio_index == 0
    for clk, selector in ((core, 9), (audio, 11)):
        assert strings(refs[clk][1]["compatible"]) == ["qcom,audio-ref-clk"]
        assert cells(refs[clk][1]["qcom,codec-ext-clk-src"]) == (selector,)
    for key in ("qcom,va-swr-gpios", "qcom,bt-swr-gpios"):
        consumer, = [p for p in tree.values() if key in p]
        gpio = refs[cells(consumer[key])[0]][1]
        assert strings(gpio["pinctrl-names"]) == ["aud_active", "aud_sleep"]
        for prop in ("pinctrl-0", "pinctrl-1"):
            assert all(refs[x][0].startswith(lpi_name + "/") for x in cells(gpio[prop]))
    _, sound_card = one("qcom,canoe-asoc-snd")
    assert cells(sound_card["qcom,wcn-bt"]) == (1,)
    assert cells(sound_card["qcom,wcd-disabled"]) == (1,)
    assert cells(sound_card["qcom,wsa-max-devs"]) == (0,)
    assert cells(sound_card["qcom,tdm-audio-intf"]) == (1,)
    assert strings(sound_card["asoc-codec-names"]) == [
        "msm-stub-codec.1", "lpass-cdc", "wcd939x_codec", "swr-haptics"]
    codecs = [refs[h][1] for h in cells(sound_card["asoc-codec"])]
    assert [strings(p["compatible"]) for p in codecs] == [["qcom,msm-stub-codec"],
        ["qcom,lpass-cdc"], ["qcom,wcd939x-codec"], ["qcom,pmih010x-swr-haptics"]]
    assert strings(codecs[2]["status"]) == ["disabled"]
    assert all(strings(p.get("status", b"okay\0")) in (["ok"], ["okay"]) for i,p in enumerate(codecs) if i != 2)
    ssr = [refs[h][1] for h in cells(sound_card["qcom,msm_audio_ssr_devs"])]
    assert [strings(p["compatible"]) for p in ssr] == [["qcom,gpr"], ["qcom,lpi-pinctrl"],
        ["qcom,lpass-cdc"], ["qcom,lpass-bt-swr"]]
    slave_path, slave = one("qcom,btfmswr_slave")
    master = tree[slave_path.rsplit("/", 1)[0]]
    assert "qcom,swr-mstr" in strings(master["compatible"])
    assert cells(master["qcom,swr_master_id"]) == (5,) and cells(slave["reg"]) == (2, 0x8170220)
    for index, (sensor, calibration) in enumerate(((0x36, 0x50), (0x10, 0x51))):
        base = 0x880000 + index * 0x4000
        path, props = next((n, p) for n, p in with_compat("qcom,i2c-geni") if cells(p["reg"])[0] == base)
        assert cells(props["reg"]) == (base, 0x4000) and cells(props["qcom,clk-freq-out"]) == (1000000,)
        assert "qcom,shared" not in props and "qcom,pm-ctrl-client" in props
        assert strings(props["status"]) in (["ok"], ["okay"])
        dma = cells(props["dmas"])
        assert dma == (dma[0], 0, index, 3, 0x400, 0, dma[0], 1, index, 3, 0x400, 0)
        engine = refs[dma[0]][1]
        assert cells(engine["reg"]) == (0, 0x800000, 0, 0x60000)
        assert cells(engine["qcom,gpii-mask"]) == (0x1f,) and cells(engine["iommus"])[1] == 0x436
        assert cells(tree[path.rsplit("/", 1)[0]]["iommus"])[1] == 0x423
        for compatible, addr in (("qcom,cam-i2c-sensor", sensor), ("qcom,cam-i2c-eeprom", calibration)):
            child, = [p for n, p in with_compat(compatible) if n.rsplit("/", 1)[0] == path]
            assert cells(child["reg"]) == (addr,) and strings(child["status"]) in (["ok"], ["okay"])
    pmic, _ = one("qcom,pmh0101-flash-led")
    flash = tree[pmic + "/led-0"]
    assert cells(flash["led-sources"]) == (1,)
    assert cells(flash["flash-max-microamp"]) == (500000,)
    clients = [p for _, p in with_compat("qcom,camera-flash")
               if p.get("leds") == flash["phandle"]]
    assert sorted(cells(p["cell-index"])[0] for p in clients) == [1, 2, 3]
    assert strings(one("qcom,canoe-asoc-snd")[1]["qcom,model"]) == ["canoe-mtp-snd-card"]
    return {name: (cells(refs[x][1]["reg"])[1], cells(refs[x][1]["reg"])[3])
            for p in (adsp,modem,cdsp) for name,x in zip(strings(p["firmware-name"]),cells(p["memory-region"]))}

def mdt(directory, name, region):
    b = (directory/name).read_bytes()
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", b)
    assert header[0][:6] == b"\x7fELF\x01\x01" and header[9] == 32
    ph = [struct.unpack_from("<8I", b, header[5]+i*32) for i in range(header[10])]
    hashes = [a for a in ph if (a[6]>>24)&7 == 2]
    assert len(hashes) == 1 and ph[0][0] != 1 and len(b) == ph[0][4]+hashes[0][4]
    loads = [(i,a) for i,a in enumerate(ph) if a[0] == 1 and (a[6]>>24)&7 != 2 and a[5]]
    base = min(a[3] for _,a in loads) if any(a[6] & (1<<27) for _,a in loads) else region[0]
    for i,a in loads:
        assert a[5] >= a[4] and 0 <= a[3]-base <= region[1]-a[5], (name, i, "carveout")
        if a[4]:
            assert (directory/f"{name[:-3]}b{i:02d}").stat().st_size == a[4], (name,i,"split size")
    print(f"PASS {name} metadata and {len(loads)} load segments inside the board carveout")

def runtime(tfa, rmt_storage, pm_service, options):
    b=tfa.read_bytes()
    assert b[:6] == b"PM3_01" and struct.unpack_from("<II", b,6) == (len(b), zlib.crc32(b[14:]))
    count, profiles=struct.unpack_from("<HH", b,40)
    assert (count,profiles) == (3,10)
    offsets=[int.from_bytes(b[46+i*4:49+i*4], "little") for i in range(count)]
    assert sorted(b[o+2] for o in offsets) == [0x34,0x35,0x36]
    assert options.read_text().split() == ["options","machine_dlkm","myron_tfa_links=1"]
    rmt = rmt_storage.read_bytes()
    assert all(s in rmt for s in (b"/sys/class/uio/uio%u/name",b"rmtfs\x00",b"/dev/uio%u",b"maps/map0/addr",b"maps/map0/size"))
    assert b"/dev/remoteproc" in pm_service.read_bytes() and b"start\x00" in pm_service.read_bytes()
    print("PASS TFA container and rmtfs/modem userspace interfaces")


def radio_firmware(directory, rom):
    for name, expected in HYPEROS3_WIFI_IPA.items():
        path = directory / name
        assert path.stat().st_size > 4096, name
        if rom == HYPEROS3_ROM:
            with path.open("rb") as f:
                assert hashlib.file_digest(f, "sha256").hexdigest() == expected, name + ": stock file mismatch"
    print(f"PASS P11U board data, Peach and IPA 5.5 firmware ({rom})")


def bluetooth_firmware(directory, rom=HYPEROS4_ROM):
    # POCO F8 Ultra and K90 Pro Max use Brahma WCN7860 with the b3e board NVM.
    files = ("brhbtfw20.tlv", "brhbtnv20.b3e")
    for expected_type, (name, digest) in enumerate(zip(files, BLUETOOTH_HASHES[rom]), 1):
        data = (directory / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == digest, name + ": stock file mismatch"
        header, = struct.unpack_from("<I", data)
        assert header & 255 == expected_type and header >> 8 == len(data) - 4, name
        if expected_type == 1:
            total, patch = struct.unpack_from("<II", data, 4)
            product, rom_version = struct.unpack_from("<HH", data, 16)
            assert 0 < patch <= total <= len(data) - 4 and (product, rom_version) == (0x21, 0x200)
        else:
            tags = {}
            offset = 4
            while offset < len(data):
                tag, size, _, _ = struct.unpack_from("<HHII", data, offset)
                offset += 12
                assert size <= len(data) - offset and tag not in tags
                tags[tag] = data[offset:offset + size]
                offset += size
            assert tags[1].startswith(b"BTFW.BRAHMA.2.0.") and {2, 17, 27} <= tags.keys()
            print(f"PASS WCN7860 stock Bluetooth patch and b3e NVM ({rom}, {len(tags)} tags)")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boards",type=Path)
    parser.add_argument("--known", type=Path,
                        default=Path(__file__).with_name("known-boards.json"),
                        help="Expected hashes from the corresponding support-image merge")
    parser.add_argument("--firmware",type=Path,help="Merged image/ contents of modem and modemfirmware")
    for opt in ("tfa","rmt-storage","pm-service","options"):
        parser.add_argument("--"+opt,type=Path)
    parser.add_argument("--bluetooth", type=Path, help="image directory from the stock Bluetooth partition")
    parser.add_argument("--firmware-rom", choices=BLUETOOTH_HASHES, default=HYPEROS4_ROM,
                        help="Stock firmware source, independent of the locally built vendor_dlkm")
    a=parser.parse_args()
    runtime_paths = (a.tfa, a.rmt_storage, a.pm_service, a.options)
    if any(runtime_paths) and not all(runtime_paths):
        parser.error("--tfa, --rmt-storage, --pm-service and --options must be supplied together")
    known=json.loads(a.known.read_text())["boards"]
    resources=[]
    roots=[]
    for i, expected in enumerate(known):
        blob=(a.boards/f"{expected.get('index', i)}.dtb").read_bytes()
        assert hashlib.sha256(blob).hexdigest() == expected["merged_sha256"]
        roots.append(strings(nodes(blob)["/"]["compatible"]))
        resources.append(board(blob))
    assert len(resources) == 8
    assert roots.count(["qcom,canoe"]) == roots.count(["qcom,canoep"]) == 4
    print("PASS all 8 retained board hashes, PCI/ITS/SMMU/PDC, 4003 to 4512 and four fabrics using the five-state PCIe CRM, modem CMA/DSM/UIO, CDSP firmware and rails, WCN786x GPIO/HS UART, ADSP/TDM/3 I2C amplifiers, LLCC banks, camera RSC 3x2 channels, SOCCP fences, MMRM, SMMU proxy, main camera rails and 4 sensor MCLK routes")
    print("PASS sensor ADSP/GLINK, root and sensor SMMU CBs, protected display CMA, EVA bank and camera-display proxy on eight P11U trees")
    print("PASS WCN SoundWire master and slave, QUP2 DMA streams, both camera I2C controllers and their four clients, and three camera flash handles to PMH0101 channel 1 (500 mA) on all eight boards")
    print("PASS four Canoe and four CanoeP roots, separate QUP4 touch, NXP NFC and SC96281 SEs/DMA masks, NFC GPIOs, rail and BOB1 cell, the selected ASoC codecs and four SSR providers")
    if a.bluetooth:
        bluetooth_firmware(a.bluetooth, a.firmware_rom)
    if a.firmware:
        for name in resources[0]:
            for region in sorted({board_regions[name] for board_regions in resources}):
                mdt(a.firmware, name, region)
        radio_firmware(a.firmware, a.firmware_rom)
    if all(runtime_paths):
        runtime(*runtime_paths)
if __name__ == "__main__":
    main()
