// SPDX-License-Identifier: GPL-2.0-only
#include <stdbool.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/types.h>

typedef uint32_t u32;
typedef int spinlock_t;
struct mutex { int held; };
struct notifier_block { int unused; };
struct device { int unused; };
struct device_attribute { int unused; };
struct pd_auth_strategy { int verify_porcess_end, pd_verified_type; };
struct mca_sysfs_attr_info { int sysfs_attr_name; };
struct pd_pdo { int pdo_type, max_volt, min_volt, max_current; };
struct protocol_class_pd_ops {
	int (*protocol_pd_set_verify_process)(int, void *);
	int (*protocol_pd_get_verify_process)(int *, void *);
	int (*protocol_pd_set_pd_verifed)(int, void *);
	int (*protocol_pd_get_pd_verifed)(int *, void *);
};
enum {
	PD_AUTH_NAME, PD_AUTH_REQUEST_VDM_CMD, PD_AUTH_CURRENT_STATE, PD_AUTH_ADAPTER_ID,
	PD_AUTH_ADAPTER_SVID, PD_AUTH_VERIFY_PROCESS, PD_AUTH_USBPD_VERIFIED,
	PD_AUTH_CURRENT_PR, PD_AUTH_IS_PD_ADAPTER, PD_AUTH_USBPD_DATA_ROLE,
	PD_ROLE_SINK_FOR_ADAPTER, PD_ROLE_SOURCE_FOR_ADAPTER,
	XM_REQUEST_PD_DR_UFP, XM_REQUEST_PD_DR_DFP
};
static int readers, writes, reads, changes, verify_ends, failures, last_type;
static int remote_process, fail_read, fail_write, drop_write, drop_read, drop_queue;
static int protocol_class_pd_get_pdos(int port, struct pd_pdo *out, int count);
static int adsp_pd_read_prop(int prop, void *out, size_t size);
static int adsp_pd_write_prop(int prop, void *buf, size_t size);
static void mca_event_block_notify(int kind, int event, void *ptr);
static struct mutex *acquire(struct mutex *m);
static void release(struct mutex **m) { assert((*m)->held == 1); (*m)->held = 0; }
static int kstrtoint(const char *s, int base, int *out)
{
	char *end;
	*out = strtol(s, &end, base);
	return end == s || (*end && strcmp(end, "\n")) ? -EINVAL : 0;
}
#define guard(t) struct mutex *held __attribute__((cleanup(release))) = acquire
#define mutex_trylock(m) ((m)->held ? 0 : ++(m)->held)
#define mutex_unlock(m) assert((m)->held-- == 1)
#define spin_lock_irqsave(p,f) do { assert(!(*(p))++); (f) = 0; } while (0)
#define spin_unlock_irqrestore(p,f) do { assert(!(f) && (*(p))-- == 1); } while (0)
#define srcu_read_lock(s) (++readers)
#define srcu_read_unlock(s,n) assert(readers-- == (n))
#define srcu_dereference(p,s) (p)
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define PAGE_SIZE 4096
#define PROTOCOL_PD_MAX_PDO_NUMS 7
#define PROTOCOL_PD_MAX_STRING_LEN 32
#define MCA_EVENT_TYPE_CHARGE_TYPE 1
#define dev_get_drvdata(d) (&info_stub)
#define mca_sysfs_lookup_attr(...) (&attr_stub)
static struct pd_auth_strategy info_stub;
static struct mca_sysfs_attr_info attr_stub;
#define mca_log_info(...) ((void)0)
#define mca_log_err(...) ((void)0)
#define strategy_pd_auth_fail_report_dfx() (failures++)
#define strategy_pd_auth_get_vdm_cmd(...) (-EINVAL)
#define strategy_pd_auth_set_vdm_cmd(...) (-EINVAL)
#define protocol_class_pd_request_vdm_cmd(...) ((void)0)
#define protocol_class_pd_get_current_state(...) 0
#define protocol_class_pd_get_adapter_id(...) 0
#define protocol_class_pd_get_adapter_svid(...) 0
#define protocol_class_pd_get_power_role(...) (-EINVAL)
#define protocol_class_pd_get_data_role(...) ((void)0)
/* DRIVER TYPES */
/* DRIVER FUNCTIONS */

