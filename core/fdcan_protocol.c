#include "fdcan_protocol.h"

#include <stddef.h>
#include <string.h>

void fdcan_encode_telemetry(const PduSnapshot *snap, uint8_t out[8])
{
    uint16_t itot_clamped;

    if (snap == NULL || out == NULL) {
        return;
    }
    itot_clamped = (snap->total_current_ma > 65535UL) ? 65535U : (uint16_t)snap->total_current_ma;
    out[0] = (uint8_t)snap->state;
    out[1] = (uint8_t)snap->fault;
    out[2] = snap->channel_mask;
    out[3] = (uint8_t)((snap->all_outputs_safe ? 1U : 0U) | (snap->estop_active ? 2U : 0U));
    out[4] = (uint8_t)(snap->vbus_mv & 0xFFU);
    out[5] = (uint8_t)((snap->vbus_mv >> 8) & 0xFFU);
    out[6] = (uint8_t)(itot_clamped & 0xFFU);
    out[7] = (uint8_t)((itot_clamped >> 8) & 0xFFU);
}

uint8_t fdcan_decode_command(uint32_t can_id,
                             const uint8_t *data,
                             uint8_t len,
                             PduEvent *out_evt)
{
    uint8_t xor_sum;

    if (can_id != FDCAN_ID_COMMAND || data == NULL || len != 4U || out_evt == NULL) {
        return 0U;
    }

    xor_sum = (uint8_t)(data[0] ^ data[1] ^ data[2]);
    if (xor_sum != data[3]) {
        return 0U;
    }

    memset(out_evt, 0, sizeof(*out_evt));
    switch (data[0]) {
    case FDCAN_CMD_POWER_ON:
        out_evt->type = PDU_EVT_POWER_ON;
        return 1U;
    case FDCAN_CMD_POWER_OFF:
        out_evt->type = PDU_EVT_POWER_OFF;
        return 1U;
    case FDCAN_CMD_CHANNEL_SET:
        if (data[1] >= EFUSE_CHANNEL_COUNT) {
            return 0U;
        }
        out_evt->type = PDU_EVT_CHANNEL_CMD;
        out_evt->channel = data[1];
        out_evt->arg = data[2] != 0U ? 1U : 0U;
        return 1U;
    case FDCAN_CMD_CLEAR_FAULTS:
        out_evt->type = PDU_EVT_CLEAR_FAULTS;
        return 1U;
    default:
        return 0U;
    }
}
