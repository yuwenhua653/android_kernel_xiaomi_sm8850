#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <errno.h>
#include <limits.h>
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_info_ratelimited(...) ((void)0)
#define CONFIG_QCOM_MYRON_CDSP_DIAGNOSTIC_HOLD 0
#define IS_ENABLED(x) (x)
#define dev_err_probe(d,r,...) (r)
#define msecs_to_jiffies(t) (t)
struct firmware { int image; };
struct meta { bool owned; };
struct qcom_q6v5 { bool running, handed; };
struct qcom_pas {
    struct qcom_q6v5 q6v5;
    const struct firmware *firmware;
    struct meta pas_metadata, dtb_pas_metadata;
    bool main_active, dtb_active, decrypt_shutdown;
    int pas_id, dtb_pas_id, lite_pas_id, lite_dtb_pas_id;
    int proxy_pd_count, canoe_rails, smem_host_id;
    int *xo, *aggre2_clk, *cx_supply, *px_supply;
    void *dev, *crypto, *proxy_pds, *sysmon;
    const char *dtb_firmware_name, *info_name;
    unsigned long mem_phys, dtb_mem_phys, mem_size, dtb_mem_size, mem_reloc, dtb_mem_reloc;
    void *mem_region, *dtb_mem_region;
};
struct rproc { struct qcom_pas *priv; const char *firmware; };
enum stage { OK, REQUEST, DTB_INIT, DTB_LOAD, RAILS, PREP, PD, XO, AGGRE, CX, PX,
             DTB_AUTH, MAIN_INIT, MAIN_LOAD, MAIN_AUTH, WAIT };
