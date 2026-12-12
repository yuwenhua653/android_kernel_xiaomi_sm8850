// SPDX-License-Identifier: GPL-2.0
/*
 * sc96281_charger.c
 *
 * wireless ic driver
 *
 * Copyright (c) 2023-2023 Xiaomi Technologies Co., Ltd.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 */

#include <linux/i2c.h>
#include <linux/power_supply.h>
#include <mca/common/mca_nezha_psy.h>
#include <linux/device.h>
#include <linux/kernel.h>
#include <linux/interrupt.h>
#include <linux/delay.h>
#include <linux/irqreturn.h>
#include <linux/fs.h>
#include <linux/version.h>
#include <linux/regmap.h>
#include <linux/gpio.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_gpio.h>
#include <linux/module.h>
#include <mca/common/mca_nezha_report.h>
#include <linux/unaligned.h>
#include <linux/pinctrl/consumer.h>
#include <linux/notifier.h>
#include <linux/reboot.h>
//#include <linux/power_supply.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/sched.h>
#include <linux/kthread.h>
#include <linux/err.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>
#include <linux/regulator/machine.h>
#include <linux/debugfs.h>
#include <linux/bitops.h>
#include <linux/math64.h>
#include <linux/debugfs.h>
#include <linux/uaccess.h>
#include <linux/semaphore.h>
#include <linux/sched/clock.h>
#include <uapi/linux/sched/types.h>

#include "inc/sc96281_reg.h"



#include <mca/common/mca_log.h>
#include <mca/common/mca_event.h>
#include <mca/common/mca_parse_dts.h>
#include <mca/common/mca_adsp_glink.h>
#include <mca/platform/platform_wireless_class.h>
#include <mca/platform/platform_cp_class.h>
#include <mca/common/mca_sysfs.h>
#include <mca/strategy/strategy_class.h>
#include <mca/strategy/strategy_wireless_class.h>
/* WLS_FORWARD_CHARGER_MODE in the reviewed MCA strategy header. */
#define SC96281_MCA_FORWARD_2_1 2
#define SC96281_MCA_FORWARD_4_1 4
/* China OS4 firmware ABI at 0x1d4/0x1d8. Keep MCA's shared enum unchanged. */
#define SC96281_OS4_UUID_READY BIT(4)
#define SC96281_OS4_FC_DONE BIT(5)
#define SC96281_OS4_FIRST_FIXED_ADAPTER 9
#define SC96281_OS4_FIRST_VARIABLE_ADAPTER 14
#define SC96281_OS4_LAST_VARIABLE_ADAPTER 16

#ifndef MCA_LOG_TAG
#define MCA_LOG_TAG "sc96281"
#endif

#define SC96281_DRV_VERSION "1.0.0_G"
#define FOD_SIZE 16
#define I2C_RETRY_CNT 3

//--------------------------IIC API-----------------------------
static const struct regmap_config sc96281_regmap_config = {
	.reg_bits = 16,
	.val_bits = 8,
	.max_register = 0xFFFF,
};

static int __sc96281_read_block(struct sc96281 *sc, uint16_t reg, uint8_t *data,
				uint8_t length)
{
	int ret;

	ret = regmap_raw_read(sc->regmap, reg, data, length);
	if (ret < 0) {
		mca_log_err("i2c read fail: can't read from reg 0x%04X\n", reg);
	}

	return ret;
}

static int __sc96281_write_block(struct sc96281 *sc, uint16_t reg,
				 uint8_t *data, uint8_t length)
{
	int ret;

	ret = regmap_raw_write(sc->regmap, reg, data, length);
	if (ret < 0) {
		mca_log_err("i2c write fail: can't write 0x%04X: %d\n", reg,
			    ret);
	}

	return ret;
}

static int sc96281_read_block(struct sc96281 *sc, uint16_t reg, uint8_t *data,
			      uint8_t len)
{
	int ret;
	uint16_t alignAddr = reg & 0XFFFFFFFC;
	uint32_t alignOffs = reg % 4;
	uint8_t ext = (reg + len) % 4;
	uint16_t length = len;
	uint8_t *pbuf = NULL;

	if (sc->fw_program) {
		mca_log_err("firmware programming\n");
		return -1;
	}

	mutex_lock(&sc->i2c_rw_lock);
	length += alignOffs;
	if (ext != 0) {
		length += (4 - ext);
	}

	pbuf = kzalloc(length, GFP_KERNEL);
	if (!pbuf) {
		mutex_unlock(&sc->i2c_rw_lock);
		return -ENOMEM;
	}

	ret = __sc96281_read_block(sc, alignAddr, pbuf, length);
	if (ret) {
		mca_log_err("read fail\n");
	} else {
		memcpy(data, pbuf + alignOffs, len);
	}

	kfree(pbuf);
	mutex_unlock(&sc->i2c_rw_lock);

	return ret;
}

static int __sc96281_write_read_block(struct sc96281 *sc, uint16_t reg,
				      uint8_t *data, uint8_t len)
{
	int ret;
	uint16_t alignAddr = reg & 0XFFFFFFFC;
	uint32_t alignOffs = reg % 4;
	uint8_t ext = (reg + len) % 4;
	uint16_t length = len;
	uint8_t *pbuf = NULL;

	length += alignOffs;
	if (ext != 0) {
		length += (4 - ext);
	}

	pbuf = kzalloc(length, GFP_KERNEL);
	if (!pbuf) {
		return -ENOMEM;
	}

	ret = __sc96281_read_block(sc, alignAddr, pbuf, length);
	if (ret) {
		mca_log_err("read fail\n");
	} else {
		memcpy(data, pbuf + alignOffs, len);
	}

	kfree(pbuf);

	return ret;
}

static int sc96281_write_block(struct sc96281 *sc, uint16_t reg, uint8_t *data,
			       uint8_t len)
{
	int ret;
	uint16_t alignAddr = reg & 0XFFFFFFFC;
	uint32_t alignOffs = reg % 4;
	uint8_t ext = (reg + len) % 4;
	uint16_t length = len;
	uint8_t *pbuf = NULL;

	if (sc->fw_program) {
		mca_log_err("firmware programming\n");
		return -1;
	}

	mutex_lock(&sc->i2c_rw_lock);
	pbuf = kzalloc(len + 8, GFP_KERNEL);
	if (!pbuf) {
		mutex_unlock(&sc->i2c_rw_lock);
		return -ENOMEM;
	}
	if (alignOffs != 0) {
		ret = __sc96281_write_read_block(sc, alignAddr, pbuf, len + 8);
		if (ret) {
			mca_log_err(
				"sc96281 block read failed: reg=0x%04X len=%d ret=%d\n",
				alignAddr, alignOffs, ret);
			goto write_fail;
		}
		memcpy(pbuf + alignOffs, data, length);
		length += alignOffs;
	} else {
		memcpy(pbuf, data, length);
	}

	if (ext != 0) {
		ret = __sc96281_write_read_block(sc, alignAddr + length,
						 pbuf + length, 4 - ext);
		if (ret) {
			mca_log_err(
				"sc96281 block read failed: reg=0x%04X len=%d ret=%d\n",
				alignAddr + length, 4 - ext, ret);
			goto write_fail;
		}
		length += (4 - ext);
	}

	ret = __sc96281_write_block(sc, alignAddr, pbuf, length);

write_fail:
	kfree(pbuf);
	mutex_unlock(&sc->i2c_rw_lock);

	return ret;
}

//-------------------sc96281 system interface-------------------
#define read_cust(sc, member, p)                                      \
	sc96281_read_block(sc, (uint64_t)(&(member)), (uint8_t *)(p), \
			   (uint8_t)sizeof(member))

#define write_cust(sc, member, p)                                      \
	sc96281_write_block(sc, (uint64_t)(&(member)), (uint8_t *)(p), \
			    (uint8_t)sizeof(member))

static int sc96281_rx_set_cmd(struct sc96281 *sc, uint32_t cmd);

__maybe_unused int sc96281_get_chipid(struct sc96281 *sc, uint16_t *chip_id)
{
	int ret;

	ret = read_cust(sc, cust_rx.chip_id, chip_id);
	if (ret) {
		mca_log_err("sc96281 get chip id fail\n");
	}

	return ret;
}

static int sc96281_get_fwver(struct sc96281 *sc, uint32_t *fw_ver)
{
	int ret;

	ret = read_cust(sc, cust_rx.firmware_ver, fw_ver);
	if (ret) {
		mca_log_err("sc96281 get fw ver fail\n");
	}

	return ret;
}

static __maybe_unused int sc96281_get_image_fwver(const unsigned char *firmware,
				   const uint32_t len, uint32_t *image_ver)
{
	if (len < 0x200) {
		mca_log_err("Firmware image length is too short\n");
		return -1;
	}

	*image_ver = (uint32_t)firmware[0X100 + 4] & 0x00FF;
	*image_ver |= ((uint32_t)firmware[0X100 + 5] & 0x00FF) << 8;
	*image_ver |= ((uint32_t)firmware[0X100 + 6] & 0x00FF) << 16;
	*image_ver |= ((uint32_t)firmware[0X100 + 7] & 0x00FF) << 24;

	return 0;
}

__maybe_unused static int sc96281_get_hwver(struct sc96281 *sc,
					    uint32_t *hw_ver)
{
	int ret;

	ret = read_cust(sc, cust_rx.hardware_ver, hw_ver);
	if (ret) {
		mca_log_err("sc96281 get hw ver fail\n");
	}

	return ret;
}

