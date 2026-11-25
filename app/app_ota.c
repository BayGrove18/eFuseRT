#include "app_ota.h"

#include <string.h>
#include "app_power.h"
#include "efuse_config.h"
#include "frame_codec.h"
#include "hal_board.h"
#include "image_contract.h"

static uint8_t spsc_storage[EFUSE_SPSC_RING_CAPACITY];
static RingBuffer spsc_rx_ring;
static FrameParser frame_parser;

static const BootStorageOps *ota_ops;
static SupervisorLogic *ota_sup;
static uint8_t ota_sup_id;
static OtaSafeStopRequestFn ota_safe_cb;

static struct {
    uint8_t  active;
    uint8_t  verified;
    uint8_t  slot;
    uint16_t expected_seq;
    uint32_t received_bytes;
    EfuseImageHeader header;
} ota_session;

static void send_ack_nack(uint8_t type, uint16_t seq, uint8_t code)
{
    uint8_t wire[FRAME_MAX_ENCODED];
    size_t n = frame_encode(type, seq, &code, 1U, wire, sizeof(wire));
    if (n > 0U) {
        (void)hal_board_uart3_send(wire, (uint16_t)n);
    }
}

static void abort_session(uint16_t seq, uint8_t err_code)
{
    ota_session.active = 0U;
    ota_session.verified = 0U;
    ota_session.expected_seq = 0U;
    ota_session.received_bytes = 0UL;
    app_power_set_ota_active(0U);
    if (ota_sup != NULL) {
        supervisor_logic_set_active(ota_sup, ota_sup_id, 0U);
    }
    send_ack_nack(FRAME_TYPE_NACK, seq, err_code);
}

static void process_frame(const FramePacket *pkt)
{
    if (pkt->type == FRAME_TYPE_ABORT) {
        abort_session(pkt->seq, 0U);
        return;
    }

    if (pkt->type == FRAME_TYPE_BEGIN && pkt->length == sizeof(EfuseImageHeader)) {
        EfuseImageHeader hdr;
        uint8_t slot;

        memcpy(&hdr, pkt->payload, sizeof(hdr));
        slot = boot_engine_choose_staging_slot(ota_ops);
        if (slot == 0U) {
            abort_session(pkt->seq, 1U);
            return;
        }
        app_power_set_ota_active(1U);
        if (ota_sup != NULL) {
            supervisor_logic_set_active(ota_sup, ota_sup_id, 1U);
            supervisor_logic_begin_long_op(ota_sup, ota_sup_id, 15000UL);
        }
        if (boot_engine_stage_begin(ota_ops, slot, &hdr, EFUSE_FW_VERSION_CURRENT) == 0U) {
            if (ota_sup != NULL) {
                supervisor_logic_end_long_op(ota_sup, ota_sup_id);
            }
            abort_session(pkt->seq, 2U);
            return;
        }
        if (ota_sup != NULL) {
            supervisor_logic_end_long_op(ota_sup, ota_sup_id);
        }

        ota_session.active = 1U;
        ota_session.verified = 0U;
        ota_session.slot = slot;
        ota_session.expected_seq = 0U;
        ota_session.received_bytes = 0UL;
        ota_session.header = hdr;
        send_ack_nack(FRAME_TYPE_ACK, pkt->seq, 0U);
        return;
    }

    if (pkt->type == FRAME_TYPE_DATA && ota_session.active != 0U && pkt->length > 0U) {
        FrameSeqStatus seq_st = frame_check_sequence(pkt->seq, ota_session.expected_seq);
        if (seq_st == FRAME_SEQ_DUPLICATE) {
            send_ack_nack(FRAME_TYPE_ACK, pkt->seq, 1U);
            return;
        }
        if (seq_st != FRAME_SEQ_OK ||
            ota_session.received_bytes + pkt->length > ota_session.header.image_size ||
            boot_engine_stage_write(ota_ops, ota_session.slot,
                                    ota_session.received_bytes,
                                    pkt->payload, pkt->length) == 0U) {
            abort_session(pkt->seq, 3U);
            return;
        }
        ota_session.received_bytes += pkt->length;
        ++ota_session.expected_seq;
        if (ota_sup != NULL) {
            supervisor_logic_report(ota_sup, ota_sup_id);
        }
        send_ack_nack(FRAME_TYPE_ACK, pkt->seq, 0U);
        return;
    }

    if (pkt->type == FRAME_TYPE_FINISH && ota_session.active != 0U &&
        ota_session.received_bytes == ota_session.header.image_size) {
        if (boot_engine_stage_complete(ota_ops, ota_session.slot, &ota_session.header) == 0U) {
            abort_session(pkt->seq, 4U);
            return;
        }
        ota_session.active = 0U;
        ota_session.verified = 1U;
        send_ack_nack(FRAME_TYPE_ACK, pkt->seq, 0U);
        if (ota_safe_cb != NULL) {
            ota_safe_cb();
        }
        return;
    }

    abort_session(pkt->seq, 0xFFU);
}

void app_ota_init(const BootStorageOps *ops,
                  SupervisorLogic *sup,
                  uint8_t sup_task_id,
                  OtaSafeStopRequestFn req_safe_stop)
{
    ota_ops = ops;
    ota_sup = sup;
    ota_sup_id = sup_task_id;
    ota_safe_cb = req_safe_stop;
    memset(&ota_session, 0, sizeof(ota_session));
    (void)ring_init(&spsc_rx_ring, spsc_storage, EFUSE_SPSC_RING_CAPACITY);
    frame_parser_init(&frame_parser);
}

RingBuffer *app_ota_rx_ring(void)
{
    return &spsc_rx_ring;
}

void app_ota_task_step(void)
{
    uint8_t byte;

    if (spsc_rx_ring.overflow_count > 0UL && ota_session.active != 0U) {
        ring_reset(&spsc_rx_ring);
        frame_parser_init(&frame_parser);
        abort_session(ota_session.expected_seq, 5U);
        return;
    }

    while (ring_pop(&spsc_rx_ring, &byte) != 0U) {
        FrameParseStatus st = frame_parser_feed(&frame_parser, byte);
        if (st == FRAME_PARSE_OK) {
            process_frame(&frame_parser.packet);
        } else if (st == FRAME_PARSE_BAD_CRC || st == FRAME_PARSE_BAD_LENGTH) {
            if (ota_session.active != 0U) {
                send_ack_nack(FRAME_TYPE_NACK, ota_session.expected_seq, 6U);
            }
        }
    }
}

void app_ota_commit_after_safe_state(void)
{
    if (ota_session.verified != 0U) {
#if defined(STM32G474xx)
        __disable_irq();
        NVIC_SystemReset();
#endif
    }
}

void app_ota_confirm_boot_health(void)
{
    if (ota_ops != NULL) {
        (void)boot_engine_confirm_app(ota_ops);
    }
}
