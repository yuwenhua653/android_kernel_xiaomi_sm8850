/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(n) (1U << (n))
#define PLL_RESET_N BIT(2)
#define PLL_UPDATE BIT(22)
#define ALPHA_PLL_ACK_LATCH BIT(29)
#define LUCID_5LPE_PLL_LATCH_INPUT BIT(14)
#define LUCID_5LPE_ALPHA_PLL_ACK_LATCH BIT(13)
#define LUCID_EVO_PLL_L_VAL_MASK 0xffffU
#define PLL_MODE(p) 0
#define PLL_L_VAL(p) 1
#define PLL_ALPHA_VAL(p) 2
#define pr_err(...) ((void)0)
struct clk_hw { int enabled; };
struct regmap { u32 regs[3]; };
struct clk_alpha_pll { struct { struct regmap *regmap; } clkr; };
static struct regmap map;
static struct clk_alpha_pll pll = { .clkr.regmap = &map };
static int calls, fail_call, margin_error, lock_error, latch_writes, delays, lock_waits;
static bool ack;
static struct clk_alpha_pll *to_clk_alpha_pll(struct clk_hw *hw) { return &pll; }
static unsigned pll_alpha_width(struct clk_alpha_pll *p) { return 16; }
static unsigned long alpha_pll_round_rate(unsigned long rate, unsigned long prate,
 u32 *l, u64 *a, u32 bits) { *l=31; *a=0x4000; return rate; }
static int alpha_pll_check_rate_margin(struct clk_hw *hw, unsigned long a, unsigned long b)
{ return margin_error; }
static int regmap_update_bits(struct regmap *m, unsigned reg, u32 mask, u32 value)
{
 if (++calls == fail_call) return -EIO;
 m->regs[reg] = (m->regs[reg] & ~mask) | (value & mask);
 if (reg == PLL_MODE(&pll)) {
  latch_writes++;
  if (value && ack) m->regs[reg] |= mask == PLL_UPDATE ? ALPHA_PLL_ACK_LATCH : LUCID_5LPE_ALPHA_PLL_ACK_LATCH;
 }
 return 0;
}
static int regmap_write(struct regmap *m, unsigned reg, u32 value)
{ if (++calls == fail_call) return -EIO; m->regs[reg]=value; return 0; }
static int regmap_read(struct regmap *m, unsigned reg, u32 *value)
{ if (++calls == fail_call) return -EIO; *value=m->regs[reg]; return 0; }
static int clk_hw_is_enabled(struct clk_hw *hw) { return hw->enabled; }
static int wait_for_pll_enable_lock(struct clk_alpha_pll *p) { lock_waits++; return lock_error; }
static void udelay(unsigned us) { delays += us; }
/* DRIVER FUNCTIONS */
static void reset(u32 mode)
{
 memset(&map,0,sizeof(map));map.regs[0]=mode;map.regs[1]=0x440000;
 calls=fail_call=margin_error=lock_error=latch_writes=delays=lock_waits=0;ack=false;
}
int main(void)
{
 struct clk_hw hw={0};
 reset(0);
 assert(!alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000));
 assert(map.regs[1]==0x44001f && map.regs[2]==0x4000 && !latch_writes && delays==100);
 reset(PLL_RESET_N);ack=true;
 assert(!alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000));
 assert(latch_writes==2 && !(map.regs[0]&LUCID_5LPE_PLL_LATCH_INPUT) && delays==101);
 reset(PLL_RESET_N);
 assert(alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000)==-EINVAL && latch_writes==1);
 reset(PLL_RESET_N);ack=true;hw.enabled=1;lock_error=-ETIMEDOUT;
 assert(alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000)==-ETIMEDOUT && lock_waits==1);
 hw.enabled=0;
 for (int failed=1;failed<=6;failed++) {
  reset(PLL_RESET_N);ack=true;fail_call=failed;
  assert(alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000)==-EIO && calls==failed);
 }
 reset(0);margin_error=-ERANGE;
 assert(alpha_pll_lucid_5lpe_set_rate(&hw,600000000,19200000)==-ERANGE && !calls);
 /* Trion still uses its existing unconditional latch operation. */
 reset(0);ack=true;
 assert(!alpha_pll_trion_set_rate(&hw,600000000,19200000) && latch_writes==2);
 reset(0);
 assert(alpha_pll_trion_set_rate(&hw,600000000,19200000)==-EINVAL && latch_writes==1);
 puts("PASS Lucid RESET skips impossible ACK; RUN/STANDBY ACK and lock errors preserved; MMIO errors, calibration bits, Trion unchanged");
}
