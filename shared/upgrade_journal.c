#include "upgrade_journal.h"

#include <stddef.h>
#include <string.h>
#include "crc.h"
#include "efuse_config.h"

uint32_t upgrade_journal_record_crc32(const UpgradeJournalRecord *rec)
{
    if (rec == NULL) {
        return 0UL;
    }
    return efuse_crc32((const uint8_t *)rec,
                       sizeof(UpgradeJournalRecord) - sizeof(uint32_t));
}

uint8_t upgrade_journal_is_valid(const UpgradeJournalRecord *rec)
{
    if (rec == NULL) {
        return 0U;
    }
    if (rec->magic != UPGRADE_JOURNAL_MAGIC ||
        rec->schema != UPGRADE_JOURNAL_SCHEMA ||
        rec->state > (uint8_t)UPGRADE_STATE_ROLLBACK) {
        return 0U;
    }
    if (rec->candidate_slot > EFUSE_W25Q_SLOT_COUNT ||
        rec->rollback_slot > EFUSE_W25Q_SLOT_COUNT) {
        return 0U;
    }
    return (uint8_t)(upgrade_journal_record_crc32(rec) == rec->record_crc32);
}

const UpgradeJournalRecord *upgrade_journal_select_newest(const UpgradeJournalRecord *a,
                                                          const UpgradeJournalRecord *b)
{
    uint8_t a_ok = upgrade_journal_is_valid(a);
    uint8_t b_ok = upgrade_journal_is_valid(b);
    uint32_t diff;

    if (a_ok == 0U && b_ok == 0U) {
        return NULL;
    }
    if (a_ok != 0U && b_ok == 0U) {
        return a;
    }
    if (a_ok == 0U && b_ok != 0U) {
        return b;
    }

    /* Unsigned subtraction first avoids signed overflow UB across 32-bit wraparound */
    diff = a->sequence - b->sequence;
    if ((diff & 0x80000000UL) == 0UL) {
        return a;
    }
    return b;
}

void upgrade_journal_prepare_next(UpgradeJournalRecord *next,
                                  const UpgradeJournalRecord *current,
                                  UpgradeState new_state)
{
    if (next == NULL) {
        return;
    }
    if (current != NULL && upgrade_journal_is_valid(current) != 0U) {
        *next = *current;
        next->sequence = current->sequence + 1UL;
    } else {
        memset(next, 0, sizeof(*next));
        next->magic = UPGRADE_JOURNAL_MAGIC;
        next->schema = UPGRADE_JOURNAL_SCHEMA;
        next->sequence = 1UL;
        next->min_security_epoch = EFUSE_SECURITY_EPOCH_CURRENT;
    }
    next->state = (uint8_t)new_state;
    next->record_crc32 = upgrade_journal_record_crc32(next);
}
