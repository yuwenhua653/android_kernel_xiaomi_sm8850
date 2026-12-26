/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stddef.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#define MCA_EVENT_USB_DISCONNECT 42
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, y) ((x) = (y))
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
struct mutex { bool held; };
struct notifier_block { int test; };
typedef int spinlock_t;
#define spin_lock_irqsave(lock, f) do { assert(!*(lock)); *(lock) = 1; (f) = 0; } while (0)
#define spin_unlock_irqrestore(lock, f) do { assert(*(lock) && !(f)); *(lock) = 0; } while (0)
/* DRIVER TYPES */
static struct adsp_pd_protocol pd;
static int io_error, disconnect, writes, expected_old, expected_request;
static bool drop_while_queued;
static int adsp_pd_write_prop(int prop, void *buf, size_t size);
static struct mutex *take_lock(struct mutex *lock);
static void unlock(struct mutex **lock) { assert((*lock)->held); (*lock)->held = false; }
#define guard(type) struct mutex *held __attribute__((cleanup(unlock))) = take_lock
/* DRIVER FUNCTIONS */

static struct mutex *take_lock(struct mutex *lock)
{
	assert(!lock->held);
	if (drop_while_queued)
		adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, ADSP_GLINK_DOWN_CODE, NULL);
	lock->held = true;
	return lock;
}

static int adsp_pd_write_prop(int prop, void *buf, size_t size)
{
	assert(pd.verify_lock.held && !pd.state_lock);
	assert(prop == 0x21002 && size == 4 && *(int *)buf == expected_request);
	assert(pd.verify_process == expected_old);
	writes++;
	if (disconnect == 1)
		adsp_pd_protocol_event_cb(&pd.event_nb, MCA_EVENT_USB_DISCONNECT, NULL);
	if (disconnect == 2)
		adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, ADSP_GLINK_DOWN_CODE, NULL);
	return io_error;
}

int main(void)
{
	expected_request = 1;
	io_error = -ETIMEDOUT;
	assert(adsp_pd_protocol_set_verify_process(1, &pd) == -ETIMEDOUT);
	assert(!pd.verify_process && !pd.verify_lock.held && writes == 1);
	io_error = 0;
	assert(!adsp_pd_protocol_set_verify_process(1, &pd));
	assert(pd.verify_process && writes == 2);
	expected_old = 1;
	expected_request = 0;
	io_error = -EIO;
	assert(adsp_pd_protocol_set_verify_process(0, &pd) == -EIO);
	assert(pd.verify_process && writes == 3);
	adsp_pd_protocol_set_fixed_pd_volt(5000, &pd);
	assert(writes == 3 && !pd.verify_lock.held);
	adsp_pd_protocol_event_cb(&pd.event_nb, 0, NULL);
	adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, 0, NULL);
	assert(pd.verify_process && !pd.state_epoch);
	io_error = 0;
	assert(!adsp_pd_protocol_set_verify_process(0, &pd));
	assert(!pd.verify_process && writes == 4);
	expected_old = 0;
	expected_request = 1;
	for (disconnect = 1; disconnect <= 2; ++disconnect) {
		pd.pd_verifed = pd.support_keep_pdo = 1;
		assert(adsp_pd_protocol_set_verify_process(1, &pd) == -ENOTCONN);
		assert(!pd.verify_process && !pd.support_keep_pdo && !pd.pd_verifed);
		assert(pd.state_epoch == (unsigned int)disconnect && !pd.verify_lock.held);
	}
	drop_while_queued = true;
	assert(adsp_pd_protocol_set_verify_process(1, &pd) == -ENOTCONN);
	assert(adsp_pd_protocol_set_fixed_pd_volt(5000, &pd) == -ENOTCONN);
	assert(!pd.verify_process && writes == 6 && !pd.verify_lock.held);
	drop_while_queued = false;
	disconnect = 0;
	assert(!adsp_pd_protocol_set_verify_process(1, &pd));
	assert(pd.verify_process && writes == 7);
	adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, ADSP_GLINK_DOWN_CODE, NULL);
	assert(!pd.verify_process && !pd.verify_lock.held && writes == 7);
	puts("PASS PD state commits after confirmed responses, rejects stale replies and clears on USB/GLINK loss");
}
