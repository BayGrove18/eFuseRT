#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "boot_engine.h"
#include "crc.h"
#include "efuse_config.h"
#include "frame_codec.h"
#include "image_contract.h"
#include "upgrade_journal.h"

#define MOCK_IMAGE_CAP 8192U

typedef struct {
    uint8_t journals[2][sizeof(UpgradeJournalRecord)];
    uint8_t slots[EFUSE_W25Q_SLOT_COUNT][MOCK_IMAGE_CAP];
    uint8_t app_flash[MOCK_IMAGE_CAP];
    int32_t fail_journal_write_countdown;
    int32_t fail_app_write_countdown;
} MockFlashSystem;

static uint8_t mock_read_journal(uint8_t copy_idx, UpgradeJournalRecord *rec, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (copy_idx > 1U) {
        return 0U;
    }
    memcpy(rec, sys->journals[copy_idx], sizeof(*rec));
    return 1U;
}

static uint8_t mock_write_journal(uint8_t copy_idx, const UpgradeJournalRecord *rec, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (copy_idx > 1U) {
        return 0U;
    }
    if (sys->fail_journal_write_countdown > 0) {
        if (--sys->fail_journal_write_countdown == 0) {
            /* Simulate torn write (half-written record corrupts target copy) */
            memcpy(sys->journals[copy_idx], rec, 16U);
            return 0U;
        }
    }
    memcpy(sys->journals[copy_idx], rec, sizeof(*rec));
    return 1U;
}

static uint8_t mock_erase_slot(uint8_t slot, uint32_t length, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    (void)length;
    if (slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }
    memset(sys->slots[slot - 1U], 0xFF, MOCK_IMAGE_CAP);
    return 1U;
}

static uint8_t mock_write_slot(uint8_t slot, uint32_t offset, const uint8_t *data, uint32_t len, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT || offset + len > MOCK_IMAGE_CAP) {
        return 0U;
    }
    memcpy(&sys->slots[slot - 1U][offset], data, len);
    return 1U;
}

static uint8_t mock_read_slot(uint8_t slot, uint32_t offset, uint8_t *data, uint32_t len, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT || offset + len > MOCK_IMAGE_CAP) {
        return 0U;
    }
    memcpy(data, &sys->slots[slot - 1U][offset], len);
    return 1U;
}

static uint8_t mock_erase_app(uint32_t image_size, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    (void)image_size;
    memset(sys->app_flash, 0xFF, MOCK_IMAGE_CAP);
    return 1U;
}

static uint8_t mock_write_app(uint32_t offset, const uint8_t *data, uint32_t len, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (offset + len > MOCK_IMAGE_CAP) {
        return 0U;
    }
    if (sys->fail_app_write_countdown > 0) {
        if (--sys->fail_app_write_countdown == 0) {
            /* Simulate power cut halfway through programming internal App Flash */
            memcpy(&sys->app_flash[offset], data, len / 2U);
            return 0U;
        }
    }
    memcpy(&sys->app_flash[offset], data, len);
    return 1U;
}

static uint8_t mock_read_app(uint32_t offset, uint8_t *data, uint32_t len, void *ctx)
{
    MockFlashSystem *sys = (MockFlashSystem *)ctx;
    if (offset + len > MOCK_IMAGE_CAP) {
        return 0U;
    }
    memcpy(data, &sys->app_flash[offset], len);
    return 1U;
}

static void build_fake_firmware(uint8_t *out, uint32_t size, uint8_t seed)
{
    uint32_t msp = EFUSE_SRAM_END;
    uint32_t reset = EFUSE_APP_FLASH_START + 0x101UL;
    uint32_t i;

    out[0] = (uint8_t)(msp);
    out[1] = (uint8_t)(msp >> 8);
    out[2] = (uint8_t)(msp >> 16);
    out[3] = (uint8_t)(msp >> 24);
    out[4] = (uint8_t)(reset);
    out[5] = (uint8_t)(reset >> 8);
    out[6] = (uint8_t)(reset >> 16);
    out[7] = (uint8_t)(reset >> 24);
    for (i = 8U; i < size; ++i) {
        out[i] = (uint8_t)(seed + i);
    }
}

