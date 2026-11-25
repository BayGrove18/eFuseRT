#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "crc.h"
#include "efuse_config.h"
#include "frame_codec.h"
#include "image_contract.h"
#include "ring_buffer.h"
#include "upgrade_journal.h"

static void test_crc_vectors(void)
{
    static const uint8_t text[] = "123456789";
    uint32_t c;

    assert(efuse_crc32(text, 9U) == 0xCBF43926UL);

    c = efuse_crc32_init();
    c = efuse_crc32_update(c, text, 4U);
    c = efuse_crc32_update(c, &text[4], 5U);
    assert(efuse_crc32_finalize(c) == 0xCBF43926UL);

    /* Standard CRC16-CCITT (0xFFFF init, poly 0x1021) for "123456789" is 0x29B1 */
    assert(efuse_crc16_ccitt(0xFFFFU, text, 9U) == 0x29B1U);
}

static void test_image_contract_and_vectors(void)
{
    EfuseImageHeader hdr;

    efuse_image_header_build(&hdr, 0x00020000UL, 1UL, 4096UL, 0x12345678UL,
                             EFUSE_APP_FLASH_START);
    assert(efuse_image_header_is_valid(&hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) != 0U);

    /* Unaligned size, oversized, wrong target, bad CRC */
    hdr.image_size = 4097UL;
    assert(efuse_image_header_is_valid(&hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U);
    hdr.image_size = EFUSE_APP_FLASH_SIZE + 4UL;
    assert(efuse_image_header_is_valid(&hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U);

    efuse_image_header_build(&hdr, 0x00020000UL, 1UL, 4096UL, 0x12345678UL,
                             EFUSE_APP_FLASH_START);
    hdr.target_addr += 0x100UL;
    assert(efuse_image_header_is_valid(&hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U);

    efuse_image_header_build(&hdr, 0x00020000UL, 1UL, 4096UL, 0x12345678UL,
                             EFUSE_APP_FLASH_START);
    hdr.image_crc32 ^= 1UL;
    assert(efuse_image_header_is_valid(&hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U);

    /* Cortex-M4 vector checks */
    assert(efuse_app_vector_is_valid(EFUSE_SRAM_END, EFUSE_APP_FLASH_START + 0x101UL,
                                     EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                     EFUSE_SRAM_START, EFUSE_SRAM_END) != 0U);
    /* Unaligned MSP */
    assert(efuse_app_vector_is_valid(EFUSE_SRAM_END - 4UL, EFUSE_APP_FLASH_START + 0x101UL,
                                     EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                     EFUSE_SRAM_START, EFUSE_SRAM_END) == 0U);
    /* Missing Thumb bit */
    assert(efuse_app_vector_is_valid(EFUSE_SRAM_END, EFUSE_APP_FLASH_START + 0x100UL,
                                     EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                     EFUSE_SRAM_START, EFUSE_SRAM_END) == 0U);
    /* Entry outside App region (points to Bootloader) */
    assert(efuse_app_vector_is_valid(EFUSE_SRAM_END, EFUSE_BOOT_FLASH_START + 0x101UL,
                                     EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                     EFUSE_SRAM_START, EFUSE_SRAM_END) == 0U);

    /* Anti-rollback */
    assert(efuse_version_allowed(0x00010001UL, 0x00010000UL, 0U) != 0U);
    assert(efuse_version_allowed(0x00010000UL, 0x00010000UL, 0U) == 0U);
    assert(efuse_version_allowed(0x00010000UL, 0x00010000UL, 1U) != 0U);
    assert(efuse_version_allowed(0x00009999UL, 0x00010000UL, 1U) == 0U);
}

static void test_upgrade_journal_wraparound_and_corruption(void)
{
    UpgradeJournalRecord a;
    UpgradeJournalRecord b;

    upgrade_journal_prepare_next(&a, NULL, UPGRADE_STATE_CONFIRMED);
    a.sequence = 0xFFFFFFFFUL;
    a.candidate_slot = 1U;
    a.record_crc32 = upgrade_journal_record_crc32(&a);

    upgrade_journal_prepare_next(&b, &a, UPGRADE_STATE_READY);
    assert(b.sequence == 0UL);
    assert(upgrade_journal_select_newest(&a, &b) == &b);
    assert(upgrade_journal_select_newest(&b, &a) == &b);

    /* Corrupt copy B -> must fall back to valid copy A */
    b.image_size ^= 0xFFUL;
    assert(upgrade_journal_is_valid(&b) == 0U);
    assert(upgrade_journal_select_newest(&a, &b) == &a);
}

static void test_spsc_and_dma_ring_race(void)
{
    uint8_t spsc_mem[64];
    RingBuffer rb;
    uint8_t dma_ring[256];
    uint16_t read_idx = 0U;
    uint8_t out[64];
    uint32_t i;

    assert(ring_init(&rb, spsc_mem, 64U) != 0U);
    assert(ring_init(&rb, spsc_mem, 63U) == 0U); /* Not power of two */
    assert(ring_init(&rb, spsc_mem, 64U) != 0U);

    for (i = 0U; i < 256U; ++i) {
        dma_ring[i] = (uint8_t)(i & 0xFFU);
    }

    /*
     * Reproduce legacy HT/IDLE race:
     * IDLE fires at write_idx = 140 (past half-buffer 128), draining 0..139.
     * Then pending HT interrupt runs and checks live write_idx (still 140):
     * Must drain 0 bytes instead of wrapping around and injecting 244 stale bytes!
     */
    assert(dma_ring_drain_step(dma_ring, 256U, &read_idx, 140U, &rb) == 64U); /* capped by 64B rb */
    assert(rb.overflow_count == 1U);
    ring_reset(&rb);
    read_idx = 120U;
    assert(dma_ring_drain_step(dma_ring, 256U, &read_idx, 140U, &rb) == 20U);
    assert(read_idx == 140U);
    /* Pending HT fires with same live write_idx=140 -> 0 bytes drained! */
    assert(dma_ring_drain_step(dma_ring, 256U, &read_idx, 140U, &rb) == 0U);
    assert(ring_pop_block(&rb, out, sizeof(out)) == 20U);
    assert(out[0] == 120U && out[19] == 139U);

    /* Wrap-around drain: 250 -> 10 (16 bytes) */
    read_idx = 250U;
    assert(dma_ring_drain_step(dma_ring, 256U, &read_idx, 10U, &rb) == 16U);
    assert(ring_pop_block(&rb, out, sizeof(out)) == 16U);
    assert(out[0] == 250U && out[5] == 255U && out[6] == 0U && out[15] == 9U);
}

static void test_frame_codec(void)
{
    uint8_t buf[FRAME_MAX_ENCODED];
    uint8_t payload[8] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
    FrameParser parser;
    size_t n;
    size_t i;
    FrameParseStatus st = FRAME_PARSE_NONE;

    n = frame_encode(FRAME_TYPE_DATA, 7U, payload, 8U, buf, sizeof(buf));
    assert(n == FRAME_HEADER_BYTES + 8U + FRAME_TRAILER_BYTES);

    frame_parser_init(&parser);
    /* Feed leading noise bytes before sync */
    assert(frame_parser_feed(&parser, 0x00U) == FRAME_PARSE_NONE);
    assert(frame_parser_feed(&parser, FRAME_SYNC_0) == FRAME_PARSE_NONE);
    assert(frame_parser_feed(&parser, 0x11U) == FRAME_PARSE_NONE);

    for (i = 0U; i < n; ++i) {
        st = frame_parser_feed(&parser, buf[i]);
    }
    assert(st == FRAME_PARSE_OK);
    assert(parser.packet.type == FRAME_TYPE_DATA);
    assert(parser.packet.seq == 7U);
    assert(parser.packet.length == 8U);
    assert(memcmp(parser.packet.payload, payload, 8U) == 0);

    /* Corrupt CRC byte */
    buf[n - 1U] ^= 0x55U;
    for (i = 0U; i < n; ++i) {
        st = frame_parser_feed(&parser, buf[i]);
    }
    assert(st == FRAME_PARSE_BAD_CRC);

    assert(frame_check_sequence(7U, 7U) == FRAME_SEQ_OK);
    assert(frame_check_sequence(6U, 7U) == FRAME_SEQ_DUPLICATE);
    assert(frame_check_sequence(8U, 7U) == FRAME_SEQ_OUT_OF_ORDER);
}

int main(void)
{
    test_crc_vectors();
    test_image_contract_and_vectors();
    test_upgrade_journal_wraparound_and_corruption();
    test_spsc_and_dma_ring_race();
    test_frame_codec();
    puts("test_shared passed");
    return 0;
}
