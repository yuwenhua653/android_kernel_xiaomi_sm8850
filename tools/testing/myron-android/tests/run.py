#!/usr/bin/env python3
"""Compile the named driver functions verbatim and exercise their error paths."""
import argparse
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

from check_boards import nodes, strings
from check_hardware import cells

here = Path(__file__).resolve().parent

def definitions(source, names):
    text = source.read_text()
    bodies = []
    for name in names:
        m = re.search(r"^(?:static )?[a-zA-Z_][^\n;{}]*?\b" + re.escape(name) + r"\([^;{]*?\)\s*\{.*?^\}", text, re.M | re.S)
        if m is None:
            raise RuntimeError(f"{name} is missing from {source}")
        line = text.count("\n", 0, m.start()) + 1
        bodies.append(f'#line {line} "{source}"\n' + m[0] + "\n")
    return "".join(bodies)

def check(label, source, names, cflags=(), types=""):
    wrapper = (here / f"{label}.c").read_text()
    assert wrapper.count("/* DRIVER FUNCTIONS */") == 1
    wrapper = wrapper.replace("/* DRIVER TYPES */", types)
    content = wrapper.replace("/* DRIVER FUNCTIONS */", definitions(source, names))
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp, "test.c")
        exe = Path(tmp, "test")
        c.write_text(content)
        subprocess.run([os.environ.get("TEST_CC", "cc"), "-std=gnu11", "-Wall",
                        "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Werror",
                        "-fsanitize=undefined", "-fno-sanitize-recover=all", *cflags, c, "-o", exe], check=True)
        subprocess.run([exe], check=True)

def check_camera_rsc(kernel):
    source = kernel / "drivers/soc/qcom/rpmh-cam.c"
    text = source.read_text()
    constants = text[text.index("#define CAM_DRVS"):text.index("struct cam_rsc {")]
    actions = re.search(r"enum cam_rsc_action [^;]+;", text)[0]
    check("camera_rsc", source, ["rpmh_rsc_cache_channel", "cam_rsc_check_capacity",
          "cam_rsc_write_tcs", "cam_rsc_ack", "cam_rsc_apply"], types=constants + actions)