__maybe_unused static int sc96281_get_gitver(struct sc96281 *sc,
					     uint32_t *git_ver)
{
	int ret;

	ret = read_cust(sc, cust_rx.git_ver, git_ver);
	if (ret) {
		mca_log_err("sc96281 get git ver fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_get_mcode(struct sc96281 *sc, uint32_t *mcode)
{
	int ret;

	ret = read_cust(sc, cust_rx.mfr_code, mcode);
	if (ret) {
		mca_log_err("sc96281 get mcode fail\n");
	}

	return ret;
}

int sc96281_get_tdie(struct sc96281 *sc, int16_t *tdie)
{
	int ret;

	ret = read_cust(sc, cust_rx.t_die, tdie);
	if (ret) {
		mca_log_err("sc96281 get tdie fail\n");
	} else {
		mca_log_info("sc96281 get tdie: %d\n", *tdie);
	}

	return ret;
}

int sc96281_check_i2c(struct sc96281 *sc)
{
	int ret = 0;
	uint8_t data = 0x55;

	ret = write_cust(sc, cust_rx.iic_check, &data);
	if (ret) {
		mca_log_err("sc96281 check i2c write fail\n");
		return ret;
	}

	msleep(20);

	ret = read_cust(sc, cust_rx.iic_check, &data);
	if (ret < 0) {
		mca_log_err("sc96281 check i2c read fail\n");
		return ret;
	}

	if (data == 0x55) {
		mca_log_info("i2c check ok!\n");
	} else {
		mca_log_err("i2c check failed!\n");
		return -1;
	}

	return ret;
}

//-------------------sc96281 RX interface-----------------------
static int sc96281_rx_set_cmd(struct sc96281 *sc, uint32_t cmd)
{
	int ret;

	ret = write_cust(sc, cust_rx.cmd, &cmd);
	if (ret) {
		mca_log_err("sc96281 rx set cmd %d fail\n", cmd);
	}

	return ret;
}

static int sc96281_rx_set_cust_cmd(struct sc96281 *sc, uint32_t cmd)
{
	int ret = 0;

	ret = write_cust(sc, cust_rx.mi_ctx.cmd, &cmd);
	if (ret) {
		mca_log_err("sc96281 rx set cust cmd %d fail\n", cmd);
	}

	return ret;
}

static int sc96281_rx_get_cust_flag(struct sc96281 *sc, uint32_t *func_flag)
{
	int ret = 0;

	ret = read_cust(sc, cust_rx.mi_ctx.fun_flag, func_flag);
	if (ret) {
		mca_log_err("sc96281 rx get cust flag fail\n");
	} else {
		mca_log_info("sc96281 rx get cust flag 0x%x\n", *func_flag);
	}

	return ret;
}

__maybe_unused int sc96281_rx_get_mode(struct sc96281 *sc, bool *is_epp)
{
	int ret;
	uint32_t rx_mode;

	ret = read_cust(sc, cust_rx.mode, &rx_mode);
	if (ret) {
		mca_log_err("sc96281 get rx mode fail\n");
		return -EINVAL;
	}

	if (rx_mode & WORK_MODE_EPP) {
		*is_epp = true;
		mca_log_info("SC96281 Rx power profile is EPP\n");
	} else {
		*is_epp = false;
		mca_log_info("SC96281 Rx power profile is BPP\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_get_ce_value(struct sc96281 *sc, int8_t *ce)
{
	int ret;

	ret = read_cust(sc, cust_rx.cep_value, ce);
	if (ret) {
		mca_log_err("sc96281 get rx value fail\n");
	}
	return ret;
}

__maybe_unused int sc96281_rx_get_frequecy(struct sc96281 *sc, uint16_t *freq)
{
	int ret;

	ret = read_cust(sc, cust_rx.power_freq, freq);
	if (ret) {
		mca_log_err("sc96281 get mcode fail\n");
	}

	return ret;
}

int sc96281_rx_get_vrect(struct sc96281 *sc, uint16_t *vrect)
{
	int ret;

	ret = read_cust(sc, cust_rx.vrect, vrect);
	if (ret) {
		mca_log_err("sc96281 get vrect fail\n");
	} else {
		mca_log_info("sc96281 get vrect: %d\n", *vrect);
	}

	return ret;
}

int sc96281_rx_get_vout(struct sc96281 *sc, uint16_t *volt)
{
	int ret;

	ret = read_cust(sc, cust_rx.vout, volt);
	if (ret) {
		mca_log_err("sc96281 get vout fail\n");
	} else {
		mca_log_info("sc96281 get vout: %d\n", *volt);
	}

	return ret;
}

int sc96281_rx_get_iout(struct sc96281 *sc, uint16_t *curr)
{
	int ret;

	ret = read_cust(sc, cust_rx.iout, curr);
	if (ret) {
		mca_log_err("sc96281 get iout fail\n");
	} else {
		mca_log_info("sc96281 get iout: %d\n", *curr);
	}

	return ret;
}

int sc96281_rx_set_Vout(struct sc96281 *sc, uint16_t vout)
{
	int ret;

	ret = write_cust(sc, cust_rx.target_vout, &vout);
	if (ret) {
		mca_log_err("sc96281 set vout fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_RX_VOUT_CHANGE);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_set_Ilimit(struct sc96281 *sc, uint16_t ilimt)
{
	int ret;

	ret = write_cust(sc, cust_rx.ilimit, &ilimt);
	if (ret) {
		mca_log_err("sc96281 set ilimit fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_MAX_I_CHANGE);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_set_vout_ovp(struct sc96281 *sc, uint16_t vovp)
{
	int ret;

	ret = write_cust(sc, cust_rx.ovp, &vovp);
	if (ret) {
		mca_log_err("sc96281 set vout ovp fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_OVP_CHANGE);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_set_vout_ocp(struct sc96281 *sc, uint16_t iocp)
{
	int ret;

	ret = write_cust(sc, cust_rx.ocp, &iocp);
	if (ret) {
		mca_log_err("sc96281 set iout ocp fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_OCP_CHANGE);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_set_otp(struct sc96281 *sc, uint16_t otp)
{
	int ret;

	ret = write_cust(sc, cust_rx.otp, &otp);
	if (ret) {
		mca_log_err("sc96281 set otp fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_OTP_CHANGE);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_send_ept(struct sc96281 *sc, ept_reason_t ept_v)
{
	int ret;

	ret = write_cust(sc, cust_rx.ept_reason, &ept_v);
	if (ret) {
		mca_log_err("sc96281 clear rx int fail\n");
		return ret;
	}

	ret = sc96281_rx_set_cmd(sc, AP_CMD_RX_SEND_EPT);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	}

	return ret;
}

int sc96281_rx_recv_fsk_pkt(struct sc96281 *sc, fsk_pkt_t *fsk)
{
	int ret;

	ret = read_cust(sc, cust_rx.fsk_pkt, fsk);
	if (ret) {
		mca_log_err("sc96281 read recv fsk pkt fail\n");
	}

	return ret;
}

int sc96281_rx_send_ask_pkt(struct sc96281 *sc, ask_pkt_t *ask, bool is_resp)
{
	int ret;

	ret = write_cust(sc, cust_rx.ask_pkt, ask);
	if (ret) {
		mca_log_err("sc96281 write send ask pkt 0x%x fail\n",
			    ask->header);
		return ret;
	}

	if (is_resp)
		ret = sc96281_rx_set_cust_cmd(sc, CUST_CMD_RX_TP_SEND);
	else
		ret = sc96281_rx_set_cmd(sc, AP_CMD_SEND_PPP);

	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	} else {
		mca_log_info("sc96281 set cmd ask 0x%X %X %X %X %X %X %X %X",
			     ask->header, ask->msg[0], ask->msg[1], ask->msg[2],
			     ask->msg[3], ask->msg[4], ask->msg[5],
			     ask->msg[6]);
	}

	return ret;
}

__maybe_unused int sc96281_rx_config_bpp_fod(struct sc96281 *sc,
					     fod_type_t *fod)
{
	int ret;

	ret = write_cust(sc, cust_rx.bpp_fod, fod);
	if (ret) {
		mca_log_err("sc96281 config bpp fod fail\n");
	}

	return ret;
}

__maybe_unused int sc96281_rx_config_epp_fod(struct sc96281 *sc,
					     fod_type_t *fod)
{
	int ret;

	ret = write_cust(sc, cust_rx.epp_fod, fod);
	if (ret) {
		mca_log_err("sc96281 config epp fod fail\n");
	}

	return ret;
}

int sc96281_set_fod(struct sc96281 *sc, fod_params_t *fod_params)
{
	int ret;
	if (fod_params->length != DEFAULT_FOD_PARAM_LEN) return -EINVAL;
	mutex_lock(&sc->data_transfer_lock);
	ret = write_cust(sc, cust_rx.bpp_fod, fod_params->params);
	if (!ret) ret = write_cust(sc, cust_rx.epp_fod,
		(uint8_t *)fod_params->params + sizeof(cust_rx.bpp_fod));
	if (!ret) ret = sc96281_rx_set_cust_cmd(sc, CUST_CMD_FOD_16_SEGMENT);
	mutex_unlock(&sc->data_transfer_lock);
	return ret;
}

int sc96281_rx_reneg(struct sc96281 *sc, int reneg_W)
{
	int ret;
	contract_t req;

	ret = read_cust(sc, cust_rx.neg_req_contract, &req);
	if (ret) {
		mca_log_err("read neg req fail\n");
		return ret;
	}

	req.guaranteed_power = reneg_W * 2;

	ret = write_cust(sc, cust_rx.neg_req_contract, &req);
	if (ret) {
		mca_log_err("write neg req fail\n");
		return ret;
	}

	return sc96281_rx_set_cmd(sc, AP_CMD_RX_RENEG);
}

int sc96281_vsys_ctrl(struct sc96281 *sc, bool enable)
{
	int ret;
	uint8_t vdd = enable ? 3 : 0;

	ret = write_cust(sc, cust_rx.vsys_cfg, &vdd);
	if (ret) {
		mca_log_err("write vsys ctrl fail\n");
	} else {
		mca_log_info("write vsys ctrl to %d success\n", enable);
	}

	return ret;
}

int sc96281_rx_clr_int(struct sc96281 *sc, uint32_t rxint)
{
	int ret;

	ret = write_cust(sc, cust_rx.irq_clr, &rxint);
	if (ret) {
		mca_log_err("sc96281 clear rx int fail\n");
	}

	return ret;
}

int sc96281_rx_get_int(struct sc96281 *sc, uint32_t *rxint)
{
	int ret;

	ret = read_cust(sc, cust_rx.irq_flag, rxint);
	if (ret) {
		mca_log_err("sc96281 clear rx int fail\n");
	}

	return ret;
}

//-------------------sc96281 TX interface-------------------
static int sc96281_tx_set_cmd(struct sc96281 *sc, uint32_t cmd)
{
	int ret;

	ret = write_cust(sc, cust_tx.cmd, &cmd);
	if (ret) {
		mca_log_err("sc96281 tx set cmd fail\n");
	}

	return ret;
}

static int sc96281_tx_enable(struct sc96281 *sc, bool enable)
{
	int ret;

	if (enable) {
		ret = sc96281_tx_set_cmd(sc, AP_CMD_TX_ENABLE);
		if (ret) {
			mca_log_err("enter TX mode fail\n");
		} else {
			mca_log_err("enter TX mode success\n");
		}
	} else {
		ret = sc96281_tx_set_cmd(sc, AP_CMD_TX_DISABLE);
		if (ret) {
			mca_log_err("exit TX mode fail\n");
		} else {
			mca_log_err("exit TX mode success\n");
		}
	}
	return ret;
}

__maybe_unused int sc96281_tx_get_ce_value(struct sc96281 *sc, int8_t *ce)
{
	int ret;

	ret = read_cust(sc, cust_tx.cep_value, ce);
	if (ret) {
		mca_log_err("sc96281 get tx value fail\n");
	}
	return ret;
}

static int sc96281_tx_fod_enable(struct sc96281 *sc, bool enable)
{
	int ret;

	if (enable) {
		ret = sc96281_tx_set_cmd(sc, AP_CMD_TX_FOD_ENABLE);
		if (ret) {
			mca_log_err("enable tx fod fail\n");
		} else {
			mca_log_err("enable tx fod success\n");
		}
	} else {
		ret = sc96281_tx_set_cmd(sc, AP_CMD_TX_FOD_DISABLE);
		if (ret) {
			mca_log_err("disable tx fod fail\n");
		} else {
			mca_log_err("disable tx fod success\n");
		}
	}

	return ret;
}

__maybe_unused int sc96281_tx_send_fsk_pkt(struct sc96281 *sc, fsk_pkt_t *fsk)
{
	int ret;

	ret = write_cust(sc, cust_tx.fsk_pkt, fsk);
	if (ret) {
		mca_log_err("sc96281 write send fsk pkt 0x%X fail\n",
			    fsk->header);
		return ret;
	}

	ret = sc96281_tx_set_cmd(sc, AP_CMD_SEND_PPP);
	if (ret) {
		mca_log_err("sc96281 set cmd fail\n");
	} else {
		mca_log_info("SC96281 tx send FSK=0x%X %X %X %X %X %X %X %X",
			     fsk->header, fsk->msg[0], fsk->msg[1], fsk->msg[2],
			     fsk->msg[3], fsk->msg[4], fsk->msg[5],
			     fsk->msg[6]);
	}

	return ret;
}

__maybe_unused static int sc96281_tx_recv_ask_pkt(struct sc96281 *sc,
						  ask_pkt_t *ask)
{
	int ret;

	ret = read_cust(sc, cust_tx.ask_pkt, ask);
	if (ret) {
		mca_log_err("sc96281 read recv ask pkt fail\n");
	} else {
		mca_log_info("SC96281 tx recv ASK=0x%X %X %X %X %X %X %X %X",
			     ask->header, ask->msg[0], ask->msg[1], ask->msg[2],
			     ask->msg[3], ask->msg[4], ask->msg[5],
			     ask->msg[6]);
	}

	return ret;
}

int sc96281_tx_clr_int(struct sc96281 *sc, uint32_t txint)
{
	int ret;

	ret = write_cust(sc, cust_tx.irq_clr, &txint);
	if (ret) {
		mca_log_err("sc96281 clear tx int fail\n");
	}

	return ret;
}

int sc96281_tx_get_int(struct sc96281 *sc, uint32_t *txint)
{
	int ret;

	ret = read_cust(sc, cust_tx.irq_flag, txint);
	if (ret) {
		mca_log_err("sc96281 clear tx int fail\n");
	}

	return ret;
}

#if 0
//-------------------Interrupt interface-------------------
static int ocp_irq_handler(struct sc96281 *sc)
{
	mca_log_info("trigger\n");

    return 0;
}

static int vout_ovp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int clamp_ovp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int ngate_ovp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int vout_lvp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int otp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int otp_160c_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int sleep_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int mode_change_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

//rx
static int rx_fsk_recv_irq_handler(struct sc96281 *sc)
{
    int ret;
    fsk_pkt_t fsk_pkt;

    mca_log_info("trigger\n");

    ret = sc96281_rx_recv_fsk_pkt(sc, &fsk_pkt);

    return ret;
}

static int rx_ppp_success_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_afc_det_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_profile_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_poweron_irq_handler(struct sc96281 *sc)
{
    int ret;
    uint32_t regval;

    mca_log_info("trigger\n");

    ret = sc96281_get_fwver(sc, &regval);
    mca_log_info(" fw ver : 0x%08x\n", regval);
    ret = sc96281_get_hwver(sc, &regval);
    mca_log_info(" hw ver : 0x%08x\n", regval);
    ret = sc96281_get_gitver(sc, &regval);
    mca_log_info(" git ver : 0x%08x\n", regval);

    return ret;
}

static int rx_ss_pkt_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_id_pkt_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_config_pkt_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_ready_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_ldo_on_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_ldo_off_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_pldo_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_scp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_reneg_success_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int rx_reneg_fail_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

//tx
static int tx_ask_recv_irq_handler(struct sc96281 *sc)
{
    int ret;
    ask_pkt_t ask_pkt;

    mca_log_info("trigger\n");

    ret = sc96281_tx_recv_ask_pkt(sc, &ask_pkt);
    return ret;
}

static int tx_ppp_timeout_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_ppp_success_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_profile_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_brg_ocp_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_detect_rx_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_remove_power_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_pt_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}


static int tx_fod_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_detect_tx_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_cep_timeout_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_rpp_timeout_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_ping_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_ss_pkg_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_id_pkg_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_cfg_pkg_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}

static int tx_power_on_irq_handler(struct sc96281 *sc)
{
    mca_log_info("trigger\n");
    return 0;
}


struct interrupt_handler {
    uint32_t bit_mask;
    int (*handler)(struct sc96281 *sc);
};

#define DECL_INTERRUPT_HANDLER(bit_m, xhandler) \
	{                                       \
		.bit_mask = bit_m,              \
		.handler = xhandler,            \
	}

static const struct interrupt_handler rx_irq_handlers[] = {
    DECL_INTERRUPT_HANDLER(WP_IRQ_OCP, ocp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OVP, vout_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_CLAMP_OVP, clamp_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_NGATE_OVP, ngate_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_LVP, vout_lvp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OTP, otp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OTP_160, otp_160c_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_SLEEP, sleep_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_MODE_CHANGE, mode_change_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PKT_RECV, rx_fsk_recv_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PPP_SUCCESS, rx_ppp_success_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_AFC, rx_afc_det_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PROFILE, rx_profile_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_POWER_ON, rx_poweron_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_SS_PKT, rx_ss_pkt_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_ID_PKT, rx_id_pkt_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_CFG_PKT, rx_config_pkt_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_READY, rx_ready_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_LDO_ON, rx_ldo_on_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_LDO_OFF, rx_ldo_off_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_LDO_OPP, rx_pldo_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_SCP, rx_scp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_RENEG_SUCCESS, rx_reneg_success_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_RX_RENEG_FAIL, rx_reneg_fail_irq_handler),
};

static const struct interrupt_handler tx_irq_handlers[] = {
    DECL_INTERRUPT_HANDLER(WP_IRQ_OCP, ocp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OVP, vout_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_CLAMP_OVP, clamp_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_NGATE_OVP, ngate_ovp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_LVP, vout_lvp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OTP, otp_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_OTP_160, otp_160c_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_SLEEP, sleep_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_MODE_CHANGE, mode_change_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PKT_RECV, tx_ask_recv_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PPP_TIMEOUT, tx_ppp_timeout_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PPP_SUCCESS, tx_ppp_success_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_PROFILE, tx_profile_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_DET_RX, tx_detect_rx_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_EPT, tx_remove_power_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_PT, tx_pt_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_FOD, tx_fod_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_DET_TX, tx_detect_tx_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_CEP_TIMEOUT, tx_cep_timeout_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_RPP_TIMEOUT, tx_rpp_timeout_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_PING, tx_ping_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_SS_PKT, tx_ss_pkg_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_ID_PKT, tx_id_pkg_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_CFG_PKT, tx_cfg_pkg_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_POWER_ON, tx_power_on_irq_handler),
    DECL_INTERRUPT_HANDLER(WP_IRQ_TX_BRG_OCP, tx_brg_ocp_irq_handler),
};

/*********************************************************************/
static ssize_t sc96281_show_registers(struct device *dev,
                struct device_attribute *attr, char *buf)
{
    struct sc96281 *sc = dev_get_drvdata(dev);
    int i = 0;
    uint32_t data;
    uint8_t tmpbuf[500];
    int len;
    int idx = 0;
    int ret;

    for (i = 0; i < 0x200 / 4; i++) {
        ret = sc96281_read_block(sc, i * 4, (uint8_t *)&data, 4);
        if (!ret)
        {
            len = snprintf(tmpbuf, PAGE_SIZE - idx,
                    "Reg[%04X] = 0x%08x\n", i * 4, data);
            memcpy(&buf[idx], tmpbuf, len);
            idx += len;
        }
    }

    return idx;
}

static ssize_t sc96281_store_register(struct device *dev,
            struct device_attribute *attr, const char *buf, size_t count)
{
    struct sc96281 *sc = dev_get_drvdata(dev);
    int ret;
    int reg;
    int len;
    uint32_t val;

    ret = sscanf(buf, "%x %x %x", &reg, &val, &len);
    if (ret == 3 && reg >= 0x0000 && reg <= 0x0200)
    {
        sc96281_write_block(sc, reg, (uint8_t *)&val, len);
    }

    return count;
}

static DEVICE_ATTR(registers, 0660, sc96281_show_registers,
        sc96281_store_register);

static void sc96281_create_device_node(struct device *dev)
{
    device_create_file(dev, &dev_attr_registers);
}
#endif

// -------------------ops functions-------------------
static int sc96281_enable_reverse_chg(bool enable, void *data)
{
	struct sc96281 *chip = data;
	int ret;

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready))
		return -ESHUTDOWN;
	/* A failed start command may still have reached the transmitter. */
	if (enable && chip->psy && (chip->usb_blocked || chip->fod_fault))
		return -EBUSY;
	if (enable)
		chip->tx_requested = true;
	ret = sc96281_tx_enable(chip, enable);
	if (!ret && !enable)
		chip->tx_requested = false;
	return ret;
}

static int sc96281_is_present(int *present, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	if (chip->proc_data.power_good_flag)
		*present = 1;
	else
		*present = 0;

	return 0;
}

static int sc96281_set_vout(int vout, void *data)
{
	int ret = 0;
	int8_t cep = 0;
	struct sc96281 *chip = (struct sc96281 *)data;

	guard(mutex)(&chip->fod_lock);
	if (!chip->proc_data.power_good_flag || !READ_ONCE(chip->ready))
		return -ENOTCONN;
	vout = clamp(vout < VOUT_SET_MIN_MV ? VOUT_SET_DEFAULT_MV : vout,
		     VOUT_SET_MIN_MV, VOUT_SET_MAX_MV);
	if (!chip->fod_valid)
		return -EAGAIN;
	mutex_lock(&chip->data_transfer_lock);
	msleep(20);

	if (READ_ONCE(chip->proc_data.parallel_charge)) {
		ret = sc96281_rx_get_ce_value(chip, &cep);
		if (ret)
			goto exit;
		if (ABS(cep) > ABS_CEP_VALUE &&
		    chip->proc_data.vout_setted <= vout) {
			ret = -EAGAIN;
			mca_log_info("vol:%d ,cep %d, not set\n", vout, cep);
			goto exit;
		}
	}

	ret = sc96281_rx_set_Vout(chip, (uint16_t)vout);
	if (ret) {
		mca_log_err("sc96281 set vout fail\n");
	} else {
		chip->proc_data.vout_setted = vout;
		mca_log_info("wls_set_vout: %d, cep: %d\n", vout, cep);
	}
exit:
	mutex_unlock(&chip->data_transfer_lock);
	return ret;
}

static int sc96281_get_vout(int *vout, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint16_t vol = 0;

	if (!chip->proc_data.power_good_flag) {
		*vout = 0;
		return -1;
	}

	ret = sc96281_rx_get_vout(chip, &vol);
	if (!ret)
		*vout = (int)vol;

	return ret;
}

static int sc96281_get_iout(int *iout, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint16_t cur = 0;

	if (!chip->proc_data.power_good_flag) {
		*iout = 0;
		return -1;
	}

	ret = sc96281_rx_get_iout(chip, &cur);
	if (!ret)
		*iout = (int)cur;

	return ret;
}

static int sc96281_get_vrect(int *vrect, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint16_t rect = 0;

	if (!chip->proc_data.power_good_flag) {
		*vrect = 0;
		return -1;
	}

	ret = sc96281_rx_get_vrect(chip, &rect);
	if (!ret)
		*vrect = (int)rect;

	return ret;
}

static int sc96281_get_temp(int *temp, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	int16_t tdie = 0;

	if (!chip->proc_data.power_good_flag) {
		*temp = 0;
		return -1;
	}

	ret = sc96281_get_tdie(chip, &tdie);
	if (ret)
		return ret;
	*temp = (int)tdie / 10;
	mca_log_info("wls_get_rx_temp: %d\n", *temp);
	return ret;
}

static int sc96281_get_fw_upgrade_fail_info(char **info, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*info = chip->fw_upgrade_fail_info;
	return 0;
}

#define SC96281_REG_RSV_EPPMODE_FAIL 0x1DA
static int sc96281_rx_get_rsv_eppmode_fail(int *fail, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;
	u16 val = 0;
	int ret;

	ret = sc96281_read_block(chip, SC96281_REG_RSV_EPPMODE_FAIL,
				 (uint8_t *)&val, 2);
	if (ret)
		mca_log_err("read rsv eppmode fail reg err: %d\n", ret);
	else
		mca_log_info("rsv_eppmode_fail: %d\n", val);

	*fail = val;
	return ret;
}

static int sc96281_get_tx_adapter(int *adapter, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	guard(mutex)(&chip->fod_lock);
	if (chip->proc_data.power_good_flag)
		*adapter = chip->proc_data.adapter_type;
	else
		*adapter = 0;

	mca_log_info("wls_get_adapter: %d\n", chip->proc_data.adapter_type);

	return 0;
}

static int sc96281_adapter_from_wire(u8 type)
{
	if (!IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA))
		return type ?: ADAPTER_AUTH_FAILED;
	if (type >= SC96281_OS4_FIRST_FIXED_ADAPTER && type <= SC96281_OS4_LAST_VARIABLE_ADAPTER)
		return ADAPTER_XIAOMI_QC3 + type - SC96281_OS4_FIRST_FIXED_ADAPTER;
	if (type >= ADAPTER_SDP && type <= ADAPTER_PD)
		return type;
	return ADAPTER_AUTH_FAILED;
}

static int sc96281_get_tx_adapter_by_i2c(int *adapter, void *data)
{
	struct sc96281 *chip = data;
	u8 type;
	int ret;

	guard(mutex)(&chip->fod_lock);
	if (!chip->proc_data.power_good_flag)
		return -ENOTCONN;
	ret = sc96281_read_block(chip, 0x01D8, &type, sizeof(type));
	if (ret)
		return ret;
	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) && chip->proc_data.wire_adapter != type)
		chip->fod_valid = false;
	chip->proc_data.wire_adapter = type;
	chip->proc_data.adapter_type = IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) ?
		sc96281_adapter_from_wire(type) : type;
	*adapter = chip->proc_data.adapter_type;
	return 0;
}

static int sc96281_drive_rx(struct sc96281 *chip, bool enable)
{
	int ret = gpio_direction_output(chip->enable_gpio, !enable);

	if (ret)
		return ret;
	ret = gpio_get_value_cansleep(chip->enable_gpio);
	if (ret < 0)
		return ret;
	return ret == !enable ? 0 : -EIO;
}

static int sc96281_set_enable_mode(bool enable, void *data)
{
	struct sc96281 *chip = data;
	int ret;

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready))
		return -ESHUTDOWN;
	/* An explicit policy request does not release a wired-input hold. */
	if (enable && chip->psy && (chip->usb_blocked || chip->tx_requested))
		return -EBUSY;
	ret = sc96281_drive_rx(chip, enable);
	chip->rx_disabled = !enable || ret;
	if (!enable)
		chip->fod_valid = false;
	if (!ret && enable)
		chip->fod_fault = false;
	if (!ret)
		mod_delayed_work(chip->workqueue, &chip->pg_detect_work, 0);
	return ret;
}

/* The stock business driver keeps the receiver asleep while USB is present
 * and waits 375 ms before releasing it on unplug. With the independent
 * Android supplies, follow the USB provider directly, including ADSP restart.
 */
static int sc96281_native_usb_state(struct sc96281 *chip, int online)
{
	bool block = online != 0;
	bool changed, sleep;
	int level, ret = 0;

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready))
		return -ESHUTDOWN;
	changed = chip->usb_blocked != block;
	chip->usb_blocked = block;
	if (block)
		chip->fod_valid = false;
	else if (chip->tx_requested)
		return 0;
	sleep = block || chip->rx_disabled || chip->fod_fault;
	level = gpio_get_value_cansleep(chip->enable_gpio);
	if (level != sleep)
		ret = sc96281_drive_rx(chip, !sleep);
	if (changed || level != sleep)
		mod_delayed_work(chip->workqueue, &chip->pg_detect_work, 0);
	return ret;
}

static void sc96281_usb_work(struct work_struct *work)
{
	struct sc96281 *chip = container_of(work, struct sc96281, usb_work.work);
	struct power_supply *usb;
	union power_supply_propval value;
	int ret, online = -ENODEV;

	if (!READ_ONCE(chip->ready))
		return;
	usb = power_supply_get_by_name("usb");
	if (usb) {
		ret = power_supply_get_property(usb, POWER_SUPPLY_PROP_ONLINE, &value);
		online = ret ?: value.intval;
		power_supply_put(usb);
	}
	if (!online && chip->usb_blocked) {
		unsigned long now = jiffies;

		/* USB uevents during settling must not advance the deadline. */
		if (!chip->usb_settling) {
			chip->usb_release_at = now + msecs_to_jiffies(375);
			chip->usb_settling = true;
		}
		if (time_before(now, chip->usb_release_at)) {
			mod_delayed_work(chip->workqueue, &chip->usb_work, chip->usb_release_at - now);
			return;
		}
	}
	chip->usb_settling = false;
	ret = sc96281_native_usb_state(chip, online);
	if ((ret || (online != 0 && online != 1)) && chip->usb_retries < 5 &&
	    READ_ONCE(chip->ready)) {
		chip->usb_retries++;
		mod_delayed_work(chip->workqueue, &chip->usb_work, msecs_to_jiffies(375));
	} else {
		chip->usb_retries = 0;
	}
}

static int sc96281_usb_changed(struct notifier_block *nb, unsigned long event, void *data)
{
	struct sc96281 *chip = container_of(nb, struct sc96281, usb_nb);
	struct power_supply *supply = data;

	if (event == PSY_EVENT_PROP_CHANGED && !strcmp(supply->desc->name, "usb") &&
	    READ_ONCE(chip->ready))
		mod_delayed_work(chip->workqueue, &chip->usb_work, 0);
	return NOTIFY_OK;
}

static void sc96281_unregister_usb(void *data)
{
	struct sc96281 *chip = data;

	power_supply_unreg_notifier(&chip->usb_nb);
}

static int sc96281_is_car_adapter(bool *enable, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	if (chip->proc_data.is_car_tx)
		*enable = true;
	else
		*enable = false;

	return 0;
}

static int sc96281_get_rx_rtx_mode(int *mode, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint32_t rx_mode;

	ret = read_cust(chip, cust_rx.mode, &rx_mode);
	if (ret) {
		mca_log_err("wls_get_rtx_mode fail\n");
		*mode = RX_MODE;
		return ret;
	} else {
		if (rx_mode & WORK_MODE_TX)
			*mode = RTX_MODE;
		else
			*mode = RX_MODE;
	}

	mca_log_info("%d\n", *mode);
	return ret;
}

static int sc96281_set_input_current_limit(int value, void *data)
{
	int prop = ADSP_PROP_ID_DC_INPUT_CURR_LIMIT;

	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA)) {
		if (value < 0)
			return -EINVAL;
		prop = ADSP_PROP_ID_NEZHA_WLS_INPUT_CURR_LIMIT;
	}
	return mca_adsp_glink_write_prop(prop, &value, sizeof(value));
}

static int sc96281_get_rx_int_flag(int *int_flag, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*int_flag = chip->proc_data.int_flag;

	return 0;
}

static int sc96281_get_rx_power_mode(u8 *power_mode, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint32_t rx_mode;

	ret = read_cust(chip, cust_rx.mode, &rx_mode);
	if (ret) {
		mca_log_err("wls_get_rx_pwrmode fail\n");
		*power_mode = RX_MODE;
		return ret;
	} else {
		if (rx_mode & WORK_MODE_EPP)
			*power_mode = 1;
		else
			*power_mode = 0;
	}

	mca_log_info("%d\n", *power_mode);
	return ret;
}

static void sc96281_fod_failure_locked(struct sc96281 *chip, int error)
{
	int ret = sc96281_drive_rx(chip, false);

	chip->fod_valid = false;
	chip->fod_fault = true;
	mod_delayed_work(chip->workqueue, &chip->pg_detect_work, 0);
	dev_err_ratelimited(chip->dev, "RX protection failed %d, sleep returned %d\n",
			    error, ret);
}

static int sc96281_read_auth_locked(struct sc96281 *chip, int *value)
{
	const bool os4 = IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA);
	const u32 uuid_ready = os4 ? SC96281_OS4_UUID_READY : PROJECT_FLAG_UUID;
	u32 flags, uuid = 0;
	u8 adapter = 0;
	int ret;

	ret = read_cust(chip, cust_rx.mi_ctx.fun_flag, &flags);
	if (ret)
		goto fail;
	if (os4 || (flags & PROJECT_FLAG_ADAPTER_TYPE)) {
		ret = read_cust(chip, cust_rx.mi_ctx.adapter_type, &adapter);
		if (ret)
			goto fail;
	}
	if (flags & uuid_ready) {
		ret = read_cust(chip, cust_rx.mi_ctx.tx_uuid, &uuid);
		if (ret)
			goto fail;
	}
	if (os4 || (flags & PROJECT_FLAG_ADAPTER_TYPE)) {
		if (os4 && chip->proc_data.wire_adapter != adapter)
			chip->fod_valid = false;
		chip->proc_data.wire_adapter = adapter;
		chip->proc_data.adapter_type = sc96281_adapter_from_wire(adapter);
	}
	if ((flags & uuid_ready) || os4) {
		if (!os4 || get_unaligned_be32(chip->proc_data.uuid) != uuid)
			chip->fod_valid = false;
		put_unaligned_be32(uuid, chip->proc_data.uuid);
	}
	if (os4) {
		/* Consumers compare authentication stages, not arbitrary flag bits. */
		if (chip->proc_data.adapter_type == ADAPTER_AUTH_FAILED)
			*value = 0;
		else if ((flags & uuid_ready) && uuid)
			*value = 4; /* AUTH_STATUS_UUID_OK */
		else
			*value = 2; /* AUTH_STATUS_USB_TYPE_OK */
	} else {
		*value = flags;
	}
	return 0;
fail:
	sc96281_fod_failure_locked(chip, ret);
	return ret;
}

static int sc96281_get_auth_value(int *value, void *data)
{
	struct sc96281 *chip = data;

	guard(mutex)(&chip->fod_lock);
	if (!chip->proc_data.power_good_flag || chip->fod_fault)
		return -ENOTCONN;
	return sc96281_read_auth_locked(chip, value);
}

static int sc96281_apply_fod_locked(struct sc96281 *chip);

static int sc96281_set_adapter_voltage(int voltage, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;

	if ((voltage < ADAPTER_VOL_MIN_MV) || (voltage > ADAPTER_VOL_MAX_MV))
		voltage = ADAPTER_VOL_DEFAULT_MV;

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready) || chip->fod_fault || !chip->proc_data.power_good_flag ||
	    gpio_get_value_cansleep(chip->enable_gpio))
		return -ENOTCONN;
	ret = sc96281_apply_fod_locked(chip);
	if (ret)
		return ret;
	ret = write_cust(chip, cust_rx.mi_ctx.fc_volt, &voltage);
	if (ret) {
		mca_log_err("wls_set_adapter_voltage to %dmV fail\n", voltage);
		return ret;
	}
	ret = sc96281_rx_set_cust_cmd(chip, CUST_CMD_RX_FAST_CHARGE);

	if (!ret)
		mca_log_info("wls_set_adapter_voltage to %dmV success\n", voltage);

	return ret;
}

static int sc96281_get_tx_uuid(u8 *uuid, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	guard(mutex)(&chip->fod_lock);
	if (chip->proc_data.power_good_flag)
		memcpy(uuid, chip->proc_data.uuid,
		       sizeof(chip->proc_data.uuid));
	else
		return -1;

	return 0;
}

/* OS4.0.7: Hall N low selects thick; N high/S low selects thin. */
static u8 sc96281_fod_case(bool hall_n, bool hall_s)
{
	if (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA))
		return !hall_n ? 2 : !hall_s;
	return !hall_n || !hall_s;
}

static const fod_params_t *sc96281_find_fod(const fod_params_t *rows,
		int count, u32 uuid)
{
	int i;

	for (i = 0; i < count; i++)
		if ((u32)rows[i].uuid == uuid)
			return &rows[i];
	return NULL;
}

/* The autonomous receiver has no MCA policy voter. Fixed-ratio adapter
 * families are identified by the receiver. For a variable-ratio pad, query
 * the switching pump only when the wireless input is its sole supply.
 */
static int sc96281_fod_mode(struct sc96281 *chip, int *mode)
{
	bool wireless, usb, switching;
	int ratio, ret;
	u8 adapter = chip->proc_data.wire_adapter;

	ret = mca_strategy_func_get_status(STRATEGY_FUNC_TYPE_BASIC_WIRELESS,
					   STRATEGY_STATUS_TYPE_MODE, mode);
	if (!ret && IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) &&
	    *mode != SC96281_MCA_FORWARD_2_1 && *mode != SC96281_MCA_FORWARD_4_1)
		return -ENODATA;
	if (ret != -ENODEV || !IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) || !chip->psy)
		return ret;
	if (adapter >= ADAPTER_SDP && adapter <= ADAPTER_PD) {
		*mode = SC96281_MCA_FORWARD_4_1; /* Normal table for a standard adapter. */
		return 0;
	}
	if (adapter >= SC96281_OS4_FIRST_FIXED_ADAPTER &&
	    adapter < SC96281_OS4_FIRST_VARIABLE_ADAPTER) {
		*mode = SC96281_MCA_FORWARD_2_1;
		return 0;
	}
	if (adapter < SC96281_OS4_FIRST_VARIABLE_ADAPTER ||
	    adapter > SC96281_OS4_LAST_VARIABLE_ADAPTER)
		return -ENODATA;
	ret = platform_class_cp_get_int_stat(CP_ROLE_MASTER, VWPC_PRESENT_STAT, &wireless);
	if (ret)
		return ret;
	ret = platform_class_cp_get_int_stat(CP_ROLE_MASTER, VUSB_PRESENT_STAT, &usb);
	if (ret)
		return ret;
	if (!wireless || usb)
		return -ENODATA;
	ret = platform_class_cp_get_mode(CP_ROLE_MASTER, &ratio);
	if (ret)
		return ret;
	ret = platform_class_cp_get_int_stat(CP_ROLE_MASTER, CP_SWITCHING_STAT, &switching);
	if (ret)
		return ret;
	if (!switching)
		return -ENODATA;
	switch (ratio) {
	case CP_MODE_FORWARD_2_1:
		*mode = SC96281_MCA_FORWARD_2_1;
		return 0;
	case CP_MODE_FORWARD_4_1:
		*mode = SC96281_MCA_FORWARD_4_1;
		return 0;
	default:
		return -ENODATA;
	}
}

