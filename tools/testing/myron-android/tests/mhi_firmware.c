// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
struct device { int unused; };
struct mhi_device { struct device dev; };
struct image_info { size_t size; };
struct firmware { size_t size; const u8 *data; };
enum mhi_fw_load_type { MHI_FW_LOAD_FBC, MHI_FW_LOAD_BHI, MHI_FW_LOAD_BHIE };
enum mhi_pm_state { MHI_PM_OK, MHI_PM_FW_DL_ERR };
enum { MHI_EE_PBL, MHI_EE_EDL, MHI_STATE_RESET, BHI_SERIALNU };
struct mhi_controller {
	struct mhi_device *mhi_dev;
	const char *fw_image, *edl_image;
	const u8 *fw_data;
	size_t fw_sz, sbl_size, seg_len;
	bool fbc_download, tme_supported_image;
	int pm_state, ee, dev_state, bhi, serial_number;
	struct image_info *fbc_image;
};
#define min(a, b) ((a) < (b) ? (a) : (b))
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define write_lock_irq(...) ((void)0)
#define write_unlock_irq(...) ((void)0)
#define wake_up_all(...) ((void)0)
#define MHI_PM_IN_ERROR_STATE(s) ((s) == MHI_PM_FW_DL_ERR)
#define MHI_FW_LOAD_CAPABLE(ee) (true)
#define mhi_read_reg(...) 0

static u8 blob[512 * 1024 + 31];
static struct firmware fw = { .data = blob };
static struct image_info image;
static const u8 *bhi, *bhie;
static size_t bhi_len, bhie_len;
static int releases, ready, ready_rc, allocations, frees;
static int request_firmware(const struct firmware **r, const char *n, struct device *d)
{ *r = &fw; return 0; }
static void release_firmware(const struct firmware *f) { releases += !!f; }
static int mhi_load_image_bhi(struct mhi_controller *c, const u8 *p, size_t n)
{ bhi = p; bhi_len = n; return 0; }
static int mhi_load_image_bhie(struct mhi_controller *c, const u8 *p, size_t n)
{ bhie = p; bhie_len = n; return 0; }
static int mhi_alloc_bhie_table(struct mhi_controller *c, struct image_info **i, size_t n)
{ *i = &image; image.size = n; allocations++; return 0; }
static void mhi_firmware_copy_bhie(struct mhi_controller *c, const u8 *p, size_t n,
				   struct image_info *i)
{
	assert(n == i->size && p >= blob && p + n <= blob + fw.size);
	bhie = p; bhie_len = n;
}
static void mhi_free_bhie_table(struct mhi_controller *c, struct image_info *i)
{ assert(i == &image); frees++; }
static int mhi_ready_state_transition(struct mhi_controller *c) { ready++; return ready_rc; }
static enum mhi_pm_state mhi_tryset_pm_state(struct mhi_controller *c, enum mhi_pm_state s)
{ c->pm_state = s; return s; }

/* DRIVER FUNCTIONS */

static struct mhi_controller controller(size_t len)
{
	static struct mhi_device device;
	fw.size = len;
	bhi = bhie = NULL;
	bhi_len = bhie_len = releases = allocations = frees = ready = ready_rc = 0;
	return (struct mhi_controller){ .mhi_dev = &device, .fw_image = "amss",
		.edl_image = "edl", .sbl_size = 512 * 1024, .seg_len = 512 * 1024,
		.fbc_download = true, .tme_supported_image = true };
}

int main(void)
{
	size_t prefix = 512 * 1024;
	struct mhi_controller c;
	for (int supplied = 0; supplied < 2; supplied++) {
		c = controller(sizeof(blob));
		if (supplied) { c.fw_image = NULL; c.fw_data = blob; c.fw_sz = fw.size; }
		mhi_fw_load_handler(&c);
		assert(bhi == blob && bhi_len == prefix && bhie == blob + prefix);
		assert(bhie_len == 31 && releases == !supplied && ready == 1 && allocations == 1);
	}
	for (size_t len = prefix - 1; len <= prefix + 1; len++) {
		c = controller(len);
		mhi_fw_load_handler(&c);
		if (len > prefix) {
			assert(bhie == blob + prefix && bhie_len == 1 && ready);
		} else {
			assert(c.pm_state == MHI_PM_FW_DL_ERR && !bhi && !allocations && !ready);
		}
		assert(releases == 1);
	}
	c = controller(sizeof(blob));
	c.tme_supported_image = false;
	mhi_fw_load_handler(&c);
	assert(bhi_len == prefix && bhie == blob && bhie_len == fw.size);
	c = controller(31);
	c.ee = MHI_EE_EDL;
	mhi_fw_load_handler(&c);
	assert(bhi == blob && bhi_len == 31 && !bhie && ready && releases == 1);
	c = controller(31);
	c.edl_image = NULL; c.ee = MHI_EE_EDL; c.fw_data = blob; c.fw_sz = 31;
	mhi_fw_load_handler(&c);
	assert(bhi_len == 31 && !bhie && ready && !releases);
	c = controller(31);
	c.fbc_download = false;
	mhi_fw_load_handler(&c);
	assert(!bhi && bhie == blob && bhie_len == 31 && ready);
	c = controller(31);
	c.fbc_download = false; c.seg_len = 0;
	mhi_fw_load_handler(&c);
	assert(bhi == blob && bhi_len == 31 && !bhie && ready);
	c = controller(sizeof(blob));
	ready_rc = -1;
	mhi_fw_load_handler(&c);
	assert(c.pm_state == MHI_PM_FW_DL_ERR && !c.fbc_image && frees == 1 && releases == 1);
	puts("PASS MHI BHI/BHIE split, bounds, firmware ownership, legacy/EDL and unwind");
}
