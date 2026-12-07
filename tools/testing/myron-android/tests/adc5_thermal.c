/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef int64_t s64;
#define BIT(n) (1U << (n))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define R_PU_100K 100000
#define div64_s64(a, b) ((s64)(a) / (s64)(b))
struct vadc_map_pt { s32 x, y; };
struct u32_fract;
struct adc5_data { u32 full_scale_code_raw; };
struct adc_tm_config {
	int high_thr_temp, low_thr_temp;
	s64 high_thr_voltage, low_thr_voltage;
};
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

static void verify_ratio(u32 full)
{
	struct adc5_data data = { .full_scale_code_raw = full };
	struct adc_tm_config thresholds = {
		.low_thr_temp = 0, .high_thr_temp = 125000,
	};
	int t, previous, ret;
	u32 code;

	/* Preserve the Qualcomm table rather than introducing new calibration.
	 * Its 100k point is 25600 with the original OEM convention. */
	assert(!qcom_vadc7_scale_hw_calib_therm(NULL, &data, full / 2, &t));
	assert(abs(t - 25600) < 50);
	t = 123;
	assert(qcom_vadc7_scale_hw_calib_therm(NULL, &data, 0, &t) < 0);
	assert(qcom_vadc7_scale_hw_calib_therm(NULL, &data, full, &t) < 0);
	assert(qcom_vadc7_scale_hw_calib_therm(NULL, &data, full - 1, &t) < 0);
	assert(t == 123);
	previous = 200000;
	for (code = full / 10; code < full * 9 / 10; code += 17) {
		ret = qcom_vadc7_scale_hw_calib_therm(NULL, &data, code, &t);
		assert(!ret && t <= previous);
		previous = t;
	}
	assert(!adc_tm_scale_therm_voltage_100k_gen3(&thresholds, &data));
	assert(thresholds.low_thr_voltage < thresholds.high_thr_voltage);
	assert(!qcom_vadc7_scale_hw_calib_therm(NULL, &data,
					thresholds.low_thr_voltage, &t));
	assert(t >= thresholds.high_thr_temp);
	assert(!qcom_vadc7_scale_hw_calib_therm(NULL, &data,
					thresholds.high_thr_voltage, &t));
	assert(t <= thresholds.low_thr_temp);
}

int main(void)
{
	assert(adc5_immediate_status(0, BIT(0), 0) == 1);
	assert(adc5_immediate_status(0, BIT(1), 0) == 0);
	assert(adc5_immediate_status(1, BIT(0), 0) == 0);
	assert(adc5_immediate_status(0, BIT(0), BIT(0)) == -EIO);
	assert(adc5_immediate_status(0, 0, BIT(0)) == -EIO);
	verify_ratio(0x4000);
	verify_ratio(0xffff);
	puts("PASS ADC5 Gen3/Gen4 OEM ratios, saturation errors, trip round-trip and SDAM completion isolation");
	return 0;
}