static int sc96281_program_fod(int value, void *data)
{
	struct sc96281 *chip = data;
	fod_params_t selected;
	u32 uuid = ((u32)chip->proc_data.uuid[0] << 24) |
		((u32)chip->proc_data.uuid[1] << 16) |
		((u32)chip->proc_data.uuid[2] << 8) | chip->proc_data.uuid[3];
	const fod_params_t *params, *two_to_one;
	u8 case_id = READ_ONCE(chip->fod_case);
	int mode, ret;

	params = sc96281_find_fod(chip->fod_params, chip->fod_params_size, uuid);
	if (!params)
		params = &chip->fod_params_default;
	two_to_one = sc96281_find_fod(chip->fod_params_2_1,
		chip->fod_params_2_1_size, uuid);
	if (two_to_one) {
		ret = sc96281_fod_mode(chip, &mode);
		if (ret)
			return ret;
		if (mode == SC96281_MCA_FORWARD_2_1)
			params = two_to_one;
	}
	selected = *params;
	if (case_id == 1)
		memcpy(selected.params, selected.params_mag, sizeof(selected.params));
	else if (case_id == 2)
		memcpy(selected.params, selected.params_mag_thick, sizeof(selected.params));
	else if (case_id)
		return -EINVAL;
	return sc96281_set_fod(chip, &selected);
}

