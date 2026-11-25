#include "frame_codec.h"

#include <string.h>
#include "crc.h"

static void write_u16_le(uint8_t *dst, uint16_t val)
{
    dst[0] = (uint8_t)(val & 0xFFU);
    dst[1] = (uint8_t)((val >> 8) & 0xFFU);
}

size_t frame_encode(uint8_t type,
                    uint16_t seq,
                    const uint8_t *payload,
                    uint16_t length,
                    uint8_t *out_buf,
                    size_t out_cap)
{
    uint16_t crc;
    size_t total;

    if (out_buf == NULL || length > EFUSE_FRAME_MAX_PAYLOAD) {
        return 0U;
    }
    if (length > 0U && payload == NULL) {
        return 0U;
    }
    total = FRAME_HEADER_BYTES + (size_t)length + FRAME_TRAILER_BYTES;
    if (out_cap < total) {
        return 0U;
    }

    out_buf[0] = FRAME_SYNC_0;
    out_buf[1] = FRAME_SYNC_1;
    out_buf[2] = type;
    write_u16_le(&out_buf[3], seq);
    write_u16_le(&out_buf[5], length);
    if (length > 0U) {
        memcpy(&out_buf[7], payload, length);
    }

    /* CRC16 covers type + seq + len + payload */
    crc = efuse_crc16_ccitt(0xFFFFU, &out_buf[2], 5U + (size_t)length);
    write_u16_le(&out_buf[7U + length], crc);
    return total;
}

void frame_parser_init(FrameParser *parser)
{
    if (parser == NULL) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
    parser->state = FP_SYNC_0;
}

FrameParseStatus frame_parser_feed(FrameParser *parser, uint8_t byte)
{
    if (parser == NULL) {
        return FRAME_PARSE_NONE;
    }

    switch (parser->state) {
    case FP_SYNC_0:
        if (byte == FRAME_SYNC_0) {
            parser->state = FP_SYNC_1;
        }
        return FRAME_PARSE_NONE;

    case FP_SYNC_1:
        if (byte == FRAME_SYNC_1) {
            parser->state = FP_TYPE;
        } else if (byte == FRAME_SYNC_0) {
            parser->state = FP_SYNC_1;
        } else {
            parser->state = FP_SYNC_0;
        }
        return FRAME_PARSE_NONE;

    case FP_TYPE:
        parser->packet.type = byte;
        parser->calc_crc16 = efuse_crc16_ccitt(0xFFFFU, &byte, 1U);
        parser->state = FP_SEQ_LO;
        return FRAME_PARSE_NONE;

    case FP_SEQ_LO:
        parser->packet.seq = byte;
        parser->calc_crc16 = efuse_crc16_ccitt(parser->calc_crc16, &byte, 1U);
        parser->state = FP_SEQ_HI;
        return FRAME_PARSE_NONE;

    case FP_SEQ_HI:
        parser->packet.seq |= (uint16_t)((uint16_t)byte << 8);
        parser->calc_crc16 = efuse_crc16_ccitt(parser->calc_crc16, &byte, 1U);
        parser->state = FP_LEN_LO;
        return FRAME_PARSE_NONE;

    case FP_LEN_LO:
        parser->packet.length = byte;
        parser->calc_crc16 = efuse_crc16_ccitt(parser->calc_crc16, &byte, 1U);
        parser->state = FP_LEN_HI;
        return FRAME_PARSE_NONE;

    case FP_LEN_HI:
        parser->packet.length |= (uint16_t)((uint16_t)byte << 8);
        parser->calc_crc16 = efuse_crc16_ccitt(parser->calc_crc16, &byte, 1U);
        if (parser->packet.length > EFUSE_FRAME_MAX_PAYLOAD) {
            parser->state = FP_SYNC_0;
            return FRAME_PARSE_BAD_LENGTH;
        }
        parser->index = 0U;
        parser->state = (parser->packet.length == 0U) ? FP_CRC_LO : FP_PAYLOAD;
        return FRAME_PARSE_NONE;

    case FP_PAYLOAD:
        parser->packet.payload[parser->index++] = byte;
        parser->calc_crc16 = efuse_crc16_ccitt(parser->calc_crc16, &byte, 1U);
        if (parser->index == parser->packet.length) {
            parser->state = FP_CRC_LO;
        }
        return FRAME_PARSE_NONE;

    case FP_CRC_LO:
        parser->rx_crc16 = byte;
        parser->state = FP_CRC_HI;
        return FRAME_PARSE_NONE;

    case FP_CRC_HI:
        parser->rx_crc16 |= (uint16_t)((uint16_t)byte << 8);
        parser->state = FP_SYNC_0;
        if (parser->rx_crc16 == parser->calc_crc16) {
            return FRAME_PARSE_OK;
        }
        return FRAME_PARSE_BAD_CRC;

    default:
        parser->state = FP_SYNC_0;
        return FRAME_PARSE_NONE;
    }
}

FrameSeqStatus frame_check_sequence(uint16_t rx_seq, uint16_t expected_seq)
{
    if (rx_seq == expected_seq) {
        return FRAME_SEQ_OK;
    }
    if (expected_seq > 0U && rx_seq == (uint16_t)(expected_seq - 1U)) {
        return FRAME_SEQ_DUPLICATE;
    }
    return FRAME_SEQ_OUT_OF_ORDER;
}
