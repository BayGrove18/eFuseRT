#ifndef EFUSE_FRAME_CODEC_H
#define EFUSE_FRAME_CODEC_H

#include <stddef.h>
#include <stdint.h>
#include "efuse_config.h"

#define FRAME_SYNC_0        0xA5U
#define FRAME_SYNC_1        0x5AU
#define FRAME_HEADER_BYTES  7U  /* A5 5A | type:1 | seq:2 | len:2 */
#define FRAME_TRAILER_BYTES 2U  /* crc16:2 */
#define FRAME_MAX_ENCODED   (FRAME_HEADER_BYTES + EFUSE_FRAME_MAX_PAYLOAD + FRAME_TRAILER_BYTES)

typedef enum {
    FRAME_TYPE_BEGIN  = 0x01U,
    FRAME_TYPE_DATA   = 0x02U,
    FRAME_TYPE_FINISH = 0x03U,
    FRAME_TYPE_ABORT  = 0x04U,
    FRAME_TYPE_ACK    = 0x81U,
    FRAME_TYPE_NACK   = 0x82U
} FrameType;

typedef enum {
    FRAME_PARSE_NONE = 0,
    FRAME_PARSE_OK,
    FRAME_PARSE_BAD_CRC,
    FRAME_PARSE_BAD_LENGTH
} FrameParseStatus;

typedef enum {
    FRAME_SEQ_OK = 0,
    FRAME_SEQ_DUPLICATE,
    FRAME_SEQ_OUT_OF_ORDER
} FrameSeqStatus;

typedef struct {
    uint16_t seq;
    uint16_t length;
    uint8_t  type;
    uint8_t  reserved[3];
    uint8_t  payload[EFUSE_FRAME_MAX_PAYLOAD];
} FramePacket;

typedef enum {
    FP_SYNC_0 = 0,
    FP_SYNC_1,
    FP_TYPE,
    FP_SEQ_LO,
    FP_SEQ_HI,
    FP_LEN_LO,
    FP_LEN_HI,
    FP_PAYLOAD,
    FP_CRC_LO,
    FP_CRC_HI
} FrameParserState;

typedef struct {
    FrameParserState state;
    FramePacket packet;
    uint16_t index;
    uint16_t calc_crc16;
    uint16_t rx_crc16;
} FrameParser;

size_t frame_encode(uint8_t type,
                    uint16_t seq,
                    const uint8_t *payload,
                    uint16_t length,
                    uint8_t *out_buf,
                    size_t out_cap);

void frame_parser_init(FrameParser *parser);
FrameParseStatus frame_parser_feed(FrameParser *parser, uint8_t byte);
FrameSeqStatus frame_check_sequence(uint16_t rx_seq, uint16_t expected_seq);

#endif /* EFUSE_FRAME_CODEC_H */