/* fod_lock also covers the subsequent voltage or power request. */
static int sc96281_apply_fod_locked(struct sc96281 *chip)
{
	int ret = sc96281_program_fod(0, chip);

	chip->fod_valid = !ret;
	if (ret)
		sc96281_fod_failure_locked(chip, ret);
	return ret;
}

static int sc96281_set_fod_params(int value, void *data)
{
	struct sc96281 *chip = data;

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready) || chip->fod_fault || !chip->proc_data.power_good_flag ||
	    gpio_get_value_cansleep(chip->enable_gpio))
		return -ENOTCONN;
	return sc96281_apply_fod_locked(chip);
}

static int sc96281_set_debug_fod_params(void *data)
{
	return -EOPNOTSUPP;
}

static int sc96281_set_debug_fod(int *args, int count, void *data)
{
	return -EOPNOTSUPP;
}

static int sc96281_get_debug_fod_type(WLS_DEBUG_SET_FOD_TYPE *type, void *data)
{
	*type = WLS_DEBUG_SET_FOD_NONE;
	return 0;
}

static int sc96281_get_rx_fastcharge_status(uint8_t *fc_flag, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint32_t fastchg_result = 0;

	ret = sc96281_rx_get_cust_flag(chip, &fastchg_result);
	if (ret)
		return ret;

	*fc_flag = fastchg_result & (IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) ?
				     SC96281_OS4_FC_DONE : PROJECT_FLAG_FAST_CHARGE);

	chip->proc_data.fc_flag = *fc_flag;

	mca_log_info("fastch result: %d\n", *fc_flag);

	return ret;
}

static uint8_t sizeof_msg(uint8_t header)
{
	uint8_t len;
	if (header < 0x20)
		len = 1;
	else if (header < 0x80)
		len = 2 + ((header - 0x20) >> 4);
	else if (header < 0xe0)
		len = 8 + ((header - 0x80) >> 3);
	else
		len = 20 + ((header - 0xe0) >> 2);
	return len;
}

static uint8_t private_sizeof(uint8_t header, uint8_t cmd)
{
	if (header == 0x2F && cmd == 0x62)
		return 4;
	else
		return 0;
}

static int sc96281_receive_transparent_data(uint8_t *rcv_value, int buff_len,
					    int *rcv_len, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	fsk_pkt_t fsk;
	int i = 0;
	int sent_len = 0, data_len = 0;
	int rcv_index = 0;
	bool is_resp = false;

	*rcv_len = 0;
	if (!chip->proc_data.power_good_flag)
		return -ENODEV;

	ret = sc96281_rx_recv_fsk_pkt(chip, &fsk);
	if (ret)
		return ret;

	mca_log_info("receive_transparent_data fsk=%X %X %X %X %X %X %X %X\n",
		     fsk.buff[0], fsk.buff[1], fsk.buff[2], fsk.buff[3],
		     fsk.buff[4], fsk.buff[5], fsk.buff[6], fsk.buff[7]);

	if ((chip->sent_pri_packet.header == 0x05 && fsk.header >= 0xF0 &&
	     fsk.header <= 0xF4) ||
	    (fsk.header == 0 || fsk.header == 0x33 || fsk.header == 0x55 ||
	     fsk.header == 0xFF)) {
		is_resp = true;
		data_len = 1;
	} else {
		data_len = private_sizeof(fsk.header, fsk.msg[0]);
	}
	if (data_len == 0)
		data_len = sizeof_msg(fsk.header);
	sent_len = sizeof_msg(chip->sent_pri_packet.header) + 1;

	mca_log_info("receive_transparent_data data_length=%d\n", data_len);
	if (sent_len > sizeof(chip->sent_pri_packet.buff) ||
	    data_len > sizeof(fsk.msg) || sent_len > 15 || data_len > 15 ||
	    sent_len + data_len > buff_len) {
		mca_log_info("receive_transparent_data buffer overflow\n");
		data_len = 0;
		return -1;
	}

	*rcv_len = (sent_len << 4) | (data_len);
	memcpy(&rcv_value[rcv_index], chip->sent_pri_packet.buff, sent_len);
	rcv_index += sent_len;

	if (is_resp) {
		rcv_value[rcv_index] = fsk.header;
		mca_log_info("receive_transparent_data fsk.header=0x%x\n",
			     fsk.header);
	} else if (fsk.header == 0x2F && fsk.msg[0] == 0x62) {
		for (i = 0; i < data_len; i++) {
			rcv_value[rcv_index + i] = fsk.buff[i];
			mca_log_info(
				"receive_transparent_data i=%d, data[i]=0x%x\n",
				i, rcv_value[rcv_index + i]);
		}
	} else {
		for (i = 0; i < data_len; i++) {
			rcv_value[rcv_index + i] = fsk.msg[i];
			mca_log_info(
				"receive_transparent_data i=%d, data[i]=0x%x\n",
				i, rcv_value[rcv_index + i]);
		}
	}
	mca_log_info("receive_transparent_data rcv_len=0x%x\n", *rcv_len);
	return ret;
}

static int sc96281_send_transparent_data(uint8_t *send_data, uint8_t length,
					 void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	ask_pkt_t ask = { 0 };
	bool is_resp = false;

	if (length < 3 || length > sizeof(ask.buff) + 1) return -EMSGSIZE;
	mca_log_info(
		"data[0] = 0x%x data[1] = 0x%x data[2] = 0x%x, length=%d\n",
		send_data[0], send_data[1], send_data[2], length);

	if (send_data[0] == 0 || send_data[0] == 1)
		is_resp = true;
	memcpy(ask.buff, &send_data[1],
	       length - 1); //compatible to existed code,ignore data[0]

	mutex_lock(&chip->data_transfer_lock);

	ret = sc96281_rx_send_ask_pkt(chip, &ask, is_resp);
	if (ret) {
		mca_log_err("send transparent data %d failed\n", length);
	} else {
		mca_log_info("send transparent data %d success\n", length);
		/* Cache the complete zero-padded packet actually written to RX. */
		chip->sent_pri_packet = ask;
	}

	mutex_unlock(&chip->data_transfer_lock);

	return ret;
}

static int sc96281_get_ss_voltage(int *ss_voltage, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint8_t ss = 0;

	if (!chip->proc_data.power_good_flag) {
		*ss_voltage = 0;
		return ret;
	}

	ret = read_cust(chip, cust_rx.sig_strength, &ss);
	if (ret) {
		mca_log_err("get ss failed\n");
		return ret;
	}

	*ss_voltage = ss * 8500 / 255;
	chip->proc_data.ss_voltage = *ss_voltage;
	mca_log_info("ss=%d, ss_voltage=%d\n", ss, *ss_voltage);

	return ret;
}

