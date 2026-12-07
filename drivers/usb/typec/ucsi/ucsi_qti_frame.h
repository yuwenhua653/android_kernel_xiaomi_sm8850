/* SPDX-License-Identifier: GPL-2.0-only */
/* The vendor PMIC service uses one full UCSI buffer followed by its status. */
#ifndef __UCSI_QTI_FRAME_H
#define __UCSI_QTI_FRAME_H

#define QTI_UCSI_OWNER 32779U
#define QTI_UCSI_READ 0x11U
#define QTI_UCSI_WRITE 0x12U
#define QTI_UCSI_NOTIFY 0x13U
#define QTI_UCSI_HEADER_SIZE 12U
#define QTI_UCSI_STATUS_SIZE 4U
#define QTI_UCSI_V1_SIZE 48U
#define QTI_UCSI_V2_SIZE 528U

static inline size_t qti_ucsi_buf_size(u16 version)
{
	if (version >= UCSI_VERSION_1_0 && version <= UCSI_VERSION_1_2)
		return QTI_UCSI_V1_SIZE;
	if (version >= UCSI_VERSION_2_0 && version <= UCSI_VERSION_2_1)
		return QTI_UCSI_V2_SIZE;
	return 0;
}

/* Validate the returned version, frame size and actual trailing status. */
static inline int qti_ucsi_decode_read(const u8 *frame, size_t len,
				       size_t expected, size_t *payload_size)
{
	size_t payload;

	if (len != QTI_UCSI_HEADER_SIZE + QTI_UCSI_V1_SIZE + QTI_UCSI_STATUS_SIZE &&
	    len != QTI_UCSI_HEADER_SIZE + QTI_UCSI_V2_SIZE + QTI_UCSI_STATUS_SIZE)
		return -EPROTO;
	payload = len - QTI_UCSI_HEADER_SIZE - QTI_UCSI_STATUS_SIZE;
	if (expected && expected != payload)
		return -EPROTO;
	if (get_unaligned_le32(frame + QTI_UCSI_HEADER_SIZE + payload))
		return -EREMOTEIO;
	if (qti_ucsi_buf_size(get_unaligned_le16(frame + QTI_UCSI_HEADER_SIZE)) != payload)
		return -EPROTO;
	*payload_size = payload;
	return 0;
}

#endif