static uint8_t stream_firmware_via_frames(const BootStorageOps *ops,
                                          uint8_t slot,
                                          const EfuseImageHeader *hdr,
                                          const uint8_t *fw_bytes,
                                          uint32_t current_ver)
{
    FrameParser parser;
    uint8_t wire[FRAME_MAX_ENCODED];
    uint16_t expected_seq = 0U;
    uint32_t offset = 0U;
    size_t n;
    size_t i;

    frame_parser_init(&parser);

    /* 1. BEGIN frame carrying 32B EfuseImageHeader */
    n = frame_encode(FRAME_TYPE_BEGIN, 0U, (const uint8_t *)hdr, sizeof(*hdr), wire, sizeof(wire));
    for (i = 0U; i < n; ++i) {
        if (frame_parser_feed(&parser, wire[i]) == FRAME_PARSE_OK) {
            EfuseImageHeader rx_hdr;
            assert(parser.packet.type == FRAME_TYPE_BEGIN);
            assert(parser.packet.length == sizeof(rx_hdr));
            memcpy(&rx_hdr, parser.packet.payload, sizeof(rx_hdr));
            assert(boot_engine_stage_begin(ops, slot, &rx_hdr, current_ver) != 0U);
        }
    }

    /* 2. DATA frames, injecting a bad CRC frame and a duplicate sequence frame */
    while (offset < hdr->image_size) {
        uint16_t chunk = (uint16_t)((hdr->image_size - offset) > 128U ? 128U : (hdr->image_size - offset));
        n = frame_encode(FRAME_TYPE_DATA, expected_seq, &fw_bytes[offset], chunk, wire, sizeof(wire));

        if (offset == 256U) {
            /* Inject corrupted frame first -> must reject CRC */
            wire[n - 1U] ^= 0xAAU;
            FrameParseStatus st = FRAME_PARSE_NONE;
            for (i = 0U; i < n; ++i) {
                st = frame_parser_feed(&parser, wire[i]);
            }
            assert(st == FRAME_PARSE_BAD_CRC);
            wire[n - 1U] ^= 0xAAU; /* repair */
        }

        for (i = 0U; i < n; ++i) {
            if (frame_parser_feed(&parser, wire[i]) == FRAME_PARSE_OK) {
                assert(frame_check_sequence(parser.packet.seq, expected_seq) == FRAME_SEQ_OK);
                assert(boot_engine_stage_write(ops, slot, offset,
                                               parser.packet.payload,
                                               parser.packet.length) != 0U);
                offset += parser.packet.length;
                ++expected_seq;
            }
        }

        if (offset == 256U) {
            /* Inject duplicate of seq (expected_seq - 1) -> must be ignored without double write */
            n = frame_encode(FRAME_TYPE_DATA, (uint16_t)(expected_seq - 1U),
                             &fw_bytes[offset - chunk], chunk, wire, sizeof(wire));
            for (i = 0U; i < n; ++i) {
                if (frame_parser_feed(&parser, wire[i]) == FRAME_PARSE_OK) {
                    assert(frame_check_sequence(parser.packet.seq, expected_seq) == FRAME_SEQ_DUPLICATE);
                }
            }
        }
    }

    /* 3. FINISH frame */
    n = frame_encode(FRAME_TYPE_FINISH, expected_seq, NULL, 0U, wire, sizeof(wire));
    for (i = 0U; i < n; ++i) {
        if (frame_parser_feed(&parser, wire[i]) == FRAME_PARSE_OK) {
            assert(parser.packet.type == FRAME_TYPE_FINISH);
            return boot_engine_stage_complete(ops, slot, hdr);
        }
    }
    return 0U;
}