static int sc96281_do_renego(uint8_t max_power, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;

	mca_log_info("max_power = %d\n", max_power);

	guard(mutex)(&chip->fod_lock);
	if (!READ_ONCE(chip->ready) || !chip->proc_data.power_good_flag)
		return -ENOTCONN;
	if (!chip->fod_valid)
		return -EAGAIN;
	if (max_power > U8_MAX / 2)
		return -ERANGE;
	max_power *= 2;

	ret = write_cust(chip, cust_rx.mi_ctx.reneg_param, &max_power);
	if (ret) {
		mca_log_err("renegotiate write parameter failed\n");
		return ret;
	}

	ret = sc96281_rx_set_cust_cmd(chip, CUST_CMD_RX_RENEG);
	if (ret) {
		mca_log_err("renegotiate cmd failed\n");
		return ret;
	}

	return ret;
}

static int sc96281_set_parallel_charge(bool parallel, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	WRITE_ONCE(chip->proc_data.parallel_charge, parallel);
	mca_log_info("set_parallel_charge: %d\n", parallel);

	return 0;
}

static int sc96281_get_vout_setted(int *vout_setted, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*vout_setted = chip->proc_data.vout_setted;
	mca_log_info("vout_setted is %d\n", *vout_setted);

	return 0;
}

static int sc96281_get_poweroff_err_code(uint8_t *err_code, void *data)
{
	//struct sc96281 *chip = (struct sc96281 *)data;

	return 0;
}

static int sc96281_get_rx_err_code(uint8_t *err_code, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint32_t code = 0;

	ret = read_cust(chip, cust_rx.err_code, &code);
	if (ret) {
		mca_log_err("sc96281 rx get error code fail\n");
		return ret;
	}

	switch (code) {
	case ERROR_CODE_RX_AP_CMD:
		mca_log_info("sc96281 rx error AP_CMD\n");
		break;
	case ERROR_CODE_RX_AC_LOSS:
		mca_log_info("sc96281 rx error AC_LOSS\n");
		break;
	case ERROR_CODE_RX_SS_OVP:
		mca_log_info("sc96281 rx error SS_OVP\n");
		break;
	case ERROR_CODE_RX_VOUT_OVP:
		mca_log_info("sc96281 rx error VOUT_OVP\n");
		break;
	case ERROR_CODE_RX_OVP_SUSTAIN:
		mca_log_info("sc96281 rx error OVP_SUSTAIN\n");
		break;
	case ERROR_CODE_RX_OCP_ADC:
		mca_log_info("sc96281 rx error OCP_ADC\n");
		break;
	case ERROR_CODE_RX_OCP_HARD:
		mca_log_info("sc96281 rx error OCP_HARD\n");
		break;
	case ERROR_CODE_RX_SCP:
		mca_log_info("sc96281 rx error SCP\n");
		break;
	case ERROR_CODE_RX_OTP_HARD:
		mca_log_info("sc96281 rx error OTP_HARD\n");
		break;
	case ERROR_CODE_RX_OTP_110:
		mca_log_info("sc96281 rx error OTP_110\n");
		break;
	case ERROR_CODE_RX_NGATE_OVP:
		mca_log_info("sc96281 rx error NGATE_OVP\n");
		break;
	case ERROR_CODE_RX_LDO_OPP:
		mca_log_info("sc96281 rx error LDO_OPP\n");
		break;
	case ERROR_CODE_RX_SLEEP:
		mca_log_info("sc96281 rx error SLEEP\n");
		break;
	case ERROR_CODE_RX_HOP1:
		mca_log_info("sc96281 rx error HOP1\n");
		break;
	case ERROR_CODE_RX_HOP2:
		mca_log_info("sc96281 rx error HOP2\n");
		break;
	case ERROR_CODE_RX_HOP3:
		mca_log_info("sc96281 rx error HOP3\n");
		break;
	case ERROR_CODE_RX_VRECT_OVP:
		mca_log_info("sc96281 rx error Vrect OVP\n");
		break;
	default:
		mca_log_info("sc96281 rx error code unknow\n");
		break;
	}

	*err_code = (uint8_t)code;
	return ret;
}

