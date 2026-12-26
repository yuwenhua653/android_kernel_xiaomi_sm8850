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
#define WRITE_ONCE(x,v) ((x) = (v))
#define msecs_to_jiffies(ms) (ms)
#define mca_log_err(...) ((void)0)
#define SUBPMIC_PROP_ENABLE_CHARGING 0x2003
#define lockdep_assert_held(ptr) assert(*(ptr))
static unsigned int master_stop_state;
#define atomic_read(ptr) (*(ptr))
#define atomic_or(bits, ptr) (*(ptr) |= (bits))
#define atomic_andnot(bits, ptr) (*(ptr) &= ~(bits))
static int master_charge_lock, cp_ops_srcu;
struct qcom_subpmic {
	int control_lock, state_lock, sync_cfg_work;
	bool stopping, glink_down, init_ok, cfg_ready, pmic_stop_pending;
	unsigned int cp_stop_retries, cfg_retries;
	u32 link_epoch;
	void *workqueue;
};
static struct qcom_subpmic sc;
static int *acquire(int *lock)
{
	assert(!*lock);
	*lock = 1;
	return lock;
}
static void release(int **lock)
{
	assert(**lock == 1);
	**lock = 0;
}
#define join2(a,b) a##b
#define join(a,b) join2(a,b)
#define guard(type) int *join(held, __LINE__) __attribute__((cleanup(release))) = acquire
static unsigned int sleeps;
static void usleep_range(int min, int max)
{
	assert(min == 5000 && max == 7000 && cp_ops_srcu && master_charge_lock);
	sleeps++;
}
struct platform_class_cp_ops {
	int (*cp_set_enable)(bool, void *);
	int (*cp_get_enabled)(bool *, void *);
	int (*cp_get_int_stat)(int, bool *, void *);
};
/* DRIVER TYPES */
static int writes, get_en, get_switch, pmic_writes, reschedules;
static int write_error, en_error, switching_error, pmic_error, settle;
static bool absent, enabled, switching, link = true;
static void in_callback(void *data)
{
	assert(data == &sc && !sc.state_lock && cp_ops_srcu && master_charge_lock);
	assert(platform_class_cp_stop_state() & MCA_CP_STOP_PENDING);
}
static int disable(bool en, void *data)
{
	in_callback(data);
	assert(!en);
	writes++;
	return write_error;
}
static int get_enabled(bool *out, void *data)
{
	in_callback(data);
	get_en++;
	if (!en_error) *out = enabled;
	return en_error;
}
static int get_switching(int channel, bool *out, void *data)
{
	in_callback(data);
	assert(channel == CP_SWITCHING_STAT);
	get_switch++;
	if (!switching_error) *out = switching || settle-- > 0;
	return switching_error;
}
static struct platform_class_cp_ops ops = {disable, get_enabled, get_switching};
static struct platform_cp_class_ops_data cp = { &ops, &sc, sizeof(ops) };
static struct platform_cp_class_ops_data *platform_cp_class_get_ic_ops(unsigned int role)
{
	assert(role == CP_ROLE_MASTER && cp_ops_srcu);
	return absent ? NULL : &cp;
}
static int platform_class_cp_get_present(unsigned int role, bool *out)
{
	assert(role == CP_ROLE_MASTER && !sc.state_lock);
	*out = !absent;
	return absent ? -ENODEV : 0;
}
static int mca_adsp_glink_write_prop(int id, void *p, size_t n)
{
	assert(id == 0x2003 && n == 1 && !*(u8 *)p);
	assert((platform_class_cp_stop_state() & MCA_PMIC_STOP_PENDING) && sc.control_lock && !sc.state_lock);
	pmic_writes++;
	return pmic_error;
}
static int qcom_subpmic_read_usb_online(int *online)
{
	*online = 1;
	return 0;
}
static int mca_charge_allow_enable(void) { return 0; }
static bool mca_adsp_glink_is_up(void) { return link; }
static void mod_delayed_work(void *q, int *work, int delay)
{
	assert(work == &sc.sync_cfg_work && sc.state_lock && delay == 250);
	reschedules++;
}
/* DRIVER FUNCTIONS */
static void assert_inhibited(unsigned int expected)
{
	assert(platform_class_cp_stop_state() == expected);
	assert(platform_class_cp_set_charging_enable(CP_ROLE_MASTER, true) == -EAGAIN);
	sc.cfg_ready = true;
	assert(qcom_subpmic_enable_charging(&sc, true) == -EAGAIN);
	sc.cfg_ready = false;
}
int main(void)
{
	sc.init_ok = true;
	sc.cfg_ready = true;
	write_error = -ETIMEDOUT;
	qcom_subpmic_stop_charge(&sc);
	assert(writes == 3 && sleeps == 2 && !get_en && !get_switch && pmic_writes == 1);
	assert(!sc.cfg_ready && reschedules == 1);
	assert_inhibited(MCA_CP_STOP_PENDING);
	assert(qcom_subpmic_retry_stop(&sc, 1) == -ENOTCONN && writes == 3);
	assert(qcom_subpmic_retry_stop(&sc, 0) == -ETIMEDOUT && writes == 6);
	assert(qcom_subpmic_retry_stop(&sc, 0) == -ETIMEDOUT && writes == 9);
	assert(qcom_subpmic_retry_stop(&sc, 0) == -EBUSY && writes == 9);
	assert(!sc.pmic_stop_pending && pmic_writes == 1 && sleeps == 6);
	write_error = 0;
	assert_inhibited(MCA_CP_STOP_PENDING);
	enabled = true;
	qcom_subpmic_stop_charge(&sc);
	assert(writes == 10 && get_en == 3 && get_switch == 3 && pmic_writes == 2);
	assert_inhibited(MCA_CP_STOP_PENDING);
	enabled = false;
	switching = true;
	assert(qcom_subpmic_retry_stop(&sc, 0) == -EBUSY);
	assert_inhibited(MCA_CP_STOP_PENDING);
	switching = false;
	settle = 2;
	assert(!qcom_subpmic_retry_stop(&sc, 0));
	assert(!platform_class_cp_stop_state() && writes == 12 && get_switch == 9);
	en_error = -EIO;
	pmic_error = -ENOTCONN;
	link = false;
	int queued = reschedules;
	qcom_subpmic_stop_charge(&sc);
	assert(reschedules == queued && pmic_writes == 3 && get_switch == 9);
	assert_inhibited(MCA_CP_STOP_PENDING | MCA_PMIC_STOP_PENDING);
	link = true;
	en_error = 0;
	switching_error = -EREMOTEIO;
	assert(qcom_subpmic_retry_stop(&sc, 0) == -ENOTCONN && pmic_writes == 4);
	assert_inhibited(MCA_CP_STOP_PENDING | MCA_PMIC_STOP_PENDING);
	switching_error = 0;
	assert(qcom_subpmic_retry_stop(&sc, 0) == -ENOTCONN && pmic_writes == 5);
	assert_inhibited(MCA_PMIC_STOP_PENDING);
	pmic_error = 0;
	assert(!qcom_subpmic_retry_stop(&sc, 0) && pmic_writes == 6);
	assert(!platform_class_cp_stop_state());
	absent = true;
	qcom_subpmic_stop_charge(&sc);
	assert_inhibited(MCA_CP_STOP_PENDING);
	assert(pmic_writes == 7);
	assert(qcom_subpmic_retry_stop(&sc, 0) == -ENODEV && !sc.cp_stop_retries);
	assert_inhibited(MCA_CP_STOP_PENDING);
	absent = false;
	cp.ops_size = offsetof(struct platform_class_cp_ops, cp_get_int_stat);
	assert(qcom_subpmic_retry_stop(&sc, 0) == -EOPNOTSUPP);
	assert_inhibited(MCA_CP_STOP_PENDING);
	cp.ops_size = sizeof(ops);
	assert(!qcom_subpmic_retry_stop(&sc, 0) && !platform_class_cp_stop_state());
	sc.stopping = true;
	queued = reschedules;
	write_error = -EIO;
	pmic_error = -ETIMEDOUT;
	qcom_subpmic_stop_charge(&sc);
	assert(reschedules == queued && pmic_writes == 8);
	assert(platform_class_cp_stop_state() == (MCA_CP_STOP_PENDING | MCA_PMIC_STOP_PENDING));
	assert(!cp_ops_srcu && !sc.control_lock && !sc.state_lock && !master_charge_lock);
	puts("PASS master CP and PMIC independent stop, dual readback, bounded retries and restart inhibition");
}
