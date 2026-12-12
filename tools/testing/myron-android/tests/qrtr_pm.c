// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the real QRTR PM and queue functions with a powered-off parent. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
typedef uint32_t u32;
#define __maybe_unused
#define GFP_KERNEL 0
#define DMA_FROM_DEVICE 0
#define MHI_EOT 1
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define dev_err(...) ((void)0)
struct device { void *data; };
struct qrtr_endpoint { int unused; };
enum mhi_state { MHI_STATE_M0, MHI_STATE_M3, MHI_STATE_M3_FAST, MHI_STATE_SYS_ERR };
struct mhi_controller { enum mhi_state dev_state; int pm_lock, buffer_len; };
struct mhi_device { struct device dev; struct mhi_controller *mhi_cntrl; };
/* DRIVER TYPES */
static int locked, prepares, resets, allocs, queues, frees, live;
static int alloc_fail, queue_fail, prepare_error;
static bool prepared, link_on;
static void *owned[3];
static int owned_count;
static void *dev_get_drvdata(struct device *dev) { return dev->data; }
static void read_lock_bh(int *lock) { assert(!locked); locked = 1; }
static void read_unlock_bh(int *lock) { assert(locked); locked = 0; }
static enum mhi_state __attribute__((unused)) mhi_get_mhi_state(struct mhi_controller *c)
{
 assert(link_on && "MMIO on a powered-off PCIe link");
 return c->dev_state;
}
static int mhi_get_free_desc_count(struct mhi_device *m, int dir)
{
 assert(prepared); return 3 - owned_count;
}
static void *devm_kmalloc(struct device *d, int len, int flags)
{
 allocs++;
 if (allocs == alloc_fail) return NULL;
 live++;
 return malloc(len);
}
static void devm_kfree(struct device *d, void *buf)
{
 assert(buf && live > 0); live--; frees++; free(buf);
}
static int mhi_queue_buf(struct mhi_device *m, int dir, void *buf, int len, int flags)
{
 assert(prepared && link_on); queues++;
 if (queues == queue_fail) return -EIO;
 assert(owned_count < 3); owned[owned_count++] = buf; return 0;
}
static void mhi_unprepare_from_transfer(struct mhi_device *m)
{
 assert(prepared && link_on && !locked); resets++; prepared = false;
 while (owned_count) devm_kfree(&m->dev, owned[--owned_count]);
}
static int mhi_prepare_for_transfer(struct mhi_device *m)
{
 assert(!prepared && link_on && !locked); prepares++;
 if (prepare_error) return prepare_error;
 prepared = true; return 0;
}
/* DRIVER FUNCTIONS */
static struct mhi_controller ctrl = { .buffer_len = 4096 };
static struct mhi_device mdev = { .mhi_cntrl = &ctrl };
static struct qrtr_mhi_dev qdev;
static void fresh(void)
{
 assert(!live && !owned_count && !locked);
 qdev = (struct qrtr_mhi_dev) { .mhi_dev = &mdev, .dev = &mdev.dev };
 mdev.dev.data = &qdev;
 ctrl.dev_state = MHI_STATE_M0;
 prepares = resets = allocs = queues = frees = 0;
 alloc_fail = queue_fail = prepare_error = 0;
 prepared = link_on = true;
}
static void stop(void)
{
 if (prepared) mhi_unprepare_from_transfer(&mdev);
 assert(!live && !owned_count);
}
int main(void)
{
 /* Reproduce CNSS normal suspend -> PCIe off -> QRTR late suspend. */
 fresh(); ctrl.dev_state = MHI_STATE_M3; link_on = false;
 assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
 assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev));
 assert(!prepares && !resets && prepared);
 /* With PCIe owned by CESTA the channels must also stay intact. */
 ctrl.dev_state = MHI_STATE_M3_FAST;
 assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
 assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev));
 assert(!prepares && !resets && prepared && !qdev.restore_channels);
 /* Abort/state change must not rebuild channels that were never stopped. */
 ctrl.dev_state = MHI_STATE_M0; link_on = true;
 assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev));
 assert(!prepares && !resets); stop();

 fresh();
 for (int i = 0; i < 100; i++) {
  assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
  assert(!prepared);
  /* Re-enter after a failed/aborted PM attempt: no second reset. */
  int before = resets;
  assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
  assert(resets == before);
  assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev));
  assert(prepared && live == 3);
  before = prepares;
  assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev));
  assert(prepares == before);
 }
 stop();

 fresh(); assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
 prepare_error = -ETIMEDOUT;
 assert(qcom_mhi_qrtr_pm_resume_early(&mdev.dev) == -ETIMEDOUT);
 assert(!prepared && !live && resets == 1);
 assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
 assert(resets == 1);
 prepare_error = 0;
 assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev)); stop();

 for (int mode = 0; mode < 2; mode++) {
  for (int i = 1; i <= 3; i++) {
   fresh(); assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
   if (mode) queue_fail = i; else alloc_fail = i;
   assert(qcom_mhi_qrtr_pm_resume_early(&mdev.dev) == (mode ? -EIO : -ENOMEM));
   assert(!prepared && !live && !owned_count && resets == 2);
   assert(!qcom_mhi_qrtr_pm_suspend_late(&mdev.dev));
   assert(resets == 2);
   alloc_fail = queue_fail = 0;
   assert(!qcom_mhi_qrtr_pm_resume_early(&mdev.dev)); stop();
  }
 }
 puts("PASS QRTR: no MMIO with PCIe off; paired PM teardown/restore; 100 cycles; aborts; prepare/allocation/queue errors and retries reclaim every buffer");
}
