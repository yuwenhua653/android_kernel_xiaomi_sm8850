/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define guard(x) (void)
#define lockdep_assert_held(lock) ((void)(lock))
#define msecs_to_jiffies(ms) (ms)
#define mutex_lock(lock) ((void)(lock))
#define mutex_unlock(lock) ((void)(lock))
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define to_delayed_work(ptr) container_of(ptr, struct delayed_work, work)
#define MCA_EVENT_TYPE_HW_INFO 1
#define MCA_EVENT_PMIC_INIT_DONE 2
struct work_struct { int reserved; };
struct delayed_work { struct work_struct work; };
struct qcom_subpmic {
	bool stopping, cfg_ready, pmic_stop_pending, support_cid;
	int init_ok, glink_down, control_lock, state_lock;
	struct { u32 otg_boost_src; } otg_cfg;
	u8 eu_model;
	struct delayed_work sync_cfg_work;
	u32 link_epoch;
	unsigned int cfg_retries, cp_stop_retries;
	void *workqueue;
};
static struct qcom_subpmic sc;
static bool link=true;
static bool restart_during_stop, restart_during_cid, no_cp;
static int step, fail_prop;
static u32 otg_src = 2;
static u8 cid;
static int usb_online, read_error, guard_error, enable_error, stop_error;
static int writes, last_write, retry_work, cfg_writes, ready_events;
/* DRIVER TYPES */
#define CP_ROLE_MASTER 0
#define MCA_CP_STOP_PENDING 1U
static bool cp_hold;
static void platform_class_cp_hold_for_pmic(bool hold) { cp_hold = hold; }
static unsigned int platform_class_cp_stop_state(void) { return cp_hold ? 2U : 0; }
static int platform_class_cp_set_charging_enable(unsigned int role, bool en)
{
	assert(!role && !en);
	return 0;
}
static bool mca_adsp_glink_is_up(void) { return link; }
static int mca_charge_allow_enable(void) { return guard_error; }
static void mod_delayed_work(void *queue, struct delayed_work *work, int delay)
{
	assert(work == &sc.sync_cfg_work);
	assert(delay == (sc.cfg_retries > 60 ? 5000 : 250));
	(void)queue;
	retry_work++;
}
#define queue_delayed_work mod_delayed_work
static int platform_class_cp_get_present(int index, bool *present)
{
	assert(index == 0 && !sc.pmic_stop_pending);
	*present = !no_cp;
	return 0;
}
static void mca_event_block_notify(int group, int event, void *data)
{
	assert(group == MCA_EVENT_TYPE_HW_INFO && event == MCA_EVENT_PMIC_INIT_DONE && !data);
	assert(sc.cfg_ready && !sc.pmic_stop_pending);
	ready_events++;
}
static int mca_adsp_glink_read_prop(int prop,void *p,size_t len)
{
	if (prop == 0x2010) {
		assert(step++ == 1 && len == 4);
		if (fail_prop == prop)
			return -ETIMEDOUT;
		*(u32 *)p = otg_src;
		return 0;
	}
	if (prop == 0x2011) {
		assert(step++ == 2 && len == 1);
		if (fail_prop == prop)
			return -ETIMEDOUT;
		if (restart_during_cid)
			sc.link_epoch++;
		*(u8 *)p = cid;
		return 0;
	}
	assert(prop==SUBPMIC_PROP_USB_ONLINE && len==sizeof(int));
	if(read_error) return read_error;
	*(int*)p=usb_online;
	return 0;
}
static int mca_adsp_glink_write_prop(int prop, void *p, size_t len)
{
	if (prop == 0x201d || prop == 0x2029) {
		assert(len == 1);
		if (prop == 0x201d)
			assert(step++ == 0 && *(bool *)p);
		else
			assert(step++ == 3 && *(u8 *)p == sc.eu_model);
		if (fail_prop == prop)
			return -ETIMEDOUT;
		assert(!sc.pmic_stop_pending);
		cfg_writes++;
		return 0;
	}
	assert(prop == 0x2003 && prop == SUBPMIC_PROP_ENABLE_CHARGING && len == 1);
	last_write=*(u8*)p;
	writes++;
	if (last_write)
		return enable_error;
	if (restart_during_stop)
		sc.link_epoch++;
	return stop_error;
}
#define mca_log_err(...) ((void)0)
/* DRIVER FUNCTIONS */
int main(void)
{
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
	assert(!sc.pmic_stop_pending);

	link=false;
	stop_error=-ENOTCONN;
	assert(qcom_subpmic_enable_charging(&sc,false)==-ENOTCONN && writes==3 && !last_write);
	assert(sc.pmic_stop_pending && !sc.cfg_ready && !retry_work);
	assert(qcom_subpmic_retry_stop(&sc,0)==-ENOTCONN && writes==3);

	link=true;
	sc.link_epoch=1;
	sc.cfg_ready=true;
	assert(qcom_subpmic_enable_charging(&sc,true)==-EAGAIN && writes==3);
	assert(qcom_subpmic_retry_stop(&sc,0)==-ENOTCONN && writes==3);
	stop_error=-ETIMEDOUT;
	assert(qcom_subpmic_retry_stop(&sc,1)==-ETIMEDOUT && sc.pmic_stop_pending && writes==4);
	stop_error=0;
	restart_during_stop=true;
	assert(qcom_subpmic_retry_stop(&sc,1)==-ENOTCONN && sc.pmic_stop_pending && writes==5);
	restart_during_stop=false;
	assert(!qcom_subpmic_retry_stop(&sc,2) && !sc.pmic_stop_pending && writes==6);
	assert(!qcom_subpmic_retry_stop(&sc,2) && writes==6);

	stop_error=-ETIMEDOUT;
	sc.cfg_retries=15;
	assert(qcom_subpmic_enable_charging(&sc,true)==-ETIMEDOUT && writes==8 && !last_write);
	assert(sc.pmic_stop_pending && !sc.cfg_ready && retry_work==1 && !sc.cfg_retries);
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(sc.pmic_stop_pending && !sc.cfg_ready && writes==9 && retry_work==2);
	assert(!cfg_writes && !ready_events);
	stop_error=0;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(!sc.pmic_stop_pending && sc.cfg_ready && writes==10 && cfg_writes==2 && ready_events==1);
	stop_error=-ETIMEDOUT;
	sc.stopping=true;
	assert(qcom_subpmic_enable_charging(&sc,false)==-ETIMEDOUT && writes==11 && retry_work==2);
	stop_error=0;
	assert(!qcom_subpmic_enable_charging(&sc,false) && writes==12 && !sc.pmic_stop_pending);
	assert(step == 4 && sc.otg_cfg.otg_boost_src == 2 && !sc.support_cid);
	sc.stopping = false;
	sc.cfg_ready = false;
	sc.eu_model = 1;
	otg_src = 1;
	cid = 1;
	no_cp = true;
	step = 0;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(!step && !sc.cfg_ready);
	no_cp = false;
	const int ids[] = { 0x201d, 0x2010, 0x2011, 0x2029 };
	for (int i = 0; i < 4; ++i) {
		step = 0;
		fail_prop = ids[i];
		qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
		assert(step == i + 1 && !sc.cfg_ready && ready_events == 1);
		assert(sc.otg_cfg.otg_boost_src == 2 && !sc.support_cid);
	}
	step = fail_prop = 0;
	otg_src = 3;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(step == 2 && !sc.cfg_ready);
	step = 0;
	otg_src = 1;
	cid = 2;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(step == 3 && !sc.cfg_ready);
	step = 0;
	cid = 1;
	restart_during_cid = true;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(step == 3 && !sc.cfg_ready && ready_events == 1);
	assert(sc.otg_cfg.otg_boost_src == 2 && !sc.support_cid);
	step = 0;
	restart_during_cid = false;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(step == 4 && sc.cfg_ready && ready_events == 2);
	assert(sc.otg_cfg.otg_boost_src == 1 && sc.support_cid);
	/* Late provider checks expire, issue no commands and stay in epoch. */
	sc.cfg_ready = false;
	sc.cfg_retries = 60;
	step = 0;
	no_cp = true;
	int before = retry_work, sent = cfg_writes, stop = writes;
	for (int i = 0; i < 13; i++)
		qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(!step && !sc.cfg_ready && sc.cfg_retries == 72);
	assert(retry_work == before + 12 && cfg_writes == sent && writes == stop);
	sc.cfg_retries = 61;
	no_cp = false;
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(step == 4 && sc.cfg_ready && !sc.cfg_retries && ready_events == 3);
	sc.cfg_retries = 61;
	sc.cfg_ready = false;
	step = 0;
	fail_prop = ids[0];
	qcom_subpmic_sync_cfg_work(&sc.sync_cfg_work.work);
	assert(!sc.cfg_ready && step == 1 && retry_work == before + 12);
	puts("PASS bounded late CP availability and exhausted configuration budget");
	puts("PASS OS4.0.6 CP, OTG, CID and EU wire order, widths, failures, range and restart");
	puts("PASS sub-PMIC: genuine cable state, stop retry across restart, conditional enable and unconditional stop");
}
