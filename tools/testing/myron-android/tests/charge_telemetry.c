/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define __packed __attribute__((packed))
#define MR_OWNER 0x800aU
#define MR_TYPE 1U
#define MR_READ 1U
#define MR_PROPERTIES 6U
#define MR_EXTRA_PROPERTIES 5U
#define spin_lock_irqsave(lock, flags) do { (void)(lock); (flags) = 0; } while (0)
#define spin_unlock_irqrestore(lock, flags) do { (void)(lock); (void)(flags); } while (0)
static void complete(unsigned *ack) { ++*ack; }
struct pmic_glink_hdr { u32 owner, type, opcode; };
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
       POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
       POWER_SUPPLY_STATUS_FULL };
/* DRIVER TYPES */
struct mr_device {
    unsigned lock, ack;
    bool stopping, pending, pending_response_seen, firmware_reply_seen;
    u32 pending_property, pending_seq, pending_remote_status, pending_raw;
    int pending_error;
};
/* DRIVER FUNCTIONS */

int main(void)
{
    struct mr_device m = { .pending = true, .pending_property = mr_properties[0], .pending_seq = 42 };
    struct mr_response msg = { .hdr = { MR_OWNER, MR_TYPE, MR_READ }, .property = mr_properties[0], .seq = 42 };
    u32 raw = 1;
    memcpy(msg.data, &raw, sizeof(raw));
    assert(mr_property_allowed(mr_properties[0]));
    assert(!mr_property_allowed(0));
    assert(mr_extra_property_allowed(mr_extra_properties[0]));
    assert(mr_receive(&m, &msg, sizeof(msg)) == 0);
    assert(m.ack == 1 && !m.pending && m.pending_raw == 1 && !m.pending_error);
    m.pending = true;
    m.pending_seq = 43;
    assert(mr_receive(&m, &msg, sizeof(msg)) == 0);
    assert(m.ack == 1 && m.pending);
    msg.seq = 43;
    msg.remote_status = 1;
    mr_receive(&m, &msg, sizeof(msg));
    assert(m.ack == 2 && !m.pending && m.pending_error == -EREMOTEIO);
    assert(mr_status(1, 1) == POWER_SUPPLY_STATUS_CHARGING);
    assert(mr_status(1, 5) == POWER_SUPPLY_STATUS_FULL);
    assert(mr_status(1, 7) == POWER_SUPPLY_STATUS_NOT_CHARGING);
    assert(mr_status(0, 6) == POWER_SUPPLY_STATUS_DISCHARGING);
    assert(mr_status(0, 3) == POWER_SUPPLY_STATUS_UNKNOWN);
    assert(mr_status(1, 0) == POWER_SUPPLY_STATUS_UNKNOWN);
    puts("PASS MCA observed GET response, matching request sequence, remote error and actual charging status");
}
