#include "boot_engine.h"

#include <stddef.h>
#include <string.h>
#include "crc.h"
#include "efuse_config.h"

static uint32_t read_u32_le(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static uint8_t save_journal_alt(const BootStorageOps *ops,
                                const UpgradeJournalRecord *rec,
                                uint8_t active_copy_idx)
{
    uint8_t target_copy = (active_copy_idx == 0U) ? 1U : 0U;
    return ops->write_journal(target_copy, rec, ops->ctx);
}

static uint8_t compute_slot_crc32(const BootStorageOps *ops,
                                  uint8_t slot,
                                  uint32_t size,
                                  uint32_t *out_crc)
{
    uint8_t buf[256];
    uint32_t offset = 0UL;
    uint32_t crc = efuse_crc32_init();

    while (offset < size) {
        uint32_t chunk = size - offset;
        if (chunk > sizeof(buf)) {
            chunk = sizeof(buf);
        }
        if (ops->read_slot(slot, offset, buf, chunk, ops->ctx) == 0U) {
            return 0U;
        }
        crc = efuse_crc32_update(crc, buf, chunk);
        offset += chunk;
    }
    *out_crc = efuse_crc32_finalize(crc);
    return 1U;
}

static uint8_t compute_app_crc32(const BootStorageOps *ops,
                                 uint32_t size,
                                 uint32_t *out_crc)
{
    uint8_t buf[256];
    uint32_t offset = 0UL;
    uint32_t crc = efuse_crc32_init();

    while (offset < size) {
        uint32_t chunk = size - offset;
        if (chunk > sizeof(buf)) {
            chunk = sizeof(buf);
        }
        if (ops->read_app(offset, buf, chunk, ops->ctx) == 0U) {
            return 0U;
        }
        crc = efuse_crc32_update(crc, buf, chunk);
        offset += chunk;
    }
    *out_crc = efuse_crc32_finalize(crc);
    return 1U;
}

static uint8_t verify_slot_vector(const BootStorageOps *ops, uint8_t slot)
{
    uint8_t vec[8];
    uint32_t msp;
    uint32_t reset;

    if (ops->read_slot(slot, 0UL, vec, sizeof(vec), ops->ctx) == 0U) {
        return 0U;
    }
    msp = read_u32_le(&vec[0]);
    reset = read_u32_le(&vec[4]);
    return efuse_app_vector_is_valid(msp, reset,
                                     EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                     EFUSE_SRAM_START, EFUSE_SRAM_END);
}

uint8_t boot_engine_load_journal(const BootStorageOps *ops,
                                 UpgradeJournalRecord *out_rec,
                                 uint8_t *out_copy_idx)
{
    UpgradeJournalRecord a;
    UpgradeJournalRecord b;
    uint8_t a_read;
    uint8_t b_read;
    const UpgradeJournalRecord *newest;

    if (ops == NULL || ops->read_journal == NULL || out_rec == NULL) {
        return 0U;
    }

    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a_read = ops->read_journal(0U, &a, ops->ctx);
    b_read = ops->read_journal(1U, &b, ops->ctx);

    newest = upgrade_journal_select_newest(a_read != 0U ? &a : NULL,
                                           b_read != 0U ? &b : NULL);
    if (newest == NULL) {
        if (out_copy_idx != NULL) {
            *out_copy_idx = 0xFFU;
        }
        return 0U;
    }
    *out_rec = *newest;
    if (out_copy_idx != NULL) {
        *out_copy_idx = (newest == &a) ? 0U : 1U;
    }
    return 1U;
}

uint8_t boot_engine_slot_is_protected(const BootStorageOps *ops, uint8_t slot)
{
    UpgradeJournalRecord rec;

    if (slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }
    if (boot_engine_load_journal(ops, &rec, NULL) == 0U) {
        return 0U;
    }
    return (uint8_t)((rec.state == (uint8_t)UPGRADE_STATE_CONFIRMED ||
                      rec.state == (uint8_t)UPGRADE_STATE_TRIAL) &&
                     rec.candidate_slot == slot);
}

uint8_t boot_engine_choose_staging_slot(const BootStorageOps *ops)
{
    uint8_t s;
    for (s = 1U; s <= EFUSE_W25Q_SLOT_COUNT; ++s) {
        if (boot_engine_slot_is_protected(ops, s) == 0U) {
            return s;
        }
    }
    return 0U;
}

uint8_t boot_engine_stage_begin(const BootStorageOps *ops,
                                uint8_t slot,
                                const EfuseImageHeader *hdr,
                                uint32_t current_fw_version)
{
    UpgradeJournalRecord cur;
    uint32_t min_ver = current_fw_version;
    uint32_t min_epoch = EFUSE_SECURITY_EPOCH_CURRENT;

    if (ops == NULL || ops->erase_slot == NULL || hdr == NULL ||
        slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }
    if (efuse_image_header_is_valid(hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U) {
        return 0U;
    }
    if (boot_engine_slot_is_protected(ops, slot) != 0U) {
        return 0U;
    }
    if (boot_engine_load_journal(ops, &cur, NULL) != 0U) {
        if (cur.state == (uint8_t)UPGRADE_STATE_CONFIRMED &&
            cur.image_version > min_ver) {
            min_ver = cur.image_version;
        }
        if (cur.min_security_epoch > min_epoch) {
            min_epoch = cur.min_security_epoch;
        }
    }
    if (hdr->security_epoch < min_epoch) {
        return 0U;
    }
    /* Allow same version only on initial staging when journal is empty */
    if (boot_engine_load_journal(ops, &cur, NULL) != 0U) {
        if (efuse_version_allowed(hdr->fw_version, min_ver, 0U) == 0U) {
            return 0U;
        }
    } else if (efuse_version_allowed(hdr->fw_version, min_ver, 1U) == 0U) {
        return 0U;
    }

    return ops->erase_slot(slot, hdr->image_size, ops->ctx);
}

uint8_t boot_engine_stage_write(const BootStorageOps *ops,
                                uint8_t slot,
                                uint32_t offset,
                                const uint8_t *data,
                                uint32_t len)
{
    if (ops == NULL || ops->write_slot == NULL || data == NULL || len == 0UL ||
        slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT ||
        offset + len > EFUSE_APP_FLASH_SIZE) {
        return 0U;
    }
    return ops->write_slot(slot, offset, data, len, ops->ctx);
}

uint8_t boot_engine_stage_complete(const BootStorageOps *ops,
                                   uint8_t slot,
                                   const EfuseImageHeader *hdr)
{
    UpgradeJournalRecord cur;
    UpgradeJournalRecord next;
    uint8_t has_cur;
    uint8_t active_copy = 0xFFU;
    uint32_t calc_crc = 0UL;

    if (ops == NULL || ops->read_slot == NULL || ops->write_journal == NULL || hdr == NULL ||
        slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }
    if (efuse_image_header_is_valid(hdr, EFUSE_APP_FLASH_SIZE, EFUSE_APP_FLASH_START) == 0U) {
        return 0U;
    }
    if (verify_slot_vector(ops, slot) == 0U) {
        return 0U;
    }
    if (compute_slot_crc32(ops, slot, hdr->image_size, &calc_crc) == 0U ||
        calc_crc != hdr->image_crc32) {
        return 0U;
    }

    has_cur = boot_engine_load_journal(ops, &cur, &active_copy);
    upgrade_journal_prepare_next(&next, has_cur != 0U ? &cur : NULL, UPGRADE_STATE_READY);
    next.candidate_slot = slot;
    next.image_size = hdr->image_size;
    next.image_crc32 = hdr->image_crc32;
    next.image_version = hdr->fw_version;
    next.min_security_epoch = hdr->security_epoch;
    next.boot_attempts = 0U;

    if (has_cur != 0U &&
        (cur.state == (uint8_t)UPGRADE_STATE_CONFIRMED ||
         cur.state == (uint8_t)UPGRADE_STATE_TRIAL)) {
        next.rollback_slot = cur.candidate_slot;
        next.rollback_image_size = cur.image_size;
        next.rollback_image_crc32 = cur.image_crc32;
        next.rollback_image_version = cur.image_version;
    } else {
        next.rollback_slot = 0U;
        next.rollback_image_size = 0UL;
        next.rollback_image_crc32 = 0UL;
        next.rollback_image_version = 0UL;
    }

    next.record_crc32 = upgrade_journal_record_crc32(&next);
    return save_journal_alt(ops, &next, active_copy);
}

BootAction boot_engine_on_boot(const BootStorageOps *ops, uint8_t *out_slot)
{
    UpgradeJournalRecord rec;
    uint8_t active_copy = 0xFFU;

    if (out_slot == NULL || ops == NULL) {
        return BOOT_ACTION_STAY_IN_BOOTLOADER;
    }
    if (boot_engine_load_journal(ops, &rec, &active_copy) == 0U) {
        return BOOT_ACTION_JUMP_APP;
    }

    if (rec.state == (uint8_t)UPGRADE_STATE_READY ||
        rec.state == (uint8_t)UPGRADE_STATE_INSTALLING) {
        *out_slot = rec.candidate_slot;
        return BOOT_ACTION_INSTALL_CANDIDATE;
    }

    if (rec.state == (uint8_t)UPGRADE_STATE_ROLLBACK) {
        *out_slot = rec.rollback_slot;
        return (*out_slot == 0U) ? BOOT_ACTION_STAY_IN_BOOTLOADER :
                                   BOOT_ACTION_RESTORE_ROLLBACK;
    }

    if (rec.state == (uint8_t)UPGRADE_STATE_TRIAL) {
        if (rec.boot_attempts >= UPGRADE_MAX_BOOT_ATTEMPTS) {
            if (rec.rollback_slot == 0U) {
                return BOOT_ACTION_STAY_IN_BOOTLOADER;
            }
            upgrade_journal_prepare_next(&rec, &rec, UPGRADE_STATE_ROLLBACK);
            rec.record_crc32 = upgrade_journal_record_crc32(&rec);
            if (save_journal_alt(ops, &rec, active_copy) == 0U) {
                return BOOT_ACTION_STAY_IN_BOOTLOADER;
            }
            *out_slot = rec.rollback_slot;
            return BOOT_ACTION_RESTORE_ROLLBACK;
        }
        ++rec.boot_attempts;
        rec.sequence += 1UL;
        rec.record_crc32 = upgrade_journal_record_crc32(&rec);
        if (save_journal_alt(ops, &rec, active_copy) == 0U) {
            return BOOT_ACTION_STAY_IN_BOOTLOADER;
        }
    }

    return BOOT_ACTION_JUMP_APP;
}

uint8_t boot_engine_install(const BootStorageOps *ops, uint8_t slot)
{
    UpgradeJournalRecord rec;
    uint8_t active_copy = 0xFFU;
    uint8_t is_rollback;
    uint32_t img_size;
    uint32_t img_crc;
    uint32_t img_ver;
    uint32_t check_crc = 0UL;
    uint32_t offset = 0UL;
    uint8_t buf[256];
    UpgradeState done_state;

    if (ops == NULL || ops->erase_app == NULL || ops->write_app == NULL ||
        ops->read_app == NULL || ops->read_slot == NULL || ops->write_journal == NULL ||
        slot == 0U || slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }

    if (boot_engine_load_journal(ops, &rec, &active_copy) == 0U) {
        return 0U;
    }
    if (rec.state != (uint8_t)UPGRADE_STATE_READY &&
        rec.state != (uint8_t)UPGRADE_STATE_INSTALLING &&
        rec.state != (uint8_t)UPGRADE_STATE_ROLLBACK) {
        return 0U;
    }

    is_rollback = (uint8_t)(rec.state == (uint8_t)UPGRADE_STATE_ROLLBACK);
    if (is_rollback == 0U && slot != rec.candidate_slot) {
        return 0U;
    }
    if (is_rollback != 0U && slot != rec.rollback_slot) {
        return 0U;
    }

    img_size = is_rollback != 0U ? rec.rollback_image_size : rec.image_size;
    img_crc = is_rollback != 0U ? rec.rollback_image_crc32 : rec.image_crc32;
    img_ver = is_rollback != 0U ? rec.rollback_image_version : rec.image_version;

    if (img_size == 0UL || img_size > EFUSE_APP_FLASH_SIZE || (img_size & 3UL) != 0UL) {
        return 0U;
    }
    if (verify_slot_vector(ops, slot) == 0U) {
        return 0U;
    }
    if (compute_slot_crc32(ops, slot, img_size, &check_crc) == 0U ||
        check_crc != img_crc) {
        return 0U;
    }

    done_state = is_rollback != 0U ? UPGRADE_STATE_CONFIRMED : UPGRADE_STATE_TRIAL;

    /* WAL rule: persist INSTALLING before erasing internal Active App Flash */
    upgrade_journal_prepare_next(&rec, &rec, UPGRADE_STATE_INSTALLING);
    rec.candidate_slot = slot;
    rec.image_size = img_size;
    rec.image_crc32 = img_crc;
    rec.image_version = img_ver;
    rec.record_crc32 = upgrade_journal_record_crc32(&rec);
    if (save_journal_alt(ops, &rec, active_copy) == 0U) {
        return 0U;
    }
    active_copy = (active_copy == 0U) ? 1U : 0U;

    if (ops->erase_app(img_size, ops->ctx) == 0U) {
        return 0U;
    }

    while (offset < img_size) {
        uint32_t chunk = img_size - offset;
        if (chunk > sizeof(buf)) {
            chunk = sizeof(buf);
        }
        if (ops->read_slot(slot, offset, buf, chunk, ops->ctx) == 0U ||
            ops->write_app(offset, buf, chunk, ops->ctx) == 0U) {
            return 0U;
        }
        offset += chunk;
    }

    if (compute_app_crc32(ops, img_size, &check_crc) == 0U ||
        check_crc != img_crc) {
        return 0U;
    }

    upgrade_journal_prepare_next(&rec, &rec, done_state);
    rec.candidate_slot = slot;
    rec.boot_attempts = 0U;
    if (done_state == UPGRADE_STATE_CONFIRMED) {
        rec.rollback_slot = 0U;
        rec.rollback_image_size = 0UL;
        rec.rollback_image_crc32 = 0UL;
        rec.rollback_image_version = 0UL;
    }
    rec.record_crc32 = upgrade_journal_record_crc32(&rec);
    return save_journal_alt(ops, &rec, active_copy);
}

uint8_t boot_engine_confirm_app(const BootStorageOps *ops)
{
    UpgradeJournalRecord rec;
    uint8_t active_copy = 0xFFU;

    if (ops == NULL || ops->write_journal == NULL) {
        return 0U;
    }
    if (boot_engine_load_journal(ops, &rec, &active_copy) == 0U) {
        return 0U;
    }
    if (rec.state != (uint8_t)UPGRADE_STATE_TRIAL) {
        return 0U;
    }
    upgrade_journal_prepare_next(&rec, &rec, UPGRADE_STATE_CONFIRMED);
    rec.boot_attempts = 0U;
    rec.record_crc32 = upgrade_journal_record_crc32(&rec);
    return save_journal_alt(ops, &rec, active_copy);
}
