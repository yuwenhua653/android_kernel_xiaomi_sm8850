#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
#define BIT(n) (1U<<(n))
struct msm_pingroup { unsigned intr_wakeup_present_bit, intr_wakeup_enable_bit; };
struct msm_pinctrl { struct { unsigned ngroups; struct msm_pingroup *groups; } *soc; int lock; };
struct gpio_chip { int (*get)(void); struct { void *of_node; } *parent; unsigned ngpio; struct msm_pinctrl *data; };
struct msm_gpio_wake_request { void *controller; unsigned offset; bool enable; int *result; };
static int msm_gpio_get(void) { return 0; }
static int valid=1, reads, writes;
static u32 reg;
#define gpiochip_get_data(c) ((c)->data)
#define gpiochip_line_is_valid(chip,n) (valid)
#define raw_spin_lock_irqsave(l,f) do { (f)=0; assert(!*(l)); (*(l))++; } while (0)
#define raw_spin_unlock_irqrestore(l,f) do { (void)(f); assert(*(l)==1); (*(l))--; } while (0)
static u32 msm_readl_intr_cfg(struct msm_pinctrl *p,const struct msm_pingroup *g) { assert(p->lock); reads++; return reg; }
static void msm_writel_intr_cfg(u32 x,struct msm_pinctrl *p,const struct msm_pingroup *g) { assert(p->lock); writes++; reg=x; }
/* DRIVER FUNCTIONS */
int main(void)
{
    struct msm_pingroup groups[20]={[18]={6,7},[19]={6,7}};
    typeof(*((struct msm_pinctrl *)0)->soc) soc={20,groups};
    struct msm_pinctrl ctrl={&soc,0};
    typeof(*((struct gpio_chip *)0)->parent) parent={&ctrl};
    struct gpio_chip chip={msm_gpio_get,&parent,20,&ctrl};
    int err=-999;
    struct msm_gpio_wake_request req={&ctrl,18,true,&err};
    reg=BIT(6)|BIT(10)|1;
    assert(msm_gpio_set_wake_match(&chip,&req)==1 && !err && reg==(BIT(6)|BIT(7)|BIT(10)|1));
    req.enable=false;
    assert(msm_gpio_set_wake_match(&chip,&req)==1 && !err && reg==(BIT(6)|BIT(10)|1));
    req.offset=19; reg=0;
    assert(msm_gpio_set_wake_match(&chip,&req)==1 && err==-EOPNOTSUPP && writes==2);
    req.offset=20; assert(msm_gpio_set_wake_match(&chip,&req)==1 && err==-EINVAL);
    req.offset=0; assert(msm_gpio_set_wake_match(&chip,&req)==1 && err==-EOPNOTSUPP);
    req.offset=18; valid=0; assert(msm_gpio_set_wake_match(&chip,&req)==1 && err==-EINVAL);
    req.controller=&soc; err=-999;
    assert(msm_gpio_set_wake_match(&chip,&req)==0 && err==-999 && reads==3 && writes==2);
    puts("PASS TLMM: GPIOs 18/19, preserved unrelated bits, wrong controller, invalid line and missing wake capability");
}
