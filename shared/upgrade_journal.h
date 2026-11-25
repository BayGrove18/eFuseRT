#ifndef EFUSE_UPGRADE_JOURNAL_H
#define EFUSE_UPGRADE_JOURNAL_H

#include <stdint.h>

#define UPGRADE_JOURNAL_MAGIC   0x4A524E4CUL /* "JRNL" */
#define UPGRADE_JOURNAL_SCHEMA  2UL

typedef enum {
    UPGRADE_STATE_EMPTY      = 0U,
    UPGRADE_STATE_READY      = 1U,
    UPGRADE_STATE_INSTALLING = 2U,
    UPGRADE_STATE_TRIAL      = 3U,
    UPGRADE_STATE_CONFIRMED  = 4U,
    UPGRADE_STATE_ROLLBACK   = 5U
} UpgradeState;

/* Naturally 4-byte aligned, zero implicit padding, 48 bytes total. */
typedef struct {
    uint32_t magic;
    uint32_t schema;
    uint32_t sequence;
    uint8_t  state;
    uint8_t  candidate_slot;
    uint8_t  rollback_slot;
    uint8_t  boot_attempts;
    uint32_t min_security_epoch;
    uint32_t image_size;
    uint32_t image_crc32;
    uint32_t image_version;
    uint32_t rollback_image_size;
    uint32_t rollback_image_crc32;
    uint32_t rollback_image_version;
    uint32_t record_crc32;
} UpgradeJournalRecord;

_Static_assert(sizeof(UpgradeJournalRecord) == 48U,
               "UpgradeJournalRecord must be 48 bytes with zero padding");

uint32_t upgrade_journal_record_crc32(const UpgradeJournalRecord *rec);
uint8_t upgrade_journal_is_valid(const UpgradeJournalRecord *rec);
const UpgradeJournalRecord *upgrade_journal_select_newest(const UpgradeJournalRecord *a,
                                                          const UpgradeJournalRecord *b);
void upgrade_journal_prepare_next(UpgradeJournalRecord *next,
                                  const UpgradeJournalRecord *current,
                                  UpgradeState new_state);

#endif /* EFUSE_UPGRADE_JOURNAL_H */