static int sc96281_get_tx_err_code(uint8_t *err_code, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint32_t code = 0;

	ret = read_cust(chip, cust_tx.err_code, &code);
	if (ret) {
		mca_log_err("sc96281 tx get error code fail\n");
		return ret;
	}

	switch (code) {
	case ERROR_CODE_TX_PING_OVP:
		mca_log_info("sc96281 tx error PING_OVP\n");
		break;
	case ERROR_CODE_TX_PING_OCP:
		mca_log_info("sc96281 tx error PING_OCP\n");
		break;
	case ERROR_CODE_TX_OVP:
		mca_log_info("sc96281 tx error OVP\n");
		break;
	case ERROR_CODE_TX_OCP:
		mca_log_info("sc96281 tx error OCP\n");
		break;
	case ERROR_CODE_TX_BRIDGE_OCP:
		mca_log_info("sc96281 tx error BRIDGE_OCP\n");
		break;
	case ERROR_CODE_TX_CLAMP_OVP:
		mca_log_info("sc96281 tx error CLAMP_OVP\n");
		break;
	case ERROR_CODE_TX_LVP:
		mca_log_info("sc96281 tx error LVP\n");
		break;
	case ERROR_CODE_TX_OTP:
		mca_log_info("sc96281 tx error OTP\n");
		break;
	case ERROR_CODE_TX_OTP_HARD:
		mca_log_info("sc96281 tx error OTP_HARD\n");
		break;
	case ERROR_CODE_TX_PRE_FOD:
		mca_log_info("sc96281 tx error PRE_FOD\n");
		break;
	case ERROR_CODE_TX_FOD:
		mca_log_info("sc96281 tx error FOD\n");
		break;
	case ERROR_CODE_TX_CE_TIMEOUT:
		mca_log_info("sc96281 tx error CE_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_RP_TIMEOUT:
		mca_log_info("sc96281 tx error RP_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_NOT_SS:
		mca_log_info("sc96281 tx error NOT_SS\n");
		break;
	case ERROR_CODE_TX_NOT_ID:
		mca_log_info("sc96281 tx error NOT_ID\n");
		break;
	case ERROR_CODE_TX_NOT_XID:
		mca_log_info("sc96281 tx error NOT_XID\n");
		break;
	case ERROR_CODE_TX_NOT_CFG:
		mca_log_info("sc96281 tx error NOT_CFG\n");
		break;
	case ERROR_CODE_TX_SS_TIMEOUT:
		mca_log_info("sc96281 tx error SS_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_ID_TIMEOUT:
		mca_log_info("sc96281 tx error ID_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_XID_TIMEOUT:
		mca_log_info("sc96281 tx error XID_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_CFG_TIMEOUT:
		mca_log_info("sc96281 tx error CFG_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_NEG_TIMEOUT:
		mca_log_info("sc96281 tx error NEG_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_CAL_TIMEOUT:
		mca_log_info("sc96281 tx error CAL_TIMEOUT\n");
		break;
	case ERROR_CODE_TX_CFG_COUNT:
		mca_log_info("sc96281 tx error CFG_COUNT\n");
		break;
	case ERROR_CODE_TX_PCH_VALUE:
		mca_log_info("sc96281 tx error PCH_VALUE\n");
		break;
	case ERROR_CODE_TX_EPT_PKT:
		mca_log_info("sc96281 tx error EPT_PKT\n");
		break;
	case ERROR_CODE_TX_ILLEGAL_PKT:
		mca_log_info("sc96281 tx error ILLEGAL_PKT\n");
		break;
	case ERROR_CODE_TX_AC_DET:
		mca_log_info("sc96281 tx error AC_DET\n");
		break;
	case ERROR_CODE_TX_CHG_FULL:
		mca_log_info("sc96281 tx error CHG_FULL\n");
		break;
	case ERROR_CODE_TX_SS_ID:
		mca_log_info("sc96281 tx error SS_ID\n");
		break;
	case ERROR_CODE_TX_AP_CMD:
		mca_log_info("sc96281 tx error AP_CMD\n");
		break;
	default:
		mca_log_info("sc96281 tx error code unknow\n");
		break;
	}

	*err_code = (uint8_t)code;
	return ret;
}

static int sc96281_get_project_vendor(int *project_vendor, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*project_vendor = chip->project_vendor;
	mca_log_info("project_vendor is %d\n", *project_vendor);

	return 0;
}

static int sc96281_get_firmware_version(char *buf, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	scnprintf(buf, 10, "%02x.%02x.%02x", chip->wls_fw_data->fw_boot_id,
		  chip->wls_fw_data->fw_rx_id, chip->wls_fw_data->fw_tx_id);

	mca_log_info("rx firmware version: boot = 0x%x, rx = 0x%x, tx = 0x%x\n",
		     chip->wls_fw_data->fw_boot_id, chip->wls_fw_data->fw_rx_id,
		     chip->wls_fw_data->fw_tx_id);

	return 0;
}

static int sc96281_ops_check_i2c(void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;

	ret = sc96281_check_i2c(chip);

	return ret;
}

static int sc96281_enable_reverse_fod(bool enable, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	return sc96281_tx_fod_enable(chip, enable);
}

static int sc96281_send_tx_q_value(u8 value, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	int ret = 0;
	u8 send_value[4] = { 0x01, 0x28, 0x62, 0 };

	if (!chip->proc_data.power_good_flag)
		return -1;

	send_value[3] = value;

	ret = sc96281_send_transparent_data(send_value, ARRAY_SIZE(send_value),
					    chip);
	mca_log_info("{0x%02x, 0x%02x, 0x%02x, 0x%02x}\n", send_value[0],
		     send_value[1], send_value[2], send_value[3]);
	return ret;
}

static int sc96281_get_fw_version_check(uint8_t *check_result, void *data)
{
	struct sc96281 *chip = data;
	u32 fw_check, fw_ver;
	int ret;
	*check_result = 0;
	ret = read_cust(chip, cust_rx.firmware_check, &fw_check);
	if (ret) return ret;
	ret = sc96281_get_fwver(chip, &fw_ver);
	if (ret) return ret;
	chip->wls_fw_data->fw_boot_id = fw_ver >> 16;
	chip->wls_fw_data->fw_rx_id = fw_ver >> 8;
	chip->wls_fw_data->fw_tx_id = fw_ver;
	if (fw_check == fw_ver && fw_ver && fw_ver != U32_MAX)
		*check_result = BOOT_CHECK_SUCCESS | RX_CHECK_SUCCESS | TX_CHECK_SUCCESS;
	return 0;
}

static int sc96281_check_firmware_state(bool *update, void *data)
{
	u8 result;
	/* No qualified image exists for Myron: never request an NVM update. */
	*update = false;
	return sc96281_get_fw_version_check(&result, data);
}

static int sc96281_download_fw(void *data)
{
	return -EOPNOTSUPP;
}

static int sc96281_set_fw_bin(const char *buf, int count, void *data)
{
	return -EOPNOTSUPP;
}

static int sc96281_download_fw_from_bin(void *data)
{
	return -EOPNOTSUPP;
}

static int sc96281_send_tx_fan_speed(int value, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	ask_pkt_t ask = { 0 };

	if (!chip->proc_data.power_good_flag)
		return -1;

	if (value < 0 || value > 10)
		return -1;

	ask.header = 0x38;
	ask.msg[0] = PRIVATE_CMD_CTRL_PRI_PKT;
	ask.msg[1] = value;
	ask.msg[2] = 0;

	mutex_lock(&chip->data_transfer_lock);

	if (chip->proc_data.tx_speed == value)
		goto unlock;

	ret = sc96281_rx_send_ask_pkt(chip, &ask, false);
	if (ret) {
		mca_log_err("sc96281 set fan speed %d failed\n", value);
	} else {
		chip->proc_data.tx_speed = value;
		mca_log_info("sc96281 set fan speed %d success\n", value);
	}

unlock:
	mutex_unlock(&chip->data_transfer_lock);

	return ret;
}

static int sc96281_get_tx_fan_speed(int *value, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*value = (int)chip->proc_data.tx_speed;
	mca_log_info("tx_fan_speed is %d\n", *value);

	return 0;
}

static int sc96281_set_rx_offset(int rx_offset, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	chip->fake_rx_offset = rx_offset;

	return 0;
}

static int sc96281_get_rx_offset(int *rx_offset, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	*rx_offset = RX_OFFSET_GOOD;
	if (!chip->proc_data.power_good_flag)
		return -1;

	if (chip->fake_rx_offset != RX_OFFSET_GOOD)
		*rx_offset = RX_OFFSET_BAD;

	if (chip->proc_data.ss_voltage > 0 &&
	    chip->proc_data.ss_voltage < RX_OFFSET_THRESHOLD)
		*rx_offset = RX_OFFSET_BAD;

	mca_log_info("rx_offset = %d, ss_voltage = %d", *rx_offset,
		     chip->proc_data.ss_voltage);

	return 0;
}

static int sc96281_set_rx_sleep_mode(int sleep_for_dam, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;
	int ret = 0;

	if (sleep_for_dam) {
		ret = sc96281_rx_set_cust_cmd(chip, CUST_CMD_ULPM);
		if (ret < 0)
			return -1;
	}
	return ret;
}

static int sc96281_rcv_product_test_cmd(uint8_t *rev_data, int *length,
					void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;
	int ret = 0;
	uint8_t i;
	fsk_pkt_t fsk;

	if (!chip->proc_data.power_good_flag)
		return -ENODEV;

	ret = sc96281_rx_recv_fsk_pkt(chip, &fsk);
	if (ret)
		return ret;

	mca_log_info("receive_transparent_data fsk=%X %X %X %X %X %X %X %X\n",
		     fsk.buff[0], fsk.buff[1], fsk.buff[2], fsk.buff[3],
		     fsk.buff[4], fsk.buff[5], fsk.buff[6], fsk.buff[7]);

	if (fsk.header == 0 || fsk.header == 0x33 || fsk.header == 0x55 ||
	    fsk.header == 0xFF)
		*length = 1;
	else if (fsk.header < 0x20)
		*length = 3;
	else if (fsk.header < 0x80)
		*length = 4 + ((fsk.header - 0x20) >> 4);
	else if (fsk.header < 0xe0)
		*length = 10 + ((fsk.header - 0x80) >> 3);
	else
		*length = 22 + ((fsk.header - 0xe0) >> 2);

	mca_log_info("data_length=%d\n", *length);

	for (i = 0; i < *length; i++) {
		rev_data[i] = fsk.buff[i];
		mca_log_info("receive_product_test_cmd i=%d, data[i]=0x%x\n", i,
			     rev_data[i]);
	}

	return ret;
}

static int sc96281_process_factory_cmd(uint8_t cmd, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;
	int ret = 0;
	uint8_t send_data[8];
	uint8_t data_h, data_l;
	int rx_iout, rx_vout;
	uint8_t index = 0;

	switch (cmd) {
	case FACTORY_TEST_CMD_RX_IOUT:
		ret = sc96281_get_iout(&rx_iout, chip);
		if (ret)
			return ret;
		data_h = ((uint32_t)rx_iout & 0x00ff);
		data_l = ((uint32_t)rx_iout & 0xff00) >> 8;
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_3BYTE;
		send_data[index++] = FACTORY_TEST_CMD_RX_IOUT;
		send_data[index++] = data_h;
		send_data[index++] = data_l;
		mca_log_err(
			"sc96281_factory_test --rx_iout--0x%x,0x%x iout=%d\n",
			data_h, data_l, rx_iout);
		break;
	case FACTORY_TEST_CMD_RX_VOUT:
		ret = sc96281_get_vout(&rx_vout, chip);
		if (ret)
			return ret;
		data_h = ((uint32_t)rx_vout & 0x00ff);
		data_l = ((uint32_t)rx_vout & 0xff00) >> 8;
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_3BYTE;
		send_data[index++] = FACTORY_TEST_CMD_RX_VOUT;
		send_data[index++] = data_h;
		send_data[index++] = data_l;
		mca_log_err(
			"sc96281_factory_test --rx_vout--0x%x,0x%x vout=%d\n",
			data_h, data_l, rx_vout);
		break;
	case FACTORY_TEST_CMD_RX_FW_ID:
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_5BYTE;
		send_data[index++] = FACTORY_TEST_CMD_RX_FW_ID;
		send_data[index++] = 0x0;
		send_data[index++] = 0x0;
		send_data[index++] = chip->wls_fw_data->fw_rx_id;
		send_data[index++] = chip->wls_fw_data->fw_tx_id;
		mca_log_err("sc96281_factory_test --fw_version--0x%x 0x%x\n",
			    chip->wls_fw_data->fw_rx_id,
			    chip->wls_fw_data->fw_tx_id);
		break;
	case FACTORY_TEST_CMD_RX_CHIP_ID:
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_3BYTE;
		send_data[index++] = FACTORY_TEST_CMD_RX_CHIP_ID;
		send_data[index++] = 16;
		send_data[index++] = 51;
		mca_log_err("sc96281_factory_test --rx_chip_id--0x%x0x%x\n",
			    chip->wls_fw_data->hw_id_h,
			    chip->wls_fw_data->hw_id_l);
		break;
	case FACTORY_TEST_CMD_ADAPTER_TYPE:
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_2BYTE;
		send_data[index++] = FACTORY_TEST_CMD_ADAPTER_TYPE;
		send_data[index++] = IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) ?
			chip->proc_data.wire_adapter : chip->proc_data.adapter_type;
		mca_log_err("sc96281_factory_test --usb_type--%d\n",
			    chip->proc_data.adapter_type);
		break;
	case FACTORY_TEST_CMD_REVERSE_REQ:
		index = 0;
		send_data[index++] = TX_ACTION_NO_REPLY;
		send_data[index++] = TRANS_DATA_LENGTH_1BYTE;
		send_data[index++] = FACTORY_TEST_CMD_REVERSE_REQ;
		mca_log_err("[ factory reverse test] receive request\n");
		break;
	default:
		return -1;
	}
	ret = sc96281_send_transparent_data(send_data, index, chip);
	return ret;
}

static int sc96281_get_hall_gpio_status(bool *status, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	if (chip->hall_gpio_status)
		*status = true;
	else
		*status = false;

	return 0;
}

static int sc96281_get_phone_case_category(int *category, void *data)
{
    struct sc96281 *chip = (struct sc96281 *)data;

    *category = chip->phone_case_category;
    mca_log_info("get phone_case_category: %d\n", *category);
    return 0;
}

static int sc96281_set_phone_case_category(int category, void *data)
{
    struct sc96281 *chip = (struct sc96281 *)data;

    chip->phone_case_category = category;
    mca_log_info("set phone_case_category: %d\n", category);
    return 0;
}

static int sc96281_enable_vsys_ctrl(bool enable, void *data)
{
	struct sc96281 *chip = (struct sc96281 *)data;

	return sc96281_vsys_ctrl(chip, enable);
}

static int sc96281_get_trx_isense(int *iout, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint16_t cur = 0;

	ret = sc96281_rx_get_iout(chip, &cur);
	if (!ret)
		*iout = (int)cur;
	mca_log_info("trx isense: %d\n", *iout);
	return ret;
}

static int sc96281_get_trx_vrect(int *vrect, void *data)
{
	int ret = 0;
	struct sc96281 *chip = (struct sc96281 *)data;
	uint16_t rect = 0;

	ret = sc96281_rx_get_vrect(chip, &rect);
	if (!ret)
		*vrect = (int)rect;
	mca_log_info("trx vrect: %d\n", *vrect);
	return ret;
}

static int sc96281_switch_bridge(bool full, void *data)
{
	struct sc96281 *sc = data;
	int ret;

	ret = sc96281_rx_set_cust_cmd(sc, full ? 0x200000 : 0x100000);
	mca_log_info("bridge_sw switch to %s, ret %d\n",
		     full ? "FULL_BRIDGE" : "HALF_BRIDGE", ret);
	return ret;
}

static int sc96281_get_brg_rect_mode(u8 *mode, void *data)
{
	struct sc96281 *sc = data;
	u8 val = 0;
	int ret;

	ret = sc96281_read_block(sc, 0x18d, &val, 1);
	if (ret) {
		mca_log_err("bridge_sw get brg_rect_mode fail\n");
		return ret;
	}
	mca_log_err("bridge_sw get brg_rect_mode %d\n", val);
	*mode = val;
	return ret;
}

static int sc96281_get_magnetic_case_flag(bool *flag, void *data)
{
	struct sc96281 *sc = data;

	*flag = sc->magnetic_case_flag;
	return 0;
}

static struct platform_class_wireless_ops sc96281_wls_ops = {
	.wls_enable_reverse_chg = sc96281_enable_reverse_chg,
	.wls_is_present = sc96281_is_present,
	.wls_set_vout = sc96281_set_vout,
	.wls_get_vout = sc96281_get_vout,
	.wls_get_iout = sc96281_get_iout,
	.wls_get_vrect = sc96281_get_vrect,
	.wls_get_temp = sc96281_get_temp,
	.wls_get_tx_adapter = sc96281_get_tx_adapter,
	.wls_get_tx_adapter_by_i2c = sc96281_get_tx_adapter_by_i2c,
	.wls_switch_bridge = sc96281_switch_bridge,
	.wls_get_brg_rect_mode = sc96281_get_brg_rect_mode,
	.wls_get_magnetic_case_flag = sc96281_get_magnetic_case_flag,
	.wls_get_fw_upgrade_fail_info = sc96281_get_fw_upgrade_fail_info,
	.wls_get_rsv_eppmode_fail = sc96281_rx_get_rsv_eppmode_fail,
	.wls_set_enable_mode = sc96281_set_enable_mode,
	.wls_is_car_adapter = sc96281_is_car_adapter,
	.wls_get_rx_rtx_mode = sc96281_get_rx_rtx_mode,
	.wls_set_input_current_limit = sc96281_set_input_current_limit,
	.wls_get_rx_int_flag = sc96281_get_rx_int_flag,
	.wls_get_rx_power_mode = sc96281_get_rx_power_mode,
	.wls_get_auth_value = sc96281_get_auth_value,
	.wls_set_adapter_voltage = sc96281_set_adapter_voltage,
	.wls_get_tx_uuid = sc96281_get_tx_uuid,
	.wls_get_rx_fastcharge_status = sc96281_get_rx_fastcharge_status,
	.wls_receive_transparent_data = sc96281_receive_transparent_data,
	.wls_send_transparent_data = sc96281_send_transparent_data,
	.wls_get_ss_voltage = sc96281_get_ss_voltage,
	.wls_do_renego = sc96281_do_renego,
	.wls_set_parallel_charge = sc96281_set_parallel_charge,
	.wls_get_vout_setted = sc96281_get_vout_setted,
	.wls_get_poweroff_err_code = sc96281_get_poweroff_err_code,
	.wls_get_rx_err_code = sc96281_get_rx_err_code,
	.wls_get_tx_err_code = sc96281_get_tx_err_code,
	.wls_get_project_vendor = sc96281_get_project_vendor,
	.wls_check_i2c_is_ok = sc96281_ops_check_i2c,
	.wls_enable_rev_fod = sc96281_enable_reverse_fod,
	.wls_send_tx_q_value = sc96281_send_tx_q_value,
	.wls_get_fw_version = sc96281_get_firmware_version,
	.wls_get_fw_version_check = sc96281_get_fw_version_check,
	.wls_check_firmware_state = sc96281_check_firmware_state,
	.wls_download_fw = sc96281_download_fw,
	.wls_set_fw_bin = sc96281_set_fw_bin,
	.wls_erase_fw = NULL, //nuvolta_1652_erase_fw_data,
	.wls_download_fw_from_bin = sc96281_download_fw_from_bin,
	.wls_set_confirm_data = NULL, //nuvolta_1652_set_confirm_data,
	.wls_set_fod_params = sc96281_set_fod_params,
	.wls_set_debug_fod_params = sc96281_set_debug_fod_params,
	.wls_set_debug_fod = sc96281_set_debug_fod,
	.wls_get_debug_fod_type = sc96281_get_debug_fod_type,
	.wls_set_tx_fan_speed = sc96281_send_tx_fan_speed,
	.wls_get_tx_fan_speed = sc96281_get_tx_fan_speed,
	.wls_get_rx_offset = sc96281_get_rx_offset,
	.wls_set_rx_offset = sc96281_set_rx_offset,
	.wls_set_rx_sleep_mode = sc96281_set_rx_sleep_mode,
	.wls_receive_test_cmd = sc96281_rcv_product_test_cmd,
	.wls_process_factory_cmd = sc96281_process_factory_cmd,
	.wls_get_hall_gpio_status = sc96281_get_hall_gpio_status,
	.wls_enable_vsys_ctrl = sc96281_enable_vsys_ctrl,
	.wls_get_trx_isense = sc96281_get_trx_isense,
	.wls_get_trx_vrect = sc96281_get_trx_vrect,
    .wls_get_phone_case_category = sc96281_get_phone_case_category,
    .wls_set_phone_case_category = sc96281_set_phone_case_category,
};

//-------------------------irq & work---------------------------
static int_map_t rx_irq_map[] = {
	DECL_INTERRUPT_MAP(WP_IRQ_RX_LDO_ON, RX_INT_LDO_ON),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_FAST_CHARGE_SUCCESS, RX_INT_FAST_CHARGE),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_AUTH, RX_INT_AUTHEN_FINISH),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_RENEG_SUCCESS, RX_INT_RENEGO_DONE),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_RENEG_FAIL, RX_INT_RENEGO_FAIL),
	//DECL_INTERRUPT_MAP(xx, RX_INT_ALARM_SUCCESS),
	//DECL_INTERRUPT_MAP(xx, RX_INT_ALARM_FAIL),
	//DECL_INTERRUPT_MAP(xx, RX_INT_OOB_GOOD),
	//DECL_INTERRUPT_MAP(xx, RX_INT_RPP),
	DECL_INTERRUPT_MAP(WP_IRQ_PKT_RECV, RX_INT_TRANSPARENT_SUCCESS),
	DECL_INTERRUPT_MAP(WP_IRQ_PPP_TIMEOUT, RX_INT_TRANSPARENT_FAIL),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_FACTORY_TEST, RX_INT_FACTORY_TEST),
	DECL_INTERRUPT_MAP(WP_IRQ_OTP, RX_INT_OCP_OTP_ALARM),
	DECL_INTERRUPT_MAP(WP_IRQ_OTP_110, RX_INT_OCP_OTP_ALARM),
	//DECL_INTERRUPT_MAP(xx, RX_INT_FIRST_AUTHEN),
	//DECL_INTERRUPT_MAP(xx, RX_INT_POWER_OFF),
	DECL_INTERRUPT_MAP(WP_IRQ_RX_POWER_ON, RX_INT_POWER_ON),
	DECL_INTERRUPT_MAP(WP_IRQ_ERROR_CODE, RX_INT_ERR_CODE),
};

static int_map_t tx_irq_map[] = {
	DECL_INTERRUPT_MAP(WP_IRQ_TX_PING, RTX_INT_PING),
	DECL_INTERRUPT_MAP(WP_IRQ_TX_DET_RX, RTX_INT_GET_RX),
	DECL_INTERRUPT_MAP(WP_IRQ_TX_CEP_TIMEOUT, RTX_INT_CEP_TIMEOUT),
	DECL_INTERRUPT_MAP(WP_IRQ_TX_EPT, RTX_INT_EPT),
	//DECL_INTERRUPT_MAP(xx, RTX_INT_PROTECTION),
	DECL_INTERRUPT_MAP(WP_IRQ_TX_DET_TX, RTX_INT_GET_TX),
	//DECL_INTERRUPT_MAP(xx, RTX_INT_REVERSE_TEST_READY),
	//DECL_INTERRUPT_MAP(xx, RTX_INT_REVERSE_TEST_DONE),
	DECL_INTERRUPT_MAP(WP_IRQ_TX_FOD, RTX_INT_FOD),
	DECL_INTERRUPT_MAP(WP_IRQ_PKT_RECV, RTX_INT_EPT_PKT),
	DECL_INTERRUPT_MAP(WP_IRQ_ERROR_CODE, RTX_INT_ERR_CODE),
};

static __maybe_unused int sc96281_rx_get_int_flag(uint32_t rxint)
{
	int i = 0;

	for (i = 0; i < ARRAY_SIZE(rx_irq_map); i++) {
		if (rx_irq_map[i].irq_regval & rxint) {
			return rx_irq_map[i].irq_flag;
		}
	}

	return RX_INT_UNKNOWN;
}

static __maybe_unused int sc96281_tx_get_int_flag(uint32_t txint)
{
	int i = 0;

	for (i = 0; i < ARRAY_SIZE(tx_irq_map); i++) {
		if (tx_irq_map[i].irq_regval & txint) {
			return tx_irq_map[i].irq_flag;
		}
	}

	return RTX_INT_UNKNOWN;
}

static enum power_supply_property sc96281_supply_props[] = {
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
};

static int sc96281_supply_get(struct power_supply *psy, enum power_supply_property prop,
			      union power_supply_propval *val)
{
	struct sc96281 *chip = power_supply_get_drvdata(psy);
	u16 sample;
	u32 mode;
	bool present;
	int ma, ret, pg;

	guard(mutex)(&chip->fod_lock);
	pg = gpio_get_value_cansleep(chip->power_good_gpio);
	if (pg < 0)
		return pg;
	present = READ_ONCE(chip->ready) && !chip->tx_requested && pg;
	if (prop == POWER_SUPPLY_PROP_PRESENT) {
		val->intval = present;
		return 0;
	}
	if (!present || chip->usb_blocked || chip->rx_disabled || chip->ldo_off ||
	    !chip->proc_data.power_good_flag || !chip->fod_valid ||
	    gpio_get_value_cansleep(chip->enable_gpio)) {
		if (prop != POWER_SUPPLY_PROP_ONLINE)
			return -ENODATA;
		val->intval = 0;
		return 0;
	}
	switch (prop) {
	case POWER_SUPPLY_PROP_ONLINE:
		ret = read_cust(chip, cust_rx.mode, &mode);
		if (ret)
			return ret;
		if (!(mode & WORK_MODE_RX) || (mode & (WORK_MODE_SLEEP | WORK_MODE_TX))) {
			val->intval = 0;
			return 0;
		}
		ret = sc96281_rx_get_vout(chip, &sample);
		if (!ret)
			val->intval = sample != 0;
		return ret;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		ret = sc96281_rx_get_vout(chip, &sample);
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		ret = sc96281_rx_get_iout(chip, &sample);
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = mca_adsp_glink_read_prop(ADSP_PROP_ID_NEZHA_WLS_INPUT_CURR_LIMIT,
					       &ma, sizeof(ma));
		if (ret)
			return ret;
		if (ma < 0)
			return -ENODATA;
		if (ma > INT_MAX / 1000)
			return -ERANGE;
		val->intval = ma * 1000;
		return 0;
	default:
		return -EINVAL;
	}
	if (!ret)
		val->intval = sample * 1000;
	return ret;
}

static const struct power_supply_desc sc96281_supply_desc = {
	.name = "wireless",
	.type = POWER_SUPPLY_TYPE_WIRELESS,
	.properties = sc96281_supply_props,
	.num_properties = ARRAY_SIZE(sc96281_supply_props),
	.get_property = sc96281_supply_get,
};

static void sc96281_hall_interrupt_work(struct work_struct *work);

static void sc96281_init_detect_work(struct work_struct *work)
{
	struct sc96281 *chip = container_of(work, struct sc96281, init_detect_work.work);
	if (!READ_ONCE(chip->ready)) return;
	sc96281_hall_interrupt_work(&chip->hall_interrupt_work.work);
	queue_delayed_work(chip->workqueue, &chip->pg_detect_work, 0);
	if (!gpio_get_value(chip->irq_gpio))
		queue_delayed_work(chip->workqueue, &chip->interrupt_work, 0);
}

/* A pad can assert PG before its RX register bank is ready. Delay the
 * initial qualification, without publishing power or changing the limits.
 */
static int sc96281_native_rx_ready(struct sc96281 *chip)
{
	u32 mode;
	int ret = read_cust(chip, cust_rx.mode, &mode);

	if (!ret && (mode & WORK_MODE_RX) && !(mode & (WORK_MODE_SLEEP | WORK_MODE_TX))) {
		chip->rx_start_retries = 0;
		return 0;
	}
	if (++chip->rx_start_retries <= 5) {
		mod_delayed_work(chip->workqueue, &chip->pg_detect_work, msecs_to_jiffies(20));
		return -EAGAIN;
	}
	ret = ret ?: -ETIMEDOUT;
	sc96281_fod_failure_locked(chip, ret);
	return ret;
}

static void sc96281_pg_det_work(struct work_struct *work)
{
	struct sc96281 *chip =
		container_of(work, struct sc96281, pg_detect_work.work);
	bool online, changed;
	int flags;

	if (!READ_ONCE(chip->ready))
		return;
	mutex_lock(&chip->fod_lock);
	online = !chip->usb_blocked && !chip->rx_disabled && !chip->tx_requested && !chip->fod_fault &&
		 gpio_get_value_cansleep(chip->power_good_gpio) > 0 &&
		 !gpio_get_value_cansleep(chip->enable_gpio);
	if (!online) {
		chip->rx_start_retries = 0;
		chip->ldo_off = false;
	}
	if (online && chip->psy && !chip->proc_data.power_good_flag &&
	    (sc96281_native_rx_ready(chip) || sc96281_read_auth_locked(chip, &flags)))
		online = false;
	if (online && !chip->fod_valid && sc96281_apply_fod_locked(chip))
		online = false;
	changed = online != chip->proc_data.power_good_flag;
	WRITE_ONCE(chip->proc_data.power_good_flag, online);
	if (!online) {
		chip->fod_valid = false;
		memset(chip->proc_data.uuid, 0, sizeof(chip->proc_data.uuid));
		chip->proc_data.adapter_type = ADAPTER_NONE;
		chip->proc_data.wire_adapter = 0;
		chip->proc_data.vout_setted = 0;
		WRITE_ONCE(chip->proc_data.parallel_charge, false);
		WRITE_ONCE(chip->proc_data.is_car_tx, false);
		WRITE_ONCE(chip->proc_data.fc_flag, 0);
		WRITE_ONCE(chip->proc_data.tx_speed, 0);
		WRITE_ONCE(chip->proc_data.ss_voltage, 0);
	}
	mutex_unlock(&chip->fod_lock);
	if (chip->psy && changed)
		power_supply_changed(chip->psy);
	if (changed)
		mca_event_block_notify(MCA_EVENT_TYPE_CHARGER_CONNECT,
			online ? MCA_EVENT_WIRELESS_CONNECT : MCA_EVENT_WIRELESS_DISCONNECT, NULL);
}

static irqreturn_t sc96281_power_good_handler(int irq, void *dev_id)
{
	struct sc96281 *chip = dev_id;

	mca_log_info("power_good detected\n");

	if (READ_ONCE(chip->ready))
		queue_delayed_work(chip->workqueue, &chip->pg_detect_work, msecs_to_jiffies(0));

	return IRQ_HANDLED;
}

static void sc96281_native_ldo_event(struct sc96281 *chip, u32 irq)
{
	u16 iout;
	bool off;

	if (!(irq & (WP_IRQ_RX_LDO_ON | WP_IRQ_RX_LDO_OFF)))
		return;
	guard(mutex)(&chip->fod_lock);
	off = !!(irq & WP_IRQ_RX_LDO_OFF);
	/* Latched edges have no ordering. Require measured output if both arrived. */
	if (off && (irq & WP_IRQ_RX_LDO_ON))
		off = sc96281_rx_get_iout(chip, &iout) || !iout;
	chip->ldo_off = off;
}

static void sc96281_interrupt_work(struct work_struct *work)
{
	struct sc96281 *chip =
		container_of(work, struct sc96281, interrupt_work.work);
	int ret = 0;
	uint32_t regval;
	int i;

	if (!READ_ONCE(chip->ready)) return;
	mutex_lock(&chip->wireless_chg_int_lock);

	ret = sc96281_get_rx_rtx_mode(&chip->proc_data.int_trx_mode, chip);
	if (ret < 0) {
		mca_log_err("get rtx mode fail\n");
		goto exit;
	}
	mca_log_info("trx_mode = %d\n", chip->proc_data.int_trx_mode);

	if (chip->proc_data.int_trx_mode == RTX_MODE) {
		ret = sc96281_tx_get_int(chip, &regval);
		if (ret < 0) {
			mca_log_err("get tx int flag fail\n");
			goto exit;
		}
		ret = sc96281_tx_clr_int(chip, regval);
		if (ret) goto exit;
		for (i = 0; i < ARRAY_SIZE(tx_irq_map); i++) {
			if (!(tx_irq_map[i].irq_regval & regval)) continue;
			chip->proc_data.int_flag = tx_irq_map[i].irq_flag;
			mca_strategy_func_process(STRATEGY_FUNC_TYPE_REV_WIRELESS,
				MCA_EVENT_WIRELESS_INT_CHANGE, chip->proc_data.int_flag);
		}
	} else {
		ret = sc96281_rx_get_int(chip, &regval);
		if (ret < 0) {
			mca_log_err("get rx int flag fail\n");
			goto exit;
		}
		ret = sc96281_rx_clr_int(chip, regval);
		if (ret) goto exit;
		if (chip->psy)
			sc96281_native_ldo_event(chip, regval);
		if (chip->psy && (regval & WP_IRQ_RX_AUTH)) {
			int flags;

			mutex_lock(&chip->fod_lock);
			if (chip->proc_data.power_good_flag && !chip->fod_fault &&
			    !sc96281_read_auth_locked(chip, &flags) && !chip->fod_valid)
				sc96281_apply_fod_locked(chip);
			mutex_unlock(&chip->fod_lock);
		}
		if (chip->psy && (regval & (WP_IRQ_RX_LDO_ON | WP_IRQ_RX_LDO_OFF | WP_IRQ_RX_AUTH)))
			power_supply_changed(chip->psy);
		for (i = 0; i < ARRAY_SIZE(rx_irq_map); i++) {
			if (!(rx_irq_map[i].irq_regval & regval)) continue;
			chip->proc_data.int_flag = rx_irq_map[i].irq_flag;
			/* The RX strategy queues a bitmask; the TX strategy above
			 * consumes an interrupt index instead.
			 */
			mca_strategy_func_process(STRATEGY_FUNC_TYPE_BASIC_WIRELESS,
				MCA_EVENT_WIRELESS_INT_CHANGE,
				BIT(chip->proc_data.int_flag));
		}
	}
exit:
	chip->proc_data.int_flag = 0;
	mutex_unlock(&chip->wireless_chg_int_lock);
	/* An uncleared level-low IRQ will not generate a second falling edge. */
	if (ret && READ_ONCE(chip->ready) && !gpio_get_value_cansleep(chip->irq_gpio) &&
	    chip->irq_retries < 3) {
		chip->irq_retries++;
		mod_delayed_work(chip->workqueue, &chip->interrupt_work, msecs_to_jiffies(20));
	} else {
		chip->irq_retries = 0;
	}
}

static irqreturn_t sc96281_interrupt_handler(int irq, void *dev_id)
{
	struct sc96281 *chip = dev_id;
	if (READ_ONCE(chip->ready))
		queue_delayed_work(chip->workqueue, &chip->interrupt_work, msecs_to_jiffies(0));
	return IRQ_HANDLED;
}

static void sc96281_hall_interrupt_work(struct work_struct *work)
{
	struct sc96281 *chip = container_of(work, struct sc96281, hall_interrupt_work.work);
	char event[MCA_EVENT_NOTIFY_SIZE];
	struct mca_event_notify_data event_data;
	bool attached;
	int s = gpio_get_value(chip->hall_int_gpio);
	int n = gpio_get_value(chip->hall_n_gpio);
	if (!READ_ONCE(chip->ready)) return;
	/* Cache both poles as a single selection before programming FOD. */
	mutex_lock(&chip->fod_lock);
	WRITE_ONCE(chip->fod_case, sc96281_fod_case(n, s));
	attached = !s || !n;
	chip->hall_gpio_status = !attached;
	WRITE_ONCE(chip->magnetic_case_flag, attached);
	mca_log_info("Hall s=%d n=%d magnetic=%d\n", s, n, attached);
	if (chip->proc_data.power_good_flag && sc96281_apply_fod_locked(chip)) {
		mutex_unlock(&chip->fod_lock);
		mod_delayed_work(chip->workqueue, &chip->pg_detect_work, 0);
		return;
	}
	mutex_unlock(&chip->fod_lock);
	mca_strategy_func_process(STRATEGY_FUNC_TYPE_BASIC_WIRELESS,
		MCA_EVENT_WIRELESS_MAGNETIC_CASE_INT, attached);
	event_data.event_len = scnprintf(event, sizeof(event), "POWER_SUPPLY_WLS_HALL=%d", attached);
	event_data.event = event;
	mca_event_report_uevent(&event_data);
}

static irqreturn_t sc96281_hall_interrupt_handler(int irq, void *dev_id)
{
	struct sc96281 *chip = dev_id;

	mca_log_info("hall_int detected\n");

	if (READ_ONCE(chip->ready))
		queue_delayed_work(chip->workqueue, &chip->hall_interrupt_work, msecs_to_jiffies(0));

	return IRQ_HANDLED;
}

#include "inc/sc96281_myron_dt.h"

static void sc96281_sleep_rx(void *data)
{
	struct sc96281 *chip = data;
	int ret = sc96281_drive_rx(chip, false);

	if (ret)
		dev_err(chip->dev, "failed to sleep receiver on release: %d\n", ret);
}

static int sc96281_parse_dt(struct sc96281 *chip)
{
	struct device_node *node = chip->dev->of_node;
	struct device_node *fod;
	int ret;
	if (!node) return -EINVAL;
	ret = of_property_read_u32(node, "project_vendor", &chip->project_vendor);
	if (ret || chip->project_vendor != WLS_CHIP_VENDOR_SC96281) return -EINVAL;
	ret = of_property_read_u32(node, "rx_role", &chip->rx_role);
	if (ret || chip->rx_role != WIRELESS_ROLE_MASTER) return -EINVAL;
	ret = of_property_read_u32(node, "support-hall", &chip->support_hall);
	if (ret || chip->support_hall != 1) return -EINVAL;
	if (of_property_present(node, "mca,fod-data"))
		fod = of_parse_phandle(node, "mca,fod-data", 0);
	else
		fod = of_find_node_by_name(NULL, "mca_sc96281_fod_data");
	if (!fod)
		return -ENODEV;
	if (!of_device_is_compatible(fod, "mca_sc96281_fod_data")) {
		of_node_put(fod);
		return -EINVAL;
	}
	ret = sc96281_myron_parse_table(fod, "fod_params", chip->fod_params,
			ARRAY_SIZE(chip->fod_params));
	if (ret > 0) {
		chip->fod_params_size = ret;
		ret = sc96281_myron_parse_table(fod, "fod_params_default",
				&chip->fod_params_default, 1);
	}
	if (ret > 0)
		ret = sc96281_myron_parse_table(fod, "fod_params_2_1",
				chip->fod_params_2_1, ARRAY_SIZE(chip->fod_params_2_1));
	if (ret > 0)
		chip->fod_params_2_1_size = ret;
	of_node_put(fod);
	if (ret < 0) return ret;
	chip->sc96281_pinctrl = devm_pinctrl_get_select_default(chip->dev);
	if (IS_ERR(chip->sc96281_pinctrl)) return PTR_ERR(chip->sc96281_pinctrl);
	chip->enable_gpio = of_get_named_gpio(node, "sleep-rx-gpio", 0);
	if (chip->enable_gpio < 0) return chip->enable_gpio;
	ret = devm_gpio_request_one(chip->dev, chip->enable_gpio,
			chip->usb_blocked ? GPIOF_OUT_INIT_HIGH : GPIOF_OUT_INIT_LOW, "sc96281-enable");
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(chip->dev, sc96281_sleep_rx, chip);
	if (ret)
		return ret;
	chip->irq_gpio = of_get_named_gpio(node, "rx-int", 0);
	chip->power_good_gpio = of_get_named_gpio(node, "pwr-det-int", 0);
	chip->hall_int_gpio = of_get_named_gpio(node, "hall-s-int", 0);
	chip->hall_n_gpio = of_get_named_gpio(node, "hall-n-int", 0);
	if (chip->irq_gpio < 0) return chip->irq_gpio;
	if (chip->power_good_gpio < 0) return chip->power_good_gpio;
	if (chip->hall_int_gpio < 0) return chip->hall_int_gpio;
	if (chip->hall_n_gpio < 0) return chip->hall_n_gpio;
	ret = devm_gpio_request_one(chip->dev, chip->irq_gpio, GPIOF_IN, "sc96281-irq");
	if (ret) return ret;
	ret = devm_gpio_request_one(chip->dev, chip->power_good_gpio, GPIOF_IN, "sc96281-pg");
	if (ret) return ret;
	ret = devm_gpio_request_one(chip->dev, chip->hall_int_gpio, GPIOF_IN, "sc96281-hall-s");
	if (ret) return ret;
	return devm_gpio_request_one(chip->dev, chip->hall_n_gpio, GPIOF_IN, "sc96281-hall-n");
}

/* Actions unwind in reverse order: stop IRQs before draining their work. */
static void sc96281_cancel_works(void *data)
{
	struct sc96281 *chip = data;

	cancel_delayed_work_sync(&chip->usb_work);
	cancel_delayed_work_sync(&chip->hall_interrupt_work);
	cancel_delayed_work_sync(&chip->init_detect_work);
	cancel_delayed_work_sync(&chip->pg_detect_work);
	cancel_delayed_work_sync(&chip->interrupt_work);
	destroy_workqueue(chip->workqueue);
}

static void sc96281_destroy_mutexes(void *data)
{
	struct sc96281 *chip = data;

	mutex_destroy(&chip->i2c_rw_lock);
	mutex_destroy(&chip->data_transfer_lock);
	mutex_destroy(&chip->wireless_chg_int_lock);
	mutex_destroy(&chip->fod_lock);
	mutex_destroy(&chip->stop_lock);
}

static void sc96281_disable_wakeup(void *data)
{
	device_init_wakeup(data, false);
}

static void sc96281_disable_irq_wake(void *data)
{
	int *irq = data;

	disable_irq_wake(*irq);
}

static void sc96281_unregister_reboot_notifier(void *data)
{
	struct sc96281 *chip = data;

	unregister_reboot_notifier(&chip->shutdown_notifier);
}

static int sc96281_request_irq(struct sc96281 *chip, int gpio, int *irq,
			      irq_handler_t handler, unsigned long flags,
			      const char *name)
{
	int ret;

	if (!gpio_is_valid(gpio))
		return gpio < 0 ? gpio : -EINVAL;
	ret = gpio_to_irq(gpio);
	if (ret <= 0)
		return ret ? ret : -EINVAL;
	*irq = ret;

	ret = devm_request_threaded_irq(chip->dev, *irq, NULL, handler,
					flags | IRQF_ONESHOT, name, chip);
	if (ret)
		return ret;

	ret = enable_irq_wake(*irq);
	if (ret)
		return ret;

	return devm_add_action_or_reset(chip->dev, sc96281_disable_irq_wake,
					irq);
}

static int sc96281_irq_init(struct sc96281 *chip)
{
	int ret;
	ret = sc96281_request_irq(chip, chip->irq_gpio, &chip->irq,
		sc96281_interrupt_handler, IRQF_TRIGGER_FALLING, "sc96281_chg_stat_irq");
	if (ret) return ret;
	ret = sc96281_request_irq(chip, chip->power_good_gpio, &chip->power_good_irq,
		sc96281_power_good_handler, IRQF_TRIGGER_FALLING | IRQF_TRIGGER_RISING,
		"sc96281_power_good_irq");
	if (ret) return ret;
	ret = sc96281_request_irq(chip, chip->hall_int_gpio, &chip->hall_int_irq,
		sc96281_hall_interrupt_handler, IRQF_TRIGGER_FALLING | IRQF_TRIGGER_RISING,
		"sc96281_hall_s_int_irq");
	if (ret) return ret;
	return sc96281_request_irq(chip, chip->hall_n_gpio, &chip->hall_n_irq,
		sc96281_hall_interrupt_handler, IRQF_TRIGGER_FALLING | IRQF_TRIGGER_RISING,
		"sc96281_hall_n_int_irq");
}

static void sc96281_stop(void *data)
{
	struct sc96281 *chip = data;
	int ret;

	guard(mutex)(&chip->stop_lock);
	if (READ_ONCE(chip->ready)) {
		WRITE_ONCE(chip->ready, false);
		platform_class_wireless_unregister_ops(chip->rx_role, chip, &sc96281_wls_ops);
		disable_delayed_work_sync(&chip->usb_work);
		disable_delayed_work_sync(&chip->init_detect_work);
		disable_delayed_work_sync(&chip->hall_interrupt_work);
		disable_delayed_work_sync(&chip->pg_detect_work);
		disable_delayed_work_sync(&chip->interrupt_work);
	}
	mutex_lock(&chip->fod_lock);
	if (chip->tx_requested) {
		ret = sc96281_tx_enable(chip, false);
		if (ret)
			dev_err(chip->dev, "TX stop failed: %d\n", ret);
		else
			chip->tx_requested = false;
	}
	ret = sc96281_drive_rx(chip, false);
	if (ret)
		dev_err(chip->dev, "RX sleep failed: %d\n", ret);
	chip->fod_valid = false;
	if (chip->proc_data.power_good_flag) {
		WRITE_ONCE(chip->proc_data.power_good_flag, false);
		mutex_unlock(&chip->fod_lock);
		if (chip->psy)
			power_supply_changed(chip->psy);
		mca_event_block_notify(MCA_EVENT_TYPE_CHARGER_CONNECT, MCA_EVENT_WIRELESS_DISCONNECT, NULL);
	} else {
		mutex_unlock(&chip->fod_lock);
	}
}

static int sc96281_shutdown_cb(struct notifier_block *nb, unsigned long code, void *unused)
{
	if (code == SYS_POWER_OFF || code == SYS_RESTART || code == SYS_HALT)
		sc96281_stop(container_of(nb, struct sc96281, shutdown_notifier));
	return NOTIFY_DONE;
}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 9))
static int sc96281_charger_probe(struct i2c_client *client)
#else
static int sc96281_charger_probe(struct i2c_client *client,
				 const struct i2c_device_id *id)
