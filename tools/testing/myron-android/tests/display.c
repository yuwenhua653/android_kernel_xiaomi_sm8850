#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef int64_t ktime_t;
struct drm_connector { void *state; };
struct interface { struct { unsigned long features; } *cap; };
struct sde_encoder_phys { struct drm_connector *connector; struct interface *hw_intf; u64 last_vsync_timestamp; };
struct msm_mode_info { unsigned avr_step_fps; };
struct sde_kms { struct { unsigned long features; } *catalog; };
struct sde_encoder_virt {
    int base;
    struct sde_encoder_phys *cur_master;
    struct msm_mode_info mode_info;
    struct { struct { bool arp_support, video_psr_support; } vrr_caps; } disp_info;
};
static struct sde_kms kms;
static unsigned fps_value, calls;
static u64 expected_present, sleep_min, sleep_max;
#define NSEC_PER_SEC 1000000000LL
#define NSEC_PER_MSEC 1000000
#define USEC_PER_MSEC 1000
#define DEFAULT_MIN_FPS 10
#define EPT_BACKOFF_THRESHOLD (3 * NSEC_PER_MSEC)
#define MAX_EPT_TIMEOUT_US 10000000ULL
#define CONNECTOR_PROP_EPT 1
#define CONNECTOR_PROP_QSYNC_MODE 2
#define DIV_ROUND_UP(n, d) (((n) + (d) - 1) / (d))
#define min(a,b) ((a) < (b) ? (a) : (b))
#define min_t(t,a,b) min((t)(a), (t)(b))
#define ktime_get_ns() 100000000LL
#define sde_encoder_get_kms(e) (&kms)
#define sde_encoder_get_fps(e) fps_value
#define sde_connector_get_property(s, p) ((p) == CONNECTOR_PROP_EPT ? expected_present : 0)
#define sde_encoder_check_curr_mode(...) false
#define _sde_encoder_get_qsync_fps_callback(...) ((void)0)
#define test_bit(...) false
#define SDE_DEBUG(...) ((void)0)
#define SDE_EVT32(...) ((void)0)
#define pr_err_ratelimited(...) ((void)0)
#define SDE_ATRACE_BEGIN(...) ((void)0)
#define SDE_ATRACE_END(...) ((void)0)
#define snprintf(...) ((void)0)
static void usleep_range(u64 low, u64 high)
{
    assert(low <= high);
    calls++;
    sleep_min = low;
    sleep_max = high;
}
/* DRIVER FUNCTIONS */
int main(void)
{
    struct drm_connector connector = {0};
    struct sde_encoder_phys phys = {.connector = &connector};
    struct sde_encoder_virt enc = {.cur_master = &phys};
    const struct { long us; unsigned fps, calls; u64 low, high; } cases[] = {
        {-1, 60, 0, 0, 0}, {0, 60, 0, 0, 0}, {1, 60, 1, 0, 1},
        {999, 120, 1, 0, 999}, {1000, 60, 1, 0, 1000},
        {1001, 60, 1, 1, 1001}, {16667, 60, 1, 15667, 16667},
        {10000000, 60, 1, 9999000, 10000000}, {10000001, 60, 0, 0, 0},
        {16667, 0, 0, 0, 0},
    };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); i++) {
        expected_present = ktime_get_ns() + EPT_BACKOFF_THRESHOLD + cases[i].us * 1000;
        fps_value = cases[i].fps;
        calls = sleep_min = sleep_max = 0;
        _sde_encoder_delay_kickoff_processing(&enc);
        assert(calls == cases[i].calls && sleep_min == cases[i].low && sleep_max == cases[i].high);
    }
    puts("PASS display: 10 cases including expired deadlines, short windows, limits and zero refresh rate");
}