def sm_program_flags(dtb):
    controllers = [props for props in nodes(dtb.read_bytes()).values()
                   if "qcom,pci-msm" in strings(props.get("compatible", b""))]
    controller, = controllers
    flags = []
    for macro, prop in (("SM_PROGRAM", "seq"), ("SM_BRANCHES", "branch-seq"),
                        ("SM_BRANCH_OFFSET", "branch-offset"), ("SM_START_OFFSET", "start-offset")):
        words = cells(controller[f"qcom,pcie-sm-{prop}"])
        flags.append(f"-D{macro}=" + ",".join(hex(word) for word in words))
    return flags

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kernel", type=Path)
    p.add_argument("modules", type=Path)
    p.add_argument("--boot-dtb", type=Path, help="Run the PCIe sequencer check with this merged board program")
    a = p.parse_args()
    check("nfc_client", a.kernel / "drivers/firmware/qcom/smcinvoke/nfc.c",
          ["nfc_invoke", "qcom_qtee_nfc_get_state"])
    check("nfc_lifecycle", a.modules / "nxp/opensource/driver/nfc/common.c",
          ["nfc_clkreq_wakeup", "nfc_release_post_init", "gpio_free_all", "nfc_post_init"])
    nfc = a.modules / "nxp/opensource/driver/nfc"
    check("nfc_wake", nfc / "i2c_drv.c", ["nfc_i2c_dev_suspend", "nfc_i2c_dev_resume"],
          types=definitions(nfc / "common_qcom.c", ["nfc_bob1_set"]))
    check("mhi_drv_pm", a.kernel / "drivers/bus/mhi/host/pm.c",
          ["mhi_pm_drv_suspend", "mhi_pm_drv_resume"])
    check("mhi_active_wake", a.kernel / "drivers/bus/mhi/host/pm.c",
          ["mhi_device_count_vote", "mhi_device_get_active_atomic",
           "mhi_device_put_no_access", "mhi_device_get_sync", "mhi_device_put"])
    check("bq_resume", a.kernel / "drivers/i2c/busses/myron/myron_bq27z561.c",
          ["bq_poll", "bq_resume"])
    check("pcie_cesta_pm", a.kernel / "drivers/pci/controller/pci-msm.c",
          ["msm_pcie_drv_suspend", "msm_pcie_drv_resume"])
    qrtr = a.kernel / "net/qrtr/mhi.c"
    qrtr_types = re.search(r"struct qrtr_mhi_dev \{.*?\n\};", qrtr.read_text(), re.S)[0]
    check("qrtr_pm", qrtr, ["qcom_mhi_qrtr_queue_dl_buffers",
          "qcom_mhi_qrtr_pm_suspend_late", "qcom_mhi_qrtr_pm_resume_early"], types=qrtr_types)
    check("pcie_power_retry", a.kernel / "drivers/pci/controller/pci-msm.c",
          ["msm_pcie_genpd_gdsc_enable", "msm_pcie_genpd_gdsc_disable",
           "msm_pcie_genpd_gdsc_init", "msm_pcie_reg_gdsc_init"])
    check("pcie_resume_owner", a.kernel / "drivers/pci/controller/pci-msm.c",
          ["msm_pcie_handle_pm_resume"])
    check("cnss_pm_retry", a.modules / "qcom/opensource/wlan/platform/cnss2/pci.c",
          ["cnss_set_pci_config_space", "cnss_pci_set_power_state",
           "cnss_pci_resume_bus", "cnss_pci_suspend_bus"])
    pdc = a.kernel / "drivers/irqchip/qcom-pdc.c"
    pdc_types = re.search(r"enum pdc_irq_config_bits \{.*?\n\};", pdc.read_text(), re.S)[0]
    check("pdc_spi", pdc, ["pdc_spi_config_init", "pdc_spi_config_validate",
          "pdc_spi_config_write", "qcom_pdc_gic_set_type"], types=pdc_types)
    check("rpmh_batch", a.kernel / "drivers/soc/qcom/rpmh.c", ["flush_batch", "rpmh_flush"])
    check("suspend_context", a.kernel / "arch/arm64/kernel/suspend.c", ["cpu_suspend"])
    check("cpufreq_cache", a.kernel / "drivers/cpufreq/cpufreq.c",
          ["__resolve_freq", "cpufreq_driver_resolve_freq", "__cpufreq_driver_target", "cpufreq_set_policy"])
    check("rpmh_pm_cleanup", a.kernel / "drivers/soc/qcom/rpmh-rsc.c",
          ["rpmh_rsc_pd_detach", "rpmh_rsc_pd_attach", "rpmh_rsc_cpu_pm_unregister"])
    check("icc_path_cleanup", a.kernel / "drivers/interconnect/core.c",
          ["of_icc_get_by_index", "icc_get"])
    cc = a.kernel / "drivers/clk/qcom"
    clock_core = definitions(a.kernel / "drivers/clk/clk.c",
        ["clk_core_hold_state", "clk_unprepare_disable_dev_subtree", "clk_sync_state"])
    clock_callbacks = "".join(definitions(cc / f, [fn]) for f, fn in (
        ("gcc-canoe.c", "gcc_canoe_sync_state"),
        ("dispcc-canoe.c", "disp_cc_canoe_sync_state"),
        ("gpucc-canoe.c", "gpu_cc_canoe_sync_state")))
    check("clock_handoff", cc / "clk-canoe-vdd.h", ["canoe_release_handoff"],
          types=clock_core + "\nstatic void canoe_release_handoff(struct device *);\n" + clock_callbacks)
    cpucp = a.kernel / "drivers/mailbox/qcom-cpucp-v2.c"
    cpucp_text = cpucp.read_text()
    cpucp_types = cpucp_text[cpucp_text.index("#define CPUCP_V2_CHANNELS"):cpucp_text.index("static void cpucp_v2_update")]
    check("cpucp_v2", cpucp, ["cpucp_v2_update", "cpucp_v2_irq", "cpucp_v2_startup", "cpucp_v2_shutdown", "cpucp_v2_send"], types=cpucp_types)
    scmi = a.kernel / "drivers/firmware/arm_scmi/transports/mailbox.c"
    scmi_types = re.search(r"struct scmi_mailbox \{.*?\n\};", scmi.read_text(), re.S)[0]
    check("scmi_mailbox_setup", scmi, ["mailbox_chan_setup"], types=scmi_types)
    check("ocp_events", a.kernel / "drivers/regulator/qti-ocp-notifier.c",
          ["ocp_decode", "ocp_process_entry", "ocp_read_log"])
    mca = a.kernel / "drivers/power/supply/myron_mca_readonly/myron_mca_readonly.c"
    mca_text = mca.read_text()
    check("charge_link_recovery", mca, ["mr_invalidate", "mr_state"])
    check("charge_freeze", mca,
          ["mr_queue_notify", "mr_invalidate", "mr_supply_fresh", "mr_notify_work"])
    types = "\n".join(re.search(pattern, mca_text, re.S)[0] for pattern in (
        r"static const u32 mr_properties\[.*?\};", r"static const u32 mr_extra_properties\[.*?\};",
        r"struct mr_response \{.*?\} __packed;"))
    check("charge_telemetry", mca, ["mr_property_allowed", "mr_extra_property_allowed", "mr_status", "mr_receive"], types=types)
    check("usb_supply_parent", mca, ["mr_register_supply"])
    pd = a.kernel / "drivers/power/supply/mca/mca_protocol/protocol_pd/qcom_tcpc/qcom_adsp_pd_protocol.c"
    pd_types = re.search(r"enum adsp_pd_prop \{.*?\};", pd.read_text(), re.S)[0]
    pd_types += "\n" + re.search(r"static const u32 mr_extra_properties\[.*?\};", mca_text, re.S)[0]
    pd_types += "\n" + definitions(mca, ["mr_extra_property_allowed"])
    check("pd_telemetry", pd, ["adsp_pd_protocol_get_pps_max_cur",
          "adsp_pd_protocol_get_pps_status", "adsp_pd_protocol_get_pps_apdo_max",
          "adsp_pd_protocol_set_fixed_pd_volt"], types=pd_types)

    adc = a.kernel / "drivers/iio/adc/myron-adc5"
    scale = adc / "vadc.c"
    adc_constants = re.search(r"^#define ADC5_GEN3_EOC_CHAN_0[^\n]+", (adc / "adc5.c").read_text(), re.M)[0]
    table = re.search(r"static const struct vadc_map_pt adcmap7_100k\[\].*?\};", scale.read_text(), re.S)[0]
    adc_types = "\n".join((adc_constants, table,
        definitions(a.kernel / "include/linux/fixp-arith.h", ["fixp_linear_interpolate"]),
        definitions(adc / "adc5.c", ["adc5_immediate_status"])))
    check("adc5_thermal", scale, ["qcom_vadc_map_voltage_temp",
        "qcom_vadc_map_temp_voltage", "adc_code_to_resistance",
        "qcom_vadc7_scale_hw_calib_therm", "adc_tm_scale_therm_voltage_100k_gen3"],
        types=adc_types)
    check("charge_guard", a.kernel / "drivers/power/supply/mca/include/mca/common/mca_charge_guard.h",
          ["mca_charge_require_thermal", "mca_charge_allow_power_path", "mca_charge_allow_enable"])
    native = a.kernel / "drivers/power/supply/mca"
    smem = native / "mca_common/mca_qcom_smem.c"
    check("charge_smem", smem, ["mca_qcom_smem_acquire",
          "mca_qcom_smem_is_zero_speed", "mca_qcom_smem_init", "mca_qcom_smem_exit"],
          types=re.search(r"struct mca_smem_battery_info \{.*?\};", smem.read_text(), re.S)[0])
    check("charge_debugfs", native / "mca_common/mca_sysfs.c",
          ["mca_debugfs_create_group", "mca_debugfs_remove_group"],
          ["-I", str(a.kernel / "tools/include")])
    check("business_shutdown", native / "mca_business/business_charger/mca_business_charger.c",
          ["business_charger_queue", "business_charger_add_event_node",
           "business_charger_quiesce", "business_charger_event_thread"],
          ["-I", str(a.kernel / "tools/include")])
    check("buck_shutdown", native / "mca_strategy/strategy_charger/mca_strategy_buckchg.c",
          ["strategy_buckchg_queue", "strategy_buckchg_quiesce"])
    check("camera_clk_enable", a.modules / "qcom/opensource/camera-kernel/drivers/cam_utils/cam_soc_util.c",
          ["cam_soc_util_clk_enable"])
    check("charge_if_owners", native / "mca_common/mca_charge_interface.c",
          ["mca_charge_if_ops_register", "mca_charge_if_ops_unregister"])
    check("wireless_owners", native / "mca_platform/mca_platform_wireless_class.c",
          ["platform_wireless_class_get_ic_ops",
           "platform_class_wireless_register_ops",
           "platform_class_wireless_unregister_ops"])
    glink = native / "mca_common/mca_adsp_glink.c"
    wire = glink.read_text()
    wire = wire[wire.index("#define MCA_ADSP_GLINK_OWNER"):wire.index("struct mca_adsp_notify_event")]
    check("native_glink", glink, ["mca_adsp_glink_begin_request",
          "mca_adsp_glink_finish_request", "mca_adsp_glink_state_cb",
          "mca_adsp_glink_handle_message", "mca_adsp_glink_transfer"], types=wire)
    fg = native / "mca_hardware_ic/fuelgauge_ic/bq27z561/bq27z561.c"
    fg_constants = "\n".join(re.findall(r"^#define FG_(?:TEMP|VOLT|CURR)_(?:LOW|HIGH)_TH[^\n]+", fg.read_text(), re.M))
    fg_constants += "\n" + re.search(r"^#define BYTES_TO_U16\(bytes\)[^\n]+\n[^\n]+", fg.read_text(), re.M)[0]
    check("fg_samples", fg, ["fg_convert_bytes_to_volt", "fg_convert_bytes_to_curr",
          "fg_convert_bytes_to_temp", "fg_convert_bytes_to_original_temp"], types=fg_constants)
    strategy = native / "mca_strategy/mca_strategy_class.c"
    check("jeita_policy", native / "mca_strategy/strategy_charger/mca_buckchg_jeita.c",
          ["mca_buckchg_jeita_get_curr"], types=definitions(strategy,
          ["mca_strategy_jeita_publish", "mca_strategy_jeita_ready"]))
    pmic = native / "mca_qcom_subpmic_proxy/mca_qcom_subpmic_proxy.c"
    pmic_constants = "\n".join("#define " + name + " " + value for name, value in
        re.findall(r"(SUBPMIC_PROP_(?:USB_ONLINE|ENABLE_CHARGING|CP_STATE|OTG_CFG|CID_CFG|EU_MODEL))\s*=\s*(0x[0-9a-fA-F]+)",
                   pmic.read_text()))
    check("subpmic_gate", pmic, ["qcom_subpmic_read_usb_online", "qcom_subpmic_session_valid",
          "qcom_subpmic_write_stop_locked", "qcom_subpmic_schedule_stop_retry",
          "qcom_subpmic_retry_stop", "qcom_subpmic_enable_charging",
          "qcom_subpmic_sync_cfg_work"], types=pmic_constants)
    connector = a.kernel / "drivers/power/supply/mca/mca_hardware_monitor/mca_connector_antiburn.c"
    connector_constants = "\n".join(re.findall(
        r"^#define (?:CONNECTOR_ANTIBURN_WORK_INTERVAL_(?:NORMAL|FAST)|NTC_SCALE_TEMP)\s+\d+[^\n]*",
        connector.read_text(), re.M))
    check("connector_guard", connector, ["connector_antiburn_blocked_locked",
        "connector_antiburn_is_triggered", "connector_antiburn_check_sample"],
        types=connector_constants)
    check("display", a.modules / "qcom/opensource/display-drivers/msm/sde/sde_encoder.c", ["_sde_encoder_delay_kickoff_processing"])
    check("pas", a.kernel / "drivers/remoteproc/qcom_q6v5_pas.c",
          ["canoe_boot_blocked", "qcom_pas_handover", "qcom_pas_power_down", "qcom_pas_unprepare", "qcom_pas_prepare",
           "qcom_pas_load", "qcom_pas_start", "qcom_pas_stop"])
    check("ipa_dump", a.modules / "qcom/opensource/dataipa/drivers/platform/msm/ipa/ipa_v3/ipa_elf_dump.c",
          ["ipa_ssr_driver_dump_register_region", "ipa_ssr_driver_dump_init", "ipa_ipc_logs_register_each_page"])
    subprocess.run([sys.executable, here / "test_camera_client.py", a.kernel, a.modules], check=True)
    check("soccp_fence", a.modules / "qcom/opensource/mm-drivers/hw_fence/src/hw_fence_drv_utils.c",
          ["_init_soccp_mem", "hw_fence_utils_release_mem"])
    check("synx_layout", a.modules / "qcom/opensource/synx-kernel/msm/synx/synx_global.c",
          ["synx_global_layout"])
    check("cache_frame", a.kernel / "drivers/soc/qcom/llcc-qcom.c",
          ["llcc_configure_staling_mode", "llcc_notif_staling_inc_counter"])
    check("audio", a.modules / "qcom/opensource/audio-kernel/dsp/msm_audio_ion.c",
          ["msm_audio_sg_phys_range", "msm_audio_set_ownership", "msm_audio_release_entry"])
    lpi = a.modules / "qcom/opensource/audio-kernel/soc/pinctrl-lpi.c"
    lpi_constants = lpi.read_text()
    lpi_constants = lpi_constants[lpi_constants.index("#define LPI_GPIO_REG_VAL_CTL"):
                                  lpi_constants.index("static bool lpi_dev_up;")]
    check("lpi_pins", lpi, ["lpi_gpio_read", "lpi_gpio_write",
          "lpi_gpio_set_mux", "lpi_drive_to_regval", "lpi_config_set"],
          types=lpi_constants)
    cdc = a.modules / "qcom/opensource/audio-kernel/asoc/codecs"
    clocks = cdc / "audio-ext-clk-up.c"
    clock_parents = re.search(r"static const char \* const audio_ext_pmi_div_clk\[\] = \{.*?\};",
                              clocks.read_text(), re.S)[0]
    check("cdc_clock", cdc / "msm-cdc-pinctrl.c", ["msm_cdc_pinctrl_apply"],
          types=clock_parents + "\n" + definitions(clocks, ["audio_ext_clk_parent_index"]))
    audio = a.modules / "qcom/opensource/audio-kernel"
    check("audio_machine_links", audio / "asoc/audio_machine.c",
          ["msm_audio_put_node", "msm_audio_parse_phandle", "msm_audio_clone_link_components",
           "msm_resolve_link_codecs"])
    check("snd_event_retry", audio / "soc/snd_event.c",
          ["check_and_update_fwk_state", "snd_event_detach_client", "snd_event_detach_all"])
    check("bt_swr_votes", cdc / "lpass-bt-swr.c",
          ["lpass_bt_swr_check_core_votes", "lpass_bt_swr_core_vote", "lpass_bt_swr_mclk_enable",
           "lpass_bt_swr_runtime_resume", "lpass_bt_swr_runtime_suspend"])
    check("spf_response", audio / "dsp/spf-core.c",
          ["spf_core_begin_request", "spf_core_end_request", "spf_core_callback"])
    gpi4 = a.kernel / "drivers/dma/qcom/gpi.c"
    receiver = native / "mca_hardware_ic/wireless_ic/sc96281/sc96281_core.c"
    wireless_i2c = a.kernel / "drivers/i2c/busses/i2c-qcom-geni.c"
    tce = re.search(r"enum msm_gpi_tce_code \{.*?\};", gpi4.read_text(), re.S)[0]
    check("qup4_nfc", wireless_i2c, ["myron_nfc_messages_allowed", "myron_nfc_dma_valid",
          "myron_qup4_board"], types=definitions(gpi4, ["myron_gpi_client_mask"]))
    check("qup4_wireless", wireless_i2c, ["myron_wireless_messages_allowed"], types=tce + "\n" +
          definitions(gpi4, ["myron_gpi_client_mask", "myron_gpi_i2c_completion_ok"]) +
          definitions(receiver, ["sc96281_aligned_span", "sc96281_read_block", "sc96281_write_block"]))
    check("wireless_dma", wireless_i2c, ["myron_qup4_tx_complete", "myron_qup4_rx_complete",
          "myron_qup4_release_mapping", "myron_qup4_gpi_xfer"])
    check("qup2_gpi", a.kernel / "drivers/i2c/busses/myron/msm_gpi.c",
          ["myron_gpi_camera_args", "myron_gpi_board_config"])
    check("tlmm", a.kernel / "drivers/pinctrl/qcom/pinctrl-msm.c", ["msm_gpio_set_wake_match"])
    check("wlan_iova", a.modules / "qcom/opensource/wlan/platform/cnss2/pci_qcom.c", ["cnss_parse_iova_window"])
    check("dma_domain_init", a.kernel / "drivers/iommu/dma-iommu.c", ["iommu_dma_init_domain"])
    check("mhi_firmware", a.kernel / "drivers/bus/mhi/host/boot.c",
          ["mhi_fw_load_type_get", "mhi_fw_load_handler"])
    check("mhi_status", a.kernel / "drivers/bus/mhi/host/boot.c",
          ["mhi_fw_xfer_result", "mhi_wait_fw_xfer"])
    check("mhi_mission", a.kernel / "drivers/bus/mhi/host/pm.c",
          ["mhi_poll_boot_ctrl_events", "mhi_sync_power_up"])
    check("mhi_dma_window", a.kernel / "drivers/bus/mhi/host/internal.h",
          ["mhi_boot_dma_in_window"], types=definitions(
          a.modules / "qcom/opensource/wlan/platform/cnss2/pci.c",
          ["cnss_dma_window_mask"]))
    check("flash_budget", a.kernel / "drivers/leds/flash/leds-qcom-flash.c",
          ["myron_flash_budget_ma", "myron_battery_limit_ma"])
    desktop = a.kernel / "fs/myron-desktop-test.c"
    hashes = desktop.read_text().split("/* SHA-256", 1)[1].split("static const char", 1)[0]
    check("desktop_policy", desktop, ["bluetooth_uses_vendor_interfaces", "bind_test_configs"], types=hashes[hashes.index("#define"):])
    i2c = a.kernel / "drivers/i2c/busses/myron/i2c-msm-geni.c"
    buses = re.search(r"enum myron_i2c_bus \{[^}]+\};", i2c.read_text())[0]
    check("i2c", i2c, ["myron_i2c_messages_allowed"], types=buses)
    check("i2c_xfer_power", i2c, ["geni_i2c_xfer"])
    camera = a.modules / "qcom/opensource/camera-kernel/drivers/cam_sensor_module"
    check("camera_resources", camera / "cam_sensor_utils/cam_sensor_util.c",
          ["cam_sensor_utils_parse_pm_ctrl_flag", "cam_sensor_util_parse_and_request_resources"])
    check("camera_io_power", camera / "cam_sensor_io/cam_sensor_io.c",
          ["camera_io_init", "camera_io_release"])
    crm = camera.parent / "cam_req_mgr/cam_req_mgr_dev.c"
    check("camera_components", crm, ["cam_req_mgr_component_master_bind", "cam_req_mgr_component_master_unbind"])
    check("camera_subdev", crm, ["cam_register_subdev", "cam_unregister_subdev"])
    check("rmtfs", a.kernel / "drivers/uio/uio_qcom_rmtfs.c", ["rmtfs_phys_range", "rmtfs_share", "rmtfs_reclaim"])
    check("pcie_wake", a.kernel / "drivers/pci/controller/pci-msm.c",
          ["msm_pcie_cesta_enable_drv", "msm_pcie_cesta_disable_drv"])
    check("crm_channel", a.kernel / "drivers/soc/qcom/crm-v2.c",
          ["crm_channel_switch_complete", "crm_cam_switch_diag", "crm_write_pwr_states"])
    check("pcie_vote", a.kernel / "drivers/pci/controller/pci-msm.c", ["msm_pcie_icc_vote"])
    fp = a.kernel / "drivers/input/fingerprint/mi_fp"
    check("fingerprint_power", fp / "fp_platform.c", ["fp_power_on", "fp_power_off"])
    check("fingerprint_read", fp / "fp_driver.c", ["fp_copy_vendor_info", "fp_read"])
    check("charge_quiesce", native / "mca_strategy/strategy_charger/mca_strategy_quickchg.c",
          ["mca_quick_charge_quiesce"])
    check("crm_active", a.kernel / "drivers/soc/qcom/crm-v2.c",
          ["crm_vote_completion", "crm_vote_complete_irq", "crm_fill_cmd", "crm_send_cmd"])
    check_camera_rsc(a.kernel)
    check("camcc_runtime", a.kernel / "drivers/clk/qcom/camcc-canoe.c", ["cam_cc_runtime_resume", "cam_cc_runtime_suspend", "cam_cc_runtime_cleanup"])
    check("canoe_access", a.kernel / "drivers/clk/qcom/clk-canoe-vdd.h", ["canoe_apply_votes", "canoe_set_access_level"])
    check("camcc_crm", a.kernel / "drivers/clk/qcom/camcc-canoe.c", ["cam_crm_level", "cam_sw_vote", "qcom_clk_crm_set_rate", "cam_prepare", "cam_determine"])
    check("camcc_handoff", a.kernel / "drivers/clk/qcom/camcc-canoe.c", ["cam_crm_pll_configure"])
    check("camera_pll", a.kernel / "drivers/clk/qcom/camcc-canoe.c", ["cam_pll_prepare"])
    check("pll_reset_latch", a.kernel / "drivers/clk/qcom/clk-alpha-pll.c",
          ["__alpha_pll_trion_set_rate", "alpha_pll_trion_set_rate", "alpha_pll_lucid_5lpe_set_rate"])
    check("gunyah_camera", a.kernel / "drivers/virt/gunyah/rsc_mgr_rpc.c",
          ["gunyah_rm_get_msgq_pair", "gunyah_rm_lend_range"])
    check("scm_assign", a.kernel / "drivers/firmware/qcom/qcom_scm.c", ["qcom_scm_assign_mem"])
    check("camera_smmu_dispatch", a.modules / "qcom/opensource/camera-kernel/drivers/cam_smmu/cam_smmu_api.c",
          ["cam_smmu_process_fault"])
    check("camera_smmu_fault", a.modules / "qcom/opensource/camera-kernel/drivers/cam_smmu/cam_smmu_api.c",
          ["cam_smmu_queue_fault", "cam_smmu_page_fault_work", "cam_smmu_fault_notify",
           "cam_smmu_start_fault_observer", "cam_smmu_stop_fault_observer",
           "cam_smmu_stop_faults", "cam_smmu_start_faults"])
    proxy = a.modules / "qcom/opensource/securemsm-kernel/smmu-proxy/qti-smmu-proxy-canoe.c"
    check("camera_acl", proxy.with_name("canoe-membuf.c"), ["camera_region_for_acl"])
    check("camera_permissions", proxy, ["camera_set_acl", "camera_preview_buffer"])
    check("sensor_locators", a.modules / "qcom/opensource/dsp-kernel/dsp/fastrpc_rpmsg.c",
          ["fastrpc_configure_service_locator", "fastrpc_release_service_locators"])
    check("sensor_pd", a.modules / "qcom/opensource/dsp-kernel/dsp/fastrpc.c",
          ["fastrpc_get_static_pd_session", "fastrpc_check_static_pd_status",
           "fastrpc_init_sensor_static_pd_status", "fastrpc_getpd_msgidx"])
    check("camera_parcel", proxy, ["camera_check_reply", "camera_check_iova", "camera_reclaim", "camera_lend"])
    check("icc_late_voter", a.kernel / "drivers/interconnect/qcom/icc-rpmh.c",
          ["qcom_icc_pre_aggregate", "qcom_icc_set", "qcom_icc_rpmh_xlate"])
    check("bcm_no_amc", a.kernel / "drivers/interconnect/qcom/bcm-voter.c",
          ["qcom_icc_bcm_voter_commit"], ["-I", str(a.kernel / "tools/include")])
    check("bcm_crm", a.kernel / "drivers/interconnect/qcom/bcm-voter.c",
          ["bcm_voter_configure_crm", "bcm_commit_crm"])
    check("pcie_sm", a.kernel / "drivers/pci/controller/pci-msm.c",
          ["msm_pcie_sm_extent", "msm_pcie_write_sm_override", "msm_pcie_bind_sm_overrides",
           "msm_pcie_sm_override_init", "msm_pcie_syscore_resume", "msm_pcie_cesta_load_sm_seq",
           "msm_pcie_cesta_init"], sm_program_flags(a.boot_dtb) if a.boot_dtb else ())
    check("wlan_command", a.modules / "qcom/opensource/wlan/qcacld-3.0/core/hdd/src/wlan_hdd_main.c",
          ["hdd_validate_wlan_string"])
    check("wlan_probe", a.modules / "qcom/opensource/wlan/qcacld-3.0/core/hdd/src/wlan_hdd_main.c",
          ["hdd_peach_probe", "hdd_peach_remove"])
