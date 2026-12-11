// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define EPROBE_DEFER 517
#define CONFIG_QCOM_CANOE_SMCINVOKE 1
#define CONFIG_NFC_BOB1 1
#define NFC_SECURE_PERIPHERAL_ENABLED 1
#define IS_ENABLED(x) (x)
#define DTS_CLKREQ_GPIO_STR "qcom,sn-clkreq"
#define GPIO_OUTPUT 1
#define NFC_STATE_UNKNOWN 0
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
struct device_node { int refs; };
struct device { struct device_node *of_node; };
struct i2c_client { struct device dev; };
struct of_phandle_args { struct device_node *np; int args_count; unsigned args[2]; };
struct platform_gpio { unsigned irq,ven,dwl_req; };
struct nfc_dev { bool post_init_done,irq_requested,ven_requested,dwl_requested,clkreq_wake_enabled; struct { struct platform_gpio gpio; bool CNSS_NFC_HW_SECURE_ENABLE; } configs; struct { struct i2c_client *client; } i2c_dev; void *nvmem_nfc_bob1_cell; int nfc_state; };
static int sem_eSE_pwr_off, fail, gpios[3], wake, calls, nvmem;
static struct device_node ctrl;
static int of_parse_phandle_with_args(struct device_node *n,const char *prop,const char *cells,int idx,struct of_phandle_args *s) { if(fail==4)return -EINVAL;s->np=&ctrl;ctrl.refs++;s->args_count=fail==5?0:2;s->args[0]=35;return 0; }
static void of_node_put(struct device_node *n) { assert(n==&ctrl && ctrl.refs==1);ctrl.refs--; }
static int qcom_tlmm_set_gpio_wakeup(struct device_node *n,unsigned off,bool en) { assert(n==&ctrl && off==35); if(en && fail==6)return -EIO;wake=en;return 0; }
static bool gpio_is_valid(unsigned n) { return n<3; }
static int configure_gpio(unsigned n,int flags) { calls++; assert(n<3 && !gpios[n]);if((n==1&&fail==2)||(n==2&&fail==3))return -EBUSY;gpios[n]=1;return 0; }
static void gpio_free(unsigned n) { assert(n<3&&gpios[n]);gpios[n]=0; }
static void *devm_nvmem_cell_get(struct device *d,const char *s) { return fail==1?(void*)(intptr_t)-EPROBE_DEFER:&nvmem; }
static int nfcc_hw_check(struct nfc_dev *n) { n->nfc_state=fail==8?NFC_STATE_UNKNOWN:1;return fail==7?-EIO:0; }
static void sema_init(int *s,int n) { *s=n; }
/* DRIVER FUNCTIONS */
int main(void)
{
 struct i2c_client c={.dev.of_node=&ctrl};
 for(int f=1;f<=8;f++) {
  struct nfc_dev n={.i2c_dev.client=&c,.configs.gpio={0,1,2}};
  fail=f;assert(nfc_post_init(&n)<0);assert(!n.post_init_done&&!n.ven_requested&&!n.dwl_requested&&!wake&&!gpios[1]&&!gpios[2]&&!ctrl.refs);
  fail=0;assert(!nfc_post_init(&n));int before=calls;assert(!nfc_post_init(&n)&&before==calls);
  n.irq_requested=true;gpios[0]=1;gpio_free_all(&n);gpio_free_all(&n);
  assert(!n.post_init_done&&!wake&&!gpios[0]&&!gpios[1]&&!gpios[2]);
 }
 struct nfc_dev n={.i2c_dev.client=&c,.configs.gpio={0,1,(unsigned)-EINVAL}};
 assert(!nfc_post_init(&n)&&!n.dwl_requested);gpio_free_all(&n);
 assert(nfc_post_init(NULL)==-ENODEV);
 puts("PASS NFC lifecycle: provider deferral, GPIO/CLKREQ/hardware failures, retry, optional download GPIO, repeated init and owned-resource cleanup");
}
