#ifndef EFUSE_CRC_H
#define EFUSE_CRC_H

#include <stddef.h>
#include <stdint.h>

uint16_t efuse_crc16_ccitt(uint16_t init, const uint8_t *data, size_t len);

uint32_t efuse_crc32_init(void);
uint32_t efuse_crc32_update(uint32_t crc, const uint8_t *data, size_t len);
uint32_t efuse_crc32_finalize(uint32_t crc);
uint32_t efuse_crc32(const uint8_t *data, size_t len);

#endif /* EFUSE_CRC_H */