#endif
{
	int ret = 0;
	struct sc96281 *chip;

	mca_log_info("sc96281 %s probe start!\n", SC96281_DRV_VERSION);

	chip = devm_kzalloc(&client->dev, sizeof(struct sc96281), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->wls_fw_data = devm_kzalloc(
		&client->dev, sizeof(*chip->wls_fw_data), GFP_KERNEL);
	if (!chip->wls_fw_data)
		return -ENOMEM;

	chip->regmap = devm_regmap_init_i2c(client, &sc96281_regmap_config);
	if (IS_ERR(chip->regmap)) {
		mca_log_err("failed to allocate register map\n");
		return PTR_ERR(chip->regmap);
	}

	chip->client = client;
	chip->dev = &client->dev;

	ret = device_init_wakeup(&client->dev, true);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(chip->dev, sc96281_disable_wakeup,
					chip->dev);
	if (ret)
		return ret;
	i2c_set_clientdata(client, chip);

	mutex_init(&chip->i2c_rw_lock);
	mutex_init(&chip->data_transfer_lock);
	mutex_init(&chip->fod_lock);
	mutex_init(&chip->stop_lock);
	mutex_init(&chip->wireless_chg_int_lock);
	ret = devm_add_action_or_reset(chip->dev, sc96281_destroy_mutexes,
					chip);
	if (ret)
		return ret;

	//sc96281_create_device_node(&(client->dev));

	chip->usb_blocked = IS_ENABLED(CONFIG_TARGET_PRODUCT_NEZHA) && !nezha_has_business_charger();
	ret = sc96281_parse_dt(chip);
	if (ret)
		return ret;

	INIT_DELAYED_WORK(&chip->usb_work, sc96281_usb_work);
	INIT_DELAYED_WORK(&chip->interrupt_work, sc96281_interrupt_work);
	INIT_DELAYED_WORK(&chip->pg_detect_work, sc96281_pg_det_work);
	INIT_DELAYED_WORK(&chip->init_detect_work, sc96281_init_detect_work);
	INIT_DELAYED_WORK(&chip->hall_interrupt_work,
			  sc96281_hall_interrupt_work);

	chip->workqueue = alloc_ordered_workqueue("sc96281-%s", 0, dev_name(chip->dev));
	if (!chip->workqueue)
		return -ENOMEM;
	/* IRQ resources unwind before the ordered device workqueue. */
	ret = devm_add_action_or_reset(chip->dev, sc96281_cancel_works, chip);
	if (ret)
		return ret;

	/* Work objects must exist before the first interrupt can schedule them. */
	ret = sc96281_irq_init(chip);
	if (ret)
		return ret;

	if (chip->usb_blocked) {
		static char *consumers[] = { "battery" };
		struct power_supply_config cfg = {
			.drv_data = chip,
			.of_node = chip->dev->of_node,
			.supplied_to = consumers,
			.num_supplicants = ARRAY_SIZE(consumers),
		};

		chip->psy = devm_nezha_register_source(chip->dev, &sc96281_supply_desc, &cfg);
		if (IS_ERR(chip->psy))
			return dev_err_probe(chip->dev, PTR_ERR(chip->psy), "register wireless supply\n");
		chip->usb_nb.notifier_call = sc96281_usb_changed;
		ret = power_supply_reg_notifier(&chip->usb_nb);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(chip->dev, sc96281_unregister_usb, chip);
		if (ret)
			return ret;
	}
	WRITE_ONCE(chip->fod_case, sc96281_fod_case(
		gpio_get_value(chip->hall_n_gpio), gpio_get_value(chip->hall_int_gpio)));
	WRITE_ONCE(chip->magnetic_case_flag, !!chip->fod_case);
	chip->hall_gpio_status = !chip->magnetic_case_flag;
	ret = platform_class_wireless_register_ops(chip->rx_role, chip, &sc96281_wls_ops);
	if (ret)
		return ret;
	WRITE_ONCE(chip->ready, true);
	ret = devm_add_action_or_reset(chip->dev, sc96281_stop, chip);
	if (ret)
		return ret;
	chip->shutdown_notifier.notifier_call = sc96281_shutdown_cb;
	chip->shutdown_notifier.priority = 255;
	ret = register_reboot_notifier(&chip->shutdown_notifier);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(chip->dev,
					sc96281_unregister_reboot_notifier, chip);
	if (ret)
		return ret;

	if (chip->psy)
		queue_delayed_work(chip->workqueue, &chip->usb_work, 0);
	queue_delayed_work(chip->workqueue, &chip->init_detect_work, 0);

	mca_log_err("sc96281 probe success!\n");
	return ret;

}

static void sc96281_charger_remove(struct i2c_client *client)
{
	sc96281_stop(i2c_get_clientdata(client));
}

static void sc96281_charger_shutdown(struct i2c_client *client)
{
	sc96281_stop(i2c_get_clientdata(client));
}

static struct of_device_id sc96281_charger_match_table[] = {
	{
		.compatible = "sc,sc96281-wireless-charger",
		.data = NULL,
	},
	{},
};
MODULE_DEVICE_TABLE(of, sc96281_charger_match_table);

static const struct i2c_device_id sc96281_id[] = {
	{ "sc96281", 0 },
	{},
};

static struct i2c_driver sc96281_wireless_charger_driver = {
    .driver     = {
        .name   = "sc-wireless-charger",
        .owner  = THIS_MODULE,
        .of_match_table = of_match_ptr(sc96281_charger_match_table),
        .suppress_bind_attrs = true,
    },
    .probe      = sc96281_charger_probe,
    .remove     = sc96281_charger_remove,
    .shutdown   = sc96281_charger_shutdown,
    .id_table	= sc96281_id,
};

module_i2c_driver(sc96281_wireless_charger_driver);

MODULE_DESCRIPTION("SC SC96281 Wireless Charge Driver");
MODULE_AUTHOR("tianye9@xiaomi.com");
MODULE_LICENSE("GPL v2");

