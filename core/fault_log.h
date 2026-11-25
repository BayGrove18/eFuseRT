#ifndef EFUSE_FAULT_LOG_H
#define EFUSE_FAULT_LOG_H

#include <stdint.h>

#define FAULT_LOG_MAGIC 0x464C4F47UL /* "FLOG" */

/* 24 bytes, naturally aligned */
typedef struct {
    uint32_t magic;
    uint32_t sequence;
    uint32_t timestamp_ms;
    uint8_t  fault_code;
    uint8_t  channel;
    uint16_t vbus_mv;
    uint16_t current_ma;
    uint16_t reserved;
    uint32_t crc32;
} FaultLogEntry;

_Static_assert(sizeof(FaultLogEntry) == 24U, "FaultLogEntry must be 24 bytes");

typedef struct {
    uint8_t (*read)(uint32_t addr, uint8_t *buf, uint32_t len, void *ctx);
    uint8_t (*write)(uint32_t addr, const uint8_t *buf, uint32_t len, void *ctx);
    uint8_t (*erase_sector)(uint32_t addr, void *ctx);
    void *ctx;
} FaultLogOps;

typedef struct {
    FaultLogOps ops;
    uint32_t sector_addr;
    uint32_t next_slot;
    uint32_t next_sequence;
    FaultLogEntry latest;
    uint8_t has_latest;
} FaultLog;

uint8_t fault_log_init(FaultLog *log, FaultLogOps ops, uint32_t sector_addr);
uint8_t fault_log_append(FaultLog *log,
                         uint32_t timestamp_ms,
                         uint8_t fault_code,
                         uint8_t channel,
                         uint16_t vbus_mv,
                         uint16_t current_ma);
uint8_t fault_log_read_latest(const FaultLog *log, FaultLogEntry *out_entry);

#endif /* EFUSE_FAULT_LOG_H */
