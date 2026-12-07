/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#define EPROBE_DEFER 517
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define READ_ONCE(x) (x)

struct mutex {
	int held;
};
static void mutex_lock(struct mutex *lock)
{
	assert(!lock->held++);
}
static void mutex_unlock(struct mutex *lock)
{
	assert(--lock->held == 0);
}
struct lpi_gpio_state;
struct device {
	struct lpi_gpio_state *state;
	int refs;
};
struct lpi_gpio_pad {
	u32 offset, gpio_offset, slew_offset;
	bool output_enabled, value;
	char *base, *gpio_base, *slew_base, *lpi_slew_reg;
	unsigned int pullup, strength, function;
};
struct lpi_gpio_state {
	struct device *dev;
	struct mutex core_hw_vote_lock, slew_access_lock;
	bool core_hw_vote_status;
};
struct pinctrl_pin_desc {
	struct lpi_gpio_pad *drv_data;
};
struct pinctrl_desc {
	unsigned int npins;
	struct pinctrl_pin_desc *pins;
};
struct pinctrl_dev {
	struct pinctrl_desc *desc;
	struct lpi_gpio_state *data;
};

static struct device *lpi_dev;
static bool lpi_dev_up;
static int resume_error, fail_after;
static unsigned int reads, writes;
static const char *const lpi_gpio_functions[] = {
	"gpio", "func1", "func2", "func3", "func4", "func5"
};
static struct lpi_gpio_state *dev_get_drvdata(struct device *dev)
{
	return dev->state;
}
static struct lpi_gpio_state *pinctrl_dev_get_drvdata(struct pinctrl_dev *p)
{
	return p->data;
}
static int pm_runtime_resume_and_get(struct device *dev)
{
	if (resume_error && !fail_after--)
		return resume_error;
	dev->refs++;
	return 0;
}
static void pm_runtime_mark_last_busy(struct device *dev)
{
	assert(dev->refs > 0);
}
static void pm_runtime_put_autosuspend(struct device *dev)
{
	assert(dev->refs-- > 0);
}
static u32 ioread32(char *addr)
{
	u32 value;
	reads++;
	memcpy(&value, addr, sizeof(value));
	return value;
}
static void iowrite32(u32 value, char *addr)
{
	writes++;
	memcpy(addr, &value, sizeof(value));
}

enum {
	PIN_CONFIG_BIAS_DISABLE,
	PIN_CONFIG_BIAS_PULL_DOWN,
	PIN_CONFIG_BIAS_BUS_HOLD,
	PIN_CONFIG_BIAS_PULL_UP,
	PIN_CONFIG_INPUT_ENABLE,
	PIN_CONFIG_LEVEL,
	PIN_CONFIG_DRIVE_STRENGTH,
	PIN_CONFIG_SLEW_RATE,
};
static unsigned int pinconf_to_config_param(unsigned long config)
{
	return config & 0xff;
}
static unsigned int pinconf_to_config_argument(unsigned long config)
{
	return config >> 8;
}
#define CONFIG(p, a) ((p) | ((unsigned long)(a) << 8))

/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

int main(void)
{
	u32 gpio[] = { 0xa000003cU, 0 }, slew = 0xc0000000U, val;
	struct device dev = { 0 };
	struct lpi_gpio_state state = { .dev = &dev };
	struct lpi_gpio_pad pad = {
		.base = (char *)gpio, .gpio_base = (char *)gpio,
		.lpi_slew_reg = (char *)&slew, .slew_offset = 30,
	};
	struct pinctrl_pin_desc desc = { .drv_data = &pad };
	struct pinctrl_desc pins = { .npins = 1, .pins = &desc };
	struct pinctrl_dev ctrl = { .desc = &pins, .data = &state };
	unsigned long configs[] = {
		CONFIG(PIN_CONFIG_SLEW_RATE, 1),
		CONFIG(PIN_CONFIG_BIAS_PULL_UP, 1),
		CONFIG(PIN_CONFIG_DRIVE_STRENGTH, 8),
	};

	dev.state = &state;
	assert(lpi_gpio_read(&pad, 0, &val) == -EPROBE_DEFER);
	lpi_dev = &dev;
	assert(lpi_gpio_write(&pad, 0, 8) == -ENOTCONN);
	lpi_dev_up = true;
	assert(lpi_gpio_set_mux(&ctrl, 1, 0) == -ENOTCONN);
	assert(!reads && !writes && !dev.refs);
	state.core_hw_vote_status = true;
	resume_error = -EIO;
	fail_after = 0;
	assert(lpi_gpio_set_mux(&ctrl, 1, 0) == -EIO);
	assert(!reads && !writes && !dev.refs && !pad.function);
	fail_after = 1;
	assert(lpi_gpio_set_mux(&ctrl, 1, 0) == -EIO);
	assert(!writes && !dev.refs && !pad.function);
	resume_error = 0;
	assert(lpi_gpio_set_mux(&ctrl, 6, 0) == -EINVAL);
	assert(lpi_gpio_set_mux(&ctrl, 1, 1) == -EINVAL);
	assert(!lpi_gpio_set_mux(&ctrl, 1, 0));
	assert(pad.function == 1 && gpio[0] == 0xa0000004U);
	assert(!lpi_config_set(&ctrl, 0, configs, ARRAY_SIZE(configs)));
	assert(slew == 0x40000000U);
	assert(pad.base == (char *)gpio && pad.offset == 0);
	assert(pad.function == 1 && pad.pullup == LPI_GPIO_PULL_UP);
	assert(pad.strength == 8);
	assert((gpio[0] & LPI_GPIO_REG_FUNCTION_MASK) == 4);
	assert((gpio[0] & LPI_GPIO_REG_OUT_STRENGTH_MASK) ==
	       3U << LPI_GPIO_REG_OUT_STRENGTH_SHIFT);
	assert(!dev.refs && !state.slew_access_lock.held &&
	       !state.core_hw_vote_lock.held);
	puts("PASS LPASS pinctrl rejects unavailable clocks and failed PM/MMIO sequences; preserves mux and unsigned slew register");
	return 0;
}
