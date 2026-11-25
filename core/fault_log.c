#include "fault_log.h"

#include <stddef.h>
#include <string.h>
#include "crc.h"
#include "efuse_config.h"

static uint8_t entry_is_valid(const FaultLogEntry *e)
{
    uint32_t calc;

    if (e == NULL || e->magic != FAULT_LOG_MAGIC) {
        return 0U;
    }
    calc = efuse_crc32((const uint8_t *)e, sizeof(FaultLogEntry) - sizeof(uint32_t));
    return (uint8_t)(calc == e->crc32);
}

static uint8_t entry_is_erased(const FaultLogEntry *e)
{
    const uint8_t *p = (const uint8_t *)e;
    size_t i;
    for (i = 0U; i < sizeof(FaultLogEntry); ++i) {
        if (p[i] != 0xFFU) {
            return 0U;
        }
    }
    return 1U;
}

uint8_t fault_log_init(FaultLog *log, FaultLogOps ops, uint32_t sector_addr)
{
    uint32_t slots = EFUSE_W25Q_SECTOR_SIZE / (uint32_t)sizeof(FaultLogEntry);
    uint32_t s;
    uint32_t first_erased = slots;

    if (log == NULL || ops.read == NULL || ops.write == NULL || ops.erase_sector == NULL) {
        return 0U;
    }

    memset(log, 0, sizeof(*log));
    log->ops = ops;
    log->sector_addr = sector_addr;
    log->next_sequence = 1UL;

    for (s = 0U; s < slots; ++s) {
        FaultLogEntry e;
        uint32_t addr = sector_addr + s * (uint32_t)sizeof(FaultLogEntry);
        if (ops.read(addr, (uint8_t *)&e, sizeof(e), ops.ctx) == 0U) {
            return 0U;
        }
        if (entry_is_valid(&e) != 0U) {
            if (log->has_latest == 0U || e.sequence >= log->latest.sequence) {
                log->latest = e;
                log->has_latest = 1U;
                log->next_sequence = e.sequence + 1UL;
            }
            first_erased = s + 1U;
        } else if (entry_is_erased(&e) != 0U) {
            if (first_erased > s) {
                first_erased = s;
            }
            break;
        } else {
            first_erased = s + 1U;
        }
    }

    log->next_slot = first_erased;
    return 1U;
}

uint8_t fault_log_append(FaultLog *log,
                         uint32_t timestamp_ms,
                         uint8_t fault_code,
                         uint8_t channel,
                         uint16_t vbus_mv,
                         uint16_t current_ma)
{
    uint32_t slots = EFUSE_W25Q_SECTOR_SIZE / (uint32_t)sizeof(FaultLogEntry);
    FaultLogEntry e;
    uint32_t addr;

    if (log == NULL || log->ops.write == NULL || log->ops.erase_sector == NULL) {
        return 0U;
    }

    if (log->next_slot >= slots) {
        if (log->ops.erase_sector(log->sector_addr, log->ops.ctx) == 0U) {
            return 0U;
        }
        log->next_slot = 0U;
    }

    memset(&e, 0, sizeof(e));
    e.magic = FAULT_LOG_MAGIC;
    e.sequence = log->next_sequence++;
    e.timestamp_ms = timestamp_ms;
    e.fault_code = fault_code;
    e.channel = channel;
    e.vbus_mv = vbus_mv;
    e.current_ma = current_ma;
    e.crc32 = efuse_crc32((const uint8_t *)&e, sizeof(FaultLogEntry) - sizeof(uint32_t));

    addr = log->sector_addr + log->next_slot * (uint32_t)sizeof(FaultLogEntry);
    if (log->ops.write(addr, (const uint8_t *)&e, sizeof(e), log->ops.ctx) == 0U) {
        return 0U;
    }

    log->latest = e;
    log->has_latest = 1U;
    ++log->next_slot;
    return 1U;
}

uint8_t fault_log_read_latest(const FaultLog *log, FaultLogEntry *out_entry)
{
    if (log == NULL || out_entry == NULL || log->has_latest == 0U) {
        return 0U;
    }
    *out_entry = log->latest;
    return 1U;
}
