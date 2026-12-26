/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
#define MR_EXTRA_PROPERTIES 5U
#define READ_ONCE(x) (x)
#define mca_log_info(...) do { } while (0)
#define mca_log_err(...) do { } while (0)
#define guard(type) (void)
struct adsp_pd_protocol { int verify_process, verify_lock; unsigned state_epoch; };
/* DRIVER TYPES */
static u32 response;
static int read_error, last_read, last_write, writes;
static int adsp_pd_read_prop(int property, void *buffer, size_t size)
{
    assert(size == sizeof(response));
    last_read = property;
    if (!read_error) memcpy(buffer, &response, size);
    return read_error;
}
static int adsp_pd_write_prop(int property, void *buffer, size_t size)
{
    assert(size == sizeof(u32) && buffer);
    last_write = property; writes++;
    return 0;
}
/* DRIVER FUNCTIONS */
int main(void)
{
    unsigned current = 0, voltage = 0, apdo = 0;
    struct adsp_pd_protocol pd = {0};
    response = 3000;
    assert(!adsp_pd_protocol_get_pps_max_cur(&current, &pd));
    assert(current == 3000 && last_read == 0x21016);
    assert(mr_extra_properties[2] == (u32)last_read);
    assert(mr_extra_property_allowed(last_read));
    response = 45;
    assert(!adsp_pd_protocol_get_pps_apdo_max(&apdo, &pd));
    assert(apdo == 45 && last_read == 0x21017);
    assert(mr_extra_properties[3] == (u32)last_read);
    response = (450U << 16) | 40U;
    assert(!adsp_pd_protocol_get_pps_status(&voltage, &current, &pd));
    assert(voltage == 9000 && current == 2000 && last_read == 0x2101c);
    assert(mr_extra_properties[4] == (u32)last_read);
    assert(!writes);
    read_error = -ETIMEDOUT;
    assert(adsp_pd_protocol_get_pps_status(&voltage, &current, &pd) == -ETIMEDOUT);
    assert(voltage == 9000 && current == 2000);
    assert(!adsp_pd_protocol_set_fixed_pd_volt(9000, &pd));
    assert(writes == 1 && last_write == 0x2101b);
    pd.verify_process = 1;
    assert(!adsp_pd_protocol_set_fixed_pd_volt(5000, &pd));
    assert(writes == 1);
    assert(!mr_extra_property_allowed(last_write));
    assert(!mr_extra_property_allowed(PD_PROP_SELECT_PPS_PDO));
    assert(!mr_extra_property_allowed(PD_PROP_VDM_STATE));
    assert(PD_PROP_SELECT_PPS_PDO == 0x2101a && PD_PROP_FIXED_PD_VOLT == 0x2101b);
    assert(mr_extra_properties[0] == 0x2002);
    assert(mr_extra_properties[1] == 0x21018 && PD_PROP_TYPEC_MODE == 0x21018);
    assert(!mr_extra_property_allowed(0x2029)); /* EU_MODEL */
    assert(!mr_extra_property_allowed(0x202a)); /* Multi-word AICL */
    assert(!mr_extra_property_allowed(0x21014)); /* PDO array */
    assert(!mr_extra_property_allowed(0x2101b));
    for (unsigned i = 0; i < MR_EXTRA_PROPERTIES; i++)
        for (unsigned j = i + 1; j < MR_EXTRA_PROPERTIES; j++)
            assert(mr_extra_properties[i] != mr_extra_properties[j]);
    puts("PASS PPS telemetry matches native GET properties, excludes fixed-voltage/PPS selectors and preserves outputs on failed status reads");
}
