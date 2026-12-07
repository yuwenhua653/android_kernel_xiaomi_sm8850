// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define AUDIO_EXT_CLK_PMI 0
typedef uint8_t u8;
struct pinctrl_state { int ignored; };
struct pinctrl { int ignored; };
struct msm_cdc_pinctrl_info { struct pinctrl *pinctrl; bool state; };
#define IS_ERR_OR_NULL(p) (!(p) || (uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
static int select_error, selects;
static int pinctrl_select_state(struct pinctrl *p, struct pinctrl_state *s)
{ selects++; return select_error; }
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */
int main(void)
{
	struct pinctrl_state s;
	struct msm_cdc_pinctrl_info data = { .state = false };
	select_error = -EIO;
	assert(msm_cdc_pinctrl_apply(&data,&s,true) == -EIO && !data.state);
	select_error = 0;
	assert(!msm_cdc_pinctrl_apply(&data,&s,true) && data.state);
	assert(msm_cdc_pinctrl_apply(&data,(void *)(intptr_t)-EINVAL,false) == -EINVAL && data.state);
	assert(msm_cdc_pinctrl_apply(&data,NULL,false) == -EINVAL && data.state);
	assert(!msm_cdc_pinctrl_apply(&data,&s,false) && !data.state);
	assert(selects == 3);
	for (unsigned int i=0;i<ARRAY_SIZE(audio_ext_pmi_div_clk);i++)
		assert(audio_ext_clk_parent_index(0,audio_ext_pmi_div_clk[i]) == i);
	assert(audio_ext_clk_parent_index(0,"unknown") == ARRAY_SIZE(audio_ext_pmi_div_clk));
	assert(!audio_ext_clk_parent_index(9,NULL)); /* LPASS core vote */
	assert(!audio_ext_clk_parent_index(11,NULL)); /* LPASS audio vote */
	puts("PASS CDC state errors do not alter cache; CCF parent lookup uses persistent names");
	return 0;
}
