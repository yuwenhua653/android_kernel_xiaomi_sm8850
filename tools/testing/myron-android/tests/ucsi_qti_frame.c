/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define UCSI_VERSION_1_0 0x0100
#define UCSI_VERSION_1_2 0x0120
#define UCSI_VERSION_2_0 0x0200
#define UCSI_VERSION_2_1 0x0210
static u16 get_unaligned_le16(const u8 *p) { return p[0] | (u16)p[1] << 8; }
static u32 get_unaligned_le32(const u8 *p) { return get_unaligned_le16(p) | (u32)get_unaligned_le16(p+2) << 16; }
#include "ucsi_qti_frame.h"

int main(void)
{
    size_t decoded = 0;
    u8 frame[QTI_UCSI_HEADER_SIZE + QTI_UCSI_V2_SIZE + QTI_UCSI_STATUS_SIZE] = {0};
    const size_t v1 = QTI_UCSI_HEADER_SIZE + QTI_UCSI_V1_SIZE + QTI_UCSI_STATUS_SIZE;
    frame[QTI_UCSI_HEADER_SIZE] = 0x20;
    frame[QTI_UCSI_HEADER_SIZE + 1] = 1;
    assert(qti_ucsi_decode_read(frame, v1, 0, &decoded) == 0 && decoded == 48);
    assert(qti_ucsi_decode_read(frame, v1, 48, &decoded) == 0);
    frame[v1 - 4] = 1;
    assert(qti_ucsi_decode_read(frame, v1, 48, &decoded) == -EREMOTEIO);
    frame[v1 - 4] = 0;
    assert(qti_ucsi_decode_read(frame, v1, 528, &decoded) == -EPROTO);
    frame[QTI_UCSI_HEADER_SIZE] = 0x10;
    frame[QTI_UCSI_HEADER_SIZE + 1] = 2;
    assert(qti_ucsi_decode_read(frame, sizeof(frame), 0, &decoded) == 0 && decoded == 528);
    assert(qti_ucsi_decode_read(frame, sizeof(frame), 528, &decoded) == 0);
    frame[sizeof(frame) - 4] = 2;
    assert(qti_ucsi_decode_read(frame, sizeof(frame), 528, &decoded) == -EREMOTEIO);
    frame[sizeof(frame) - 4] = 0;
    assert(qti_ucsi_decode_read(frame, v1, 0, &decoded) == -EPROTO);
    assert(qti_ucsi_decode_read(frame, 0, 0, &decoded) == -EPROTO);
    assert(qti_ucsi_buf_size(0) == 0);
    puts("PASS UCSI 1.2/2.1 wire size, response status and version negotiation");
}