static struct mutex *acquire(struct mutex *m)
{
	assert(!m->held++);
	if (drop_queue)
		adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, ADSP_GLINK_DOWN_CODE, NULL);
	return m;
}

static void mca_event_block_notify(int kind, int event, void *ptr)
{
	assert(kind == MCA_EVENT_TYPE_CHARGE_TYPE && ptr);
	assert(!readers && !g_pd_result_lock.held && !pd.state_lock && !pd.verify_lock.held);
	if (event == MCA_EVENT_CHARGE_TYPE_CHANGE) {
		changes++;
		last_type = *(int *)ptr;
	} else {
		assert(event == MCA_EVENT_CHARGE_VERIFY_PROCESS_END && !*(int *)ptr);
		verify_ends++;
	}
}

static int adsp_pd_write_prop(int prop, void *buf, size_t size)
{
	assert(size == 4 && !pd.state_lock);
	if (prop == PD_PROP_PD_VERIFIED || prop == PD_PROP_VERIFY_PROCESS)
		assert(pd.verify_lock.held && (*(int *)buf == 0 || *(int *)buf == 1));
	else
		assert(prop == PD_PROP_FIXED_PD_VOLT || prop == PD_PROP_SELECT_PPS_PDO);
	writes++;
	if (drop_write)
		adsp_pd_protocol_event_cb(&pd.event_nb, MCA_EVENT_USB_DISCONNECT, NULL);
	return fail_write ? -ETIMEDOUT : 0;
}

static int adsp_pd_read_prop(int prop, void *out, size_t size)
{
	assert(!pd.state_lock);
	reads++;
	if (drop_read)
		adsp_pd_protocol_abnormal_cb(&pd.abnormal_nb, ADSP_GLINK_DOWN_CODE, NULL);
	if (fail_read)
		return -EIO;
	if (prop == PD_PROP_PDOS) {
		memset(out, 0, size);
		((struct pd_pdo *)out)[1].max_volt = 9000;
		return 0;
	}
	assert(size == 4);
	switch (prop) {
	case PD_PROP_USB_REAL_TYPE: *(int *)out = ADSP_REAL_TYPE_PD; break;
	case PD_PROP_VERIFY_PROCESS: *(int *)out = remote_process; break;
	case PD_PROP_PPS_STATUS: *(u32 *)out = (450U << 16) | 40U; break;
	case PD_PROP_SUPPORT_KEEP_PDO:
		assert(!pd.pd_verifed && !pd.support_keep_pdo && pd.verify_lock.held);
		*(int *)out = 1;
		break;
	default: assert(false);
	}
	return 0;
}

static int protocol_class_pd_get_pdos(int port, struct pd_pdo *out, int count)
{
	assert(!port);
	return adsp_pd_protocol_get_pdos(out, count, &pd);
}

static int write_flag(int key, const char *s)
{
	attr_stub.sysfs_attr_name = key;
	return strategy_pd_auth_sysfs_store(NULL, NULL, s, strlen(s));
}

static int read_flag(int key)
{
	char buf[PAGE_SIZE] = {0};
	int len;

	attr_stub.sysfs_attr_name = key;
	len = strategy_pd_auth_sysfs_show(NULL, NULL, buf);
	return len < 0 ? len : atoi(buf);
}