static enum stage fail;
static bool handover_at_wait;
static int fail_shutdown, seq[12], nseq, references, rails, pds, irqs, clocks[4], assigned;
static struct qcom_pas pas;
static struct rproc rp;
static struct firmware dtb = {36}, main_fw = {1};
static bool startup_vote;
static void qcom_pas_handover(struct qcom_q6v5 *q);
static int request_firmware(const struct firmware **out, const char *name, void *dev)
{
    if (fail == REQUEST) return -ENOENT;
    *out = &dtb; references++; return 0;
}
static void release_firmware(const struct firmware *fw) { assert(fw == &dtb && references == 1); references--; }
static int canoe_mdt_init(struct qcom_pas *p, const struct firmware *fw, const char *name,
                          int id, unsigned long addr, struct meta *m)
{
    assert(fw && fw->image == id && !m->owned);
    if (fail == (id == dtb.image ? DTB_INIT : MAIN_INIT)) return -ENOMEM;
    m->owned = true; return 0;
}
static int qcom_mdt_load_no_init(void *dev, const struct firmware *fw, const char *name,
                                 void *region, unsigned long phys, size_t size, unsigned long *reloc)
{ return fail == (fw->image == dtb.image ? DTB_LOAD : MAIN_LOAD) ? -EIO : 0; }
static void canoe_release_metadata(struct qcom_pas *p, struct meta *m) { m->owned = false; }
static int qcom_scm_pas_auth_and_reset(int id) { return fail == (id == dtb.image ? DTB_AUTH : MAIN_AUTH) ? -EACCES : 0; }
static int qcom_scm_pas_shutdown(int id) { assert(nseq < 12); seq[nseq++] = id; return fail_shutdown == id ? -EBUSY : 0; }
static int qcom_pas_shutdown_poll_decrypt(struct qcom_pas *p) { return qcom_scm_pas_shutdown(p->pas_id); }
static int canoe_enable_rails(struct qcom_pas *p) { if (fail == RAILS) return -EIO; assert(!rails); rails++; return 0; }
static void canoe_drop_rails(struct qcom_pas *p) { assert(rails == 1); rails--; }
static int qcom_q6v5_prepare(struct qcom_q6v5 *q) { if (fail == PREP) return -EIO; assert(!irqs); irqs++; q->running = true; q->handed = false; return 0; }
static int qcom_q6v5_unprepare(struct qcom_q6v5 *q) { assert(irqs == 1); irqs--; return !q->handed; }
static int qcom_pas_pds_enable(struct qcom_pas *p,void *ds,int count) { if (fail == PD) return -EIO; assert(!pds); pds++; return 0; }
static void qcom_pas_pds_disable(struct qcom_pas *p,void *ds,int count) { assert(pds == 1); pds--; }
static int clk_prepare_enable(int *c) { if (fail == XO + (c - clocks)) return -EIO; assert(!*c); (*c)++; return 0; }
static void clk_disable_unprepare(int *c) { assert(*c == 1); (*c)--; }
#define regulator_enable(c) clk_prepare_enable(c)
#define regulator_disable(c) clk_disable_unprepare(c)
static int qcom_q6v5_wait_for_start(struct qcom_q6v5 *q, int ms)
{
    assert(ms == 5000 && startup_vote == (pas.pas_id == 18));
    if (handover_at_wait) { qcom_pas_handover(q); q->handed = true; }
    return fail == WAIT ? -ETIMEDOUT : 0;
}
static int qcom_q6v5_request_stop(struct qcom_q6v5 *q,void *mon) { q->running = false; return 0; }
#define qcom_pil_info_store(...) ((void)0)
static int icc_set_bw(void *path, unsigned a, unsigned b)
{
    assert(!a && (!b || b == UINT_MAX));
    startup_vote = !!b;
    return 0;
}
static int qcom_pas_assign_memory_region(struct qcom_pas *p) { assert(!assigned); assigned++; return 0; }
static void qcom_pas_unassign_memory_region(struct qcom_pas *p) { assert(assigned == 1); assigned--; }
static int qcom_smem_bust_hwspin_lock_by_host(int id) { return 0; }
/* DRIVER FUNCTIONS */
static void reset(enum stage f)
{
    memset(&pas, 0, sizeof(pas));
    rp = (struct rproc){&pas, main_fw.image == 18 ? "cdsp.mdt" : "adsp.mdt"};
    pas.dtb_firmware_name = main_fw.image == 18 ? "cdsp_dtb.mdt" : "adsp_dtb.mdt";
    pas.pas_id = main_fw.image; pas.dtb_pas_id = dtb.image;
    pas.canoe_rails = main_fw.image == 18 ? 3 : 2;
    pas.smem_host_id = main_fw.image == 18 ? 5 : 2;
    pas.xo = &clocks[0]; pas.aggre2_clk = &clocks[1]; pas.cx_supply = &clocks[2]; pas.px_supply = &clocks[3];
    fail = f; fail_shutdown = nseq = 0; handover_at_wait = false;
    assert(qcom_pas_prepare(&rp) == 0);
}
static void clean(void)
{
    assert(qcom_pas_unprepare(&rp) == 0);
    assert(!assigned && !references && !rails && !pds && !irqs && !startup_vote);
    for (unsigned i = 0; i < 4; ++i) assert(!clocks[i]);
    assert(!pas.main_active && !pas.dtb_active && !pas.pas_metadata.owned &&
           !pas.dtb_pas_metadata.owned && !pas.firmware);
}
int main(void)
{
    for (enum stage f = REQUEST; f <= WAIT; ++f) {
        reset(f);
        int rc = qcom_pas_load(&rp, &main_fw);
        if (!rc) rc = qcom_pas_start(&rp);
        assert(rc < 0);
        if (f <= DTB_AUTH) assert(!nseq);
        else if (f < WAIT) assert(nseq == 1 && seq[0] == 36);
        else assert(rc == -ETIMEDOUT && nseq == 2 && seq[0] == 1 && seq[1] == 36);
        clean();
    }
    for (int handed = 0; handed < 2; ++handed) {
        reset(OK); handover_at_wait = handed;
        assert(!qcom_pas_load(&rp,&main_fw) && !qcom_pas_start(&rp));
        assert(!qcom_pas_stop(&rp) && nseq == 2 && seq[0] == 1 && seq[1] == 36);
        clean();
        reset(WAIT); handover_at_wait = handed;
        assert(!qcom_pas_load(&rp,&main_fw) && qcom_pas_start(&rp) == -ETIMEDOUT);
        clean();
    }
    for (int image = 0; image < 2; ++image) {
        int id = image ? 36 : 1;
        reset(WAIT); fail_shutdown = id;
        assert(!qcom_pas_load(&rp,&main_fw) && qcom_pas_start(&rp) == -ETIMEDOUT);
        assert(qcom_pas_unprepare(&rp) == -EBUSY && qcom_pas_prepare(&rp) == -EBUSY);
        assert(pas.dtb_active && irqs == 1 && assigned && pas.dtb_pas_metadata.owned);
        assert(qcom_pas_load(&rp,&main_fw) == -EBUSY);
        fail_shutdown = 0; fail = OK;
        assert(!qcom_pas_prepare(&rp) && !qcom_pas_load(&rp,&main_fw) && !qcom_pas_start(&rp));
        assert(!qcom_pas_stop(&rp));
        clean();
        reset(OK);
        assert(!qcom_pas_load(&rp,&main_fw) && !qcom_pas_start(&rp));
        fail_shutdown = id;
        assert(qcom_pas_stop(&rp) == -EBUSY && pas.dtb_active);
        fail_shutdown = 0;
        assert(!qcom_pas_stop(&rp));
        clean();
    }
    reset(OK); pas.dtb_pas_id = 0;
    assert(!qcom_pas_load(&rp,&main_fw) && !qcom_pas_start(&rp) && !qcom_pas_stop(&rp));
    assert(nseq == 1 && seq[0] == 1); clean();
    main_fw.image = 18;
    dtb.image = 0x25;
    for (int handed = 0; handed < 2; handed++) {
        for (enum stage f = OK; f <= WAIT; ++f) {
            reset(f);
            assert(startup_vote);
            handover_at_wait = handed;
            int rc = qcom_pas_load(&rp, &main_fw);
            if (!rc) rc = qcom_pas_start(&rp);
            if (f == OK) {
                assert(!rc && !startup_vote);
                assert(!qcom_pas_stop(&rp));
            } else {
                assert(rc < 0);
                if (f == WAIT) assert(rc == -ETIMEDOUT && !startup_vote);
            }
            if (f == OK || f == WAIT)
                assert(nseq == 2 && seq[0] == 18 && seq[1] == 0x25);
            else if (f <= DTB_AUTH)
                assert(!nseq);
            else
                assert(nseq == 1 && seq[0] == 0x25);
            clean();
        }
    }
    puts("PASS Canoe CDSP: firmware stages, READY vote ordering, timeout and cleanup");
    puts("PASS PAS: staged load/start failures, both handover orders, refused shutdown/retry, DTB-less device");
}
