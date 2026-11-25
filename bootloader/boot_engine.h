#ifndef EFUSE_BOOT_ENGINE_H
#define EFUSE_BOOT_ENGINE_H

#include <stdint.h>
#include "image_contract.h"
#include "upgrade_journal.h"

typedef enum {
    BOOT_ACTION_JUMP_APP = 0,
    BOOT_ACTION_INSTALL_CANDIDATE,
    BOOT_ACTION_RESTORE_ROLLBACK,
    BOOT_ACTION_STAY_IN_BOOTLOADER
} BootAction;

typedef struct {
    uint8_t (*read_journal)(uint8_t copy_idx, UpgradeJournalRecord *rec, void *ctx);
    uint8_t (*write_journal)(uint8_t copy_idx, const UpgradeJournalRecord *rec, void *ctx);

    uint8_t (*erase_slot)(uint8_t slot, uint32_t length, void *ctx);
    uint8_t (*write_slot)(uint8_t slot, uint32_t offset, const uint8_t *data, uint32_t len, void *ctx);
    uint8_t (*read_slot)(uint8_t slot, uint32_t offset, uint8_t *data, uint32_t len, void *ctx);

    uint8_t (*erase_app)(uint32_t image_size, void *ctx);
    uint8_t (*write_app)(uint32_t offset, const uint8_t *data, uint32_t len, void *ctx);
    uint8_t (*read_app)(uint32_t offset, uint8_t *data, uint32_t len, void *ctx);

    void *ctx;
} BootStorageOps;

uint8_t boot_engine_load_journal(const BootStorageOps *ops,
                                 UpgradeJournalRecord *out_rec,
                                 uint8_t *out_copy_idx);

uint8_t boot_engine_slot_is_protected(const BootStorageOps *ops, uint8_t slot);
uint8_t boot_engine_choose_staging_slot(const BootStorageOps *ops);

uint8_t boot_engine_stage_begin(const BootStorageOps *ops,
                                uint8_t slot,
                                const EfuseImageHeader *hdr,
                                uint32_t current_fw_version);

uint8_t boot_engine_stage_write(const BootStorageOps *ops,
                                uint8_t slot,
                                uint32_t offset,
                                const uint8_t *data,
                                uint32_t len);

uint8_t boot_engine_stage_complete(const BootStorageOps *ops,
                                   uint8_t slot,
                                   const EfuseImageHeader *hdr);

BootAction boot_engine_on_boot(const BootStorageOps *ops, uint8_t *out_slot);
uint8_t boot_engine_install(const BootStorageOps *ops, uint8_t slot);
uint8_t boot_engine_confirm_app(const BootStorageOps *ops);

#endif /* EFUSE_BOOT_ENGINE_H */