int main(void)
{
	struct protocol_class_pd_ops ops = {
		adsp_pd_protocol_set_verify_process, adsp_pd_protocol_get_verify_process,
		adsp_pd_protocol_set_pd_verifed, adsp_pd_protocol_get_pd_verifed
	};
	struct protocol_class_pd_ops_data entry = { &pd, &ops };
	int process = PD_AUTH_VERIFY_PROCESS, result = PD_AUTH_USBPD_VERIFIED;
	unsigned int mv = 1, ma = 2;
	int type = 12, before;

	g_protocol_pd_data[0] = &entry;
	assert(write_flag(process, "2") == -EINVAL);
	assert(write_flag(result, "1x") == -EINVAL);
	assert(protocol_class_pd_set_adapter_verified(NULL, -1) == -EINVAL);
	g_pd_result_lock.held = 1;
	assert(write_flag(result, "1") == -EBUSY);
	assert(write_flag(process, "0") == -EBUSY);
	g_pd_result_lock.held = 0;
	assert(!writes && !changes && !verify_ends);
	fail_write = 1;
	assert(write_flag(process, "0") == -ETIMEDOUT && !verify_ends);
	assert(write_flag(result, "1") == -ETIMEDOUT && !changes);
	fail_write = 0;
	assert(write_flag(process, "1") == 1 && !verify_ends);
	assert(read_flag(process) == -EAGAIN);
	remote_process = 1;
	assert(read_flag(process) == 1);
	fail_read = 1;
	assert(read_flag(process) == -EIO && read_flag(PD_AUTH_IS_PD_ADAPTER) == -EIO);
	assert(write_flag(result, "1") == -EIO);
	assert(!changes && !pd.pd_verifed && !pd.support_keep_pdo);
	fail_read = 0;
	assert(write_flag(result, "1\n") == 2 && changes == 1);
	assert(last_type == XM_CHARGER_TYPE_PD_VERIFY && read_flag(result) == 1);
	assert(!adsp_pd_protocol_get_pd_type(&type, &pd) && type == XM_CHARGER_TYPE_PPS);
	assert(write_flag(process, "0") == 1 && verify_ends == 1);
	assert(write_flag(result, "0") == 1 && failures == 1 && changes == 2);
	assert(!last_type && !read_flag(result) && !pd.support_keep_pdo);
	assert(!adsp_pd_protocol_get_pd_type(&type, &pd) && type == XM_CHARGER_TYPE_PD_VERIFY);
	assert(!protocol_class_pd_set_adapter_verified(NULL, 1));
	fail_write = 1;
	assert(protocol_class_pd_set_adapter_verified(NULL, 0) == -ETIMEDOUT);
	assert(!last_type && !pd.pd_verifed && !pd.support_keep_pdo && changes == 4);
	fail_write = 0;
	assert(write_flag(result, "1") == 1);
	assert(write_flag(process, "1") == 1 && !last_type && !read_flag(result));
	before = reads;
	drop_write = 1;
	assert(write_flag(result, "1") == -ENOTCONN && reads == before);
	assert(write_flag(process, "0") == -ENOTCONN && verify_ends == 1);
	assert(adsp_pd_protocol_set_fixed_pd_volt(5000, &pd) == -ENOTCONN);
	assert(adsp_pd_protocol_select_pps_pdo(5000, 500, &pd) == -ENOTCONN);
	drop_write = 0;
	drop_read = 1;
	pd.pd_active = 1;
	assert(write_flag(result, "1") == -ENOTCONN);
	assert(!pd.pd_active && !pd.pd_verifed && !pd.support_keep_pdo);
	assert(adsp_pd_protocol_get_pd_type(&type, &pd) == -ENOTCONN && !type);
	assert(read_flag(process) == -ENOTCONN);
	assert(read_flag(PD_AUTH_IS_PD_ADAPTER) == -ENOTCONN);
	assert(adsp_pd_protocol_get_pps_status(&mv, &ma, &pd) == -ENOTCONN);
	assert(mv == 1 && ma == 2);
	drop_read = 0;
	drop_queue = 1;
	before = writes;
	assert(write_flag(result, "1") == -ENOTCONN && writes == before);
	drop_queue = 0;
	assert(write_flag(result, "1") == 1 && read_flag(result) == 1);
	g_protocol_pd_data[0] = NULL;
	assert(read_flag(result) < 0 && write_flag(result, "1") < 0);
	assert(!pd.state_lock && !pd.verify_lock.held && !readers && !g_pd_result_lock.held);
	puts("PASS PD failure propagation, two sysfs routes, revocation, stale PDO/GLINK replies and reconnect");
}
