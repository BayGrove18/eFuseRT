#ifndef EFUSE_W25Q64_H
#define EFUSE_W25Q64_H

#include <stdint.h>

typedef struct {
    void     (*cs_low)(void *ctx);
    void     (*cs_high)(void *ctx);
    uint8_t  (*spi_xfer)(uint8_t tx, uint8_t *rx, void *ctx);
    uint8_t  (*lock)(uint32_t timeout_ms, void *ctx);
    void     (*unlock)(void *ctx);
    void     (*delay_ms)(uint32_t ms, void *ctx);
    uint32_t (*get_ms)(void *ctx);
    void     *ctx;
} W25q64BusOps;

typedef struct {
    W25q64BusOps ops;
    uint32_t jedec_id;
} W25q64Device;

void w25q64_dev_init(W25q64Device *dev, W25q64BusOps ops);
uint32_t w25q64_dev_read_id(W25q64Device *dev);
uint8_t w25q64_dev_read(W25q64Device *dev, uint32_t addr, uint8_t *buf, uint32_t len);
uint8_t w25q64_dev_write(W25q64Device *dev, uint32_t addr, const uint8_t *buf, uint32_t len);
uint8_t w25q64_dev_erase_sector(W25q64Device *dev, uint32_t addr);
uint8_t w25q64_dev_erase_range(W25q64Device *dev, uint32_t addr, uint32_t len);

#endif /* EFUSE_W25Q64_H */
