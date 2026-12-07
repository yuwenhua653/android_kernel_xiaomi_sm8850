/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define READ_ONCE(x) (x)
#define guard(x) (void)
struct qcom_subpmic { bool stopping,cfg_ready; int init_ok,glink_down,control_lock; u32 link_epoch; };
static bool link=true;
static int usb_online, read_error, guard_error, enable_error, writes, last_write;
/* DRIVER TYPES */
static bool mca_adsp_glink_is_up(void) { return link; }
static int mca_charge_allow_enable(void) { return guard_error; }
static int mca_adsp_glink_read_prop(int prop,void *p,size_t len)
{
	assert(prop==SUBPMIC_PROP_USB_ONLINE && len==sizeof(int));
	if(read_error) return read_error;
	*(int*)p=usb_online;
	return 0;
}
static int mca_adsp_glink_write_prop(int prop, void *p, size_t len)
{
	assert(prop==SUBPMIC_PROP_ENABLE_CHARGING && len==1);
	last_write=*(u8*)p;
	writes++;
	if(last_write && enable_error) return enable_error;
	return 0;
}
#define mca_log_err(...) ((void)0)
/* DRIVER FUNCTIONS */
int main(void)
{
	struct qcom_subpmic sc={0};
	int v=99;
	assert(qcom_subpmic_enable_charging(&sc,true)==-EAGAIN && !writes);
	sc.init_ok=1; sc.cfg_ready=true;
	usb_online=2;
	assert(qcom_subpmic_read_usb_online(&v)==-EPROTO && v==99);
	assert(qcom_subpmic_enable_charging(&sc,true)==-EPROTO && !writes);
	usb_online=0;
	assert(qcom_subpmic_enable_charging(&sc,true)==-ENOTCONN && !writes);
	usb_online=1;
	guard_error=-EAGAIN;
	assert(qcom_subpmic_enable_charging(&sc,true)==-EAGAIN && !writes);
	guard_error=0;
	enable_error=-ETIMEDOUT;
	assert(qcom_subpmic_enable_charging(&sc,true)==-ETIMEDOUT && writes==2 && !last_write);
	link=false;
	assert(!qcom_subpmic_enable_charging(&sc,false) && writes==3 && !last_write);
	puts("PASS sub-PMIC: genuine online state, readiness gates, uncertain enable rollback and unconditional stop");
}