int main(void)
{
    MockFlashSystem sys;
    BootStorageOps ops = {
        .read_journal = mock_read_journal,
        .write_journal = mock_write_journal,
        .erase_slot = mock_erase_slot,
        .write_slot = mock_write_slot,
        .read_slot = mock_read_slot,
        .erase_app = mock_erase_app,
        .write_app = mock_write_app,
        .read_app = mock_read_app,
        .ctx = &sys
    };
    uint8_t fw_v1[1024];
    uint8_t fw_v2[2048];
    EfuseImageHeader hdr_v1;
    EfuseImageHeader hdr_v2;
    EfuseImageHeader hdr_old;
    UpgradeJournalRecord rec;
    uint8_t slot = 0U;

    memset(&sys, 0xFF, sizeof(sys));
    sys.fail_journal_write_countdown = 0;
    sys.fail_app_write_countdown = 0;

    build_fake_firmware(fw_v1, sizeof(fw_v1), 0x11U);
    build_fake_firmware(fw_v2, sizeof(fw_v2), 0x55U);

    efuse_image_header_build(&hdr_v1, 0x00010000UL, 1UL, sizeof(fw_v1),
                             efuse_crc32(fw_v1, sizeof(fw_v1)), EFUSE_APP_FLASH_START);
    efuse_image_header_build(&hdr_v2, 0x00020000UL, 1UL, sizeof(fw_v2),
                             efuse_crc32(fw_v2, sizeof(fw_v2)), EFUSE_APP_FLASH_START);
    efuse_image_header_build(&hdr_old, 0x00009000UL, 1UL, sizeof(fw_v1),
                             efuse_crc32(fw_v1, sizeof(fw_v1)), EFUSE_APP_FLASH_START);

    /* 1. Stage & install v1.0.0 in Slot 1, then confirm */
    assert(boot_engine_choose_staging_slot(&ops) == 1U);
    assert(stream_firmware_via_frames(&ops, 1U, &hdr_v1, fw_v1, EFUSE_FW_VERSION_CURRENT) != 0U);
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_INSTALL_CANDIDATE);
    assert(slot == 1U);
    assert(boot_engine_install(&ops, 1U) != 0U);
    assert(memcmp(sys.app_flash, fw_v1, sizeof(fw_v1)) == 0);
    assert(boot_engine_confirm_app(&ops) != 0U);
    assert(boot_engine_slot_is_protected(&ops, 1U) != 0U);

    /* 2. Reject overwriting protected Slot 1 and reject anti-rollback older version */
    assert(boot_engine_stage_begin(&ops, 1U, &hdr_v2, 0x00010000UL) == 0U);
    assert(boot_engine_choose_staging_slot(&ops) == 2U);
    assert(boot_engine_stage_begin(&ops, 2U, &hdr_old, 0x00010000UL) == 0U);

    /* 3. Power-cut injection during journal write (torn copy): v1.0.0 journal remains intact! */
    sys.fail_journal_write_countdown = 1;
    assert(stream_firmware_via_frames(&ops, 2U, &hdr_v2, fw_v2, 0x00010000UL) == 0U);
    /* stage_complete failed because write_journal failed on torn write; verify v1.0.0 still confirmed */
    assert(boot_engine_load_journal(&ops, &rec, NULL) != 0U);
    assert(rec.state == (uint8_t)UPGRADE_STATE_CONFIRMED);
    assert(rec.image_version == 0x00010000UL);

    /* 4. Re-stage v2.0.0 cleanly and inject power cut mid-App-Flash write! */
    assert(stream_firmware_via_frames(&ops, 2U, &hdr_v2, fw_v2, 0x00010000UL) != 0U);
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_INSTALL_CANDIDATE);
    assert(slot == 2U);
    sys.fail_app_write_countdown = 2; /* fail partway through app flash programming */
    assert(boot_engine_install(&ops, 2U) == 0U);

    /* Reboot after mid-flash power cut -> INSTALLING WAL forces clean reinstall, NEVER jumps to broken App! */
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_INSTALL_CANDIDATE);
    assert(slot == 2U);
    assert(boot_engine_install(&ops, 2U) != 0U);
    assert(memcmp(sys.app_flash, fw_v2, sizeof(fw_v2)) == 0);

    /* 5. Simulate 3 consecutive crashes in TRIAL (unconfirmed boots) -> 4th boot rolls back to v1.0.0! */
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_JUMP_APP);
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_JUMP_APP);
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_JUMP_APP);
    assert(boot_engine_on_boot(&ops, &slot) == BOOT_ACTION_RESTORE_ROLLBACK);
    assert(slot == 1U);
    assert(boot_engine_install(&ops, 1U) != 0U);
    assert(memcmp(sys.app_flash, fw_v1, sizeof(fw_v1)) == 0);

    assert(boot_engine_load_journal(&ops, &rec, NULL) != 0U);
    assert(rec.state == (uint8_t)UPGRADE_STATE_CONFIRMED);
    assert(rec.candidate_slot == 1U);
    assert(rec.rollback_slot == 0U);

    puts("test_ota_e2e passed");
    return 0;
}
