#ifndef EFUSE_FDCAN_PROTOCOL_H
#define EFUSE_FDCAN_PROTOCOL_H

#include <stdint.h>
#include "pdu_controller.h"

#define FDCAN_ID_TELEMETRY  0x101UL
#define FDCAN_ID_COMMAND    0x201UL

typedef enum {
    FDCAN_CMD_POWER_ON     = 1U,
    FDCAN_CMD_POWER_OFF    = 2U,
    FDCAN_CMD_CHANNEL_SET  = 3U,
    FDCAN_CMD_CLEAR_FAULTS = 4U
} FdcanCmdCode;

void fdcan_encode_telemetry(const PduSnapshot *snap, uint8_t out[8]);

/* Returns 1 on valid command frame, 0 if invalid ID/length/checksum/payload. */
uint8_t fdcan_decode_command(uint32_t can_id,
                             const uint8_t *data,
                             uint8_t len,
                             PduEvent *out_evt);

#endif /* EFUSE_FDCAN_PROTOCOL_H */
