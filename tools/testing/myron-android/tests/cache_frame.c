// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define FIELD_PREP(mask, x) (((x) << __builtin_ctz(mask)) & (mask))
#define FIELD_FIT(mask, x) ((x) <= ((mask) >> __builtin_ctz(mask)))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define IS_ERR_OR_NULL(p) (!(p) || IS_ERR(p))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define LLCC_VERSION_5_0_0_0 0x05000000
#define LLCC_VERSION_6_0_0_0 0x06000000
#define LLCC_STAL_NOTIFY BIT(0)
#define LLCC_STAL_INVALIDATE BIT(12)
#define LLCC_STAL_DISTANCE 0x70U
#define LLCC_STAL_CONFIG(sid) (0x10 + 4096 * (sid))
#define LLCC_STAL_TRIGGER(sid) (0x0c + 4096 * (sid))

struct llcc_slice_desc { u32 slice_id; };
struct llcc_staling_mode_params {
	enum { LLCC_STALING_MODE_CAPACITY, LLCC_STALING_MODE_NOTIFY } staling_mode;
	struct {
		unsigned char staling_distance;
		enum { LLCC_NOTIFY_STALING_WRITEBACK, LLCC_NOTIFY_STALING_NO_WRITEBACK } op;
	} notify_params;
};
static struct {
	void *bcast_regmap;
	u32 max_slices, version;
} data = { .max_slices = 63, .version = LLCC_VERSION_6_0_0_0 }, *drv_data = &data;
static u32 written_reg, written_mask, written_val, read_reg;
static int write_error, read_error;

static int regmap_update_bits(void *map, u32 reg, u32 mask, u32 val)
{
	written_reg = reg;
	written_mask = mask;
	written_val = val;
	return write_error;
}
#define regmap_write_bits regmap_update_bits

static int regmap_read(void *map, u32 reg, u32 *val)
{
	read_reg = reg;
	*val = 0;
	return read_error;
}

/* DRIVER FUNCTIONS */

int main(void)
{
	struct llcc_slice_desc desc = { .slice_id = 35 };
	struct llcc_staling_mode_params p = { .staling_mode = LLCC_STALING_MODE_NOTIFY,
		.notify_params = { .staling_distance = 7, .op = LLCC_NOTIFY_STALING_NO_WRITEBACK } };

	assert(!llcc_configure_staling_mode(&desc, &p));
	assert(written_reg == 0x23010 && written_mask == 0x1071 && written_val == 0x1071);
	p.notify_params.op = LLCC_NOTIFY_STALING_WRITEBACK;
	assert(!llcc_configure_staling_mode(&desc, &p) && written_val == 0x71);
	p.notify_params.staling_distance = 8;
	assert(llcc_configure_staling_mode(&desc, &p) == -ERANGE);
	p.staling_mode = LLCC_STALING_MODE_CAPACITY;
	assert(!llcc_configure_staling_mode(&desc, &p) && !written_val && written_mask == 0x1001);
	p.staling_mode = 77;
	assert(llcc_configure_staling_mode(&desc, &p) == -EINVAL);
	assert(!llcc_notif_staling_inc_counter(&desc));
	assert(written_reg == 0x2300c && read_reg == written_reg && written_mask == 1 && written_val == 1);
	read_error = -EIO;
	assert(llcc_notif_staling_inc_counter(&desc) == -EIO);
	read_reg = 0;
	write_error = -EBUSY;
	assert(llcc_notif_staling_inc_counter(&desc) == -EBUSY && !read_reg);
	desc.slice_id = 64;
	assert(llcc_notif_staling_inc_counter(&desc) == -EINVAL);
	desc.slice_id = 0;
	data.version = 0x04010000;
	assert(llcc_configure_staling_mode(&desc, &p) == -EOPNOTSUPP);
	assert(llcc_notif_staling_inc_counter(&desc) == -EOPNOTSUPP);
	puts("PASS camera cache frame register votes, bounds, unsupported version and I/O failures");
}
