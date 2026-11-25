#include "w25q64.h"

#include <stddef.h>
#include "efuse_config.h"

#define W25Q_CMD_READ_ID        0x9FU
#define W25Q_CMD_READ_DATA      0x03U
#define W25Q_CMD_WRITE_ENABLE   0x06U
#define W25Q_CMD_PAGE_PROGRAM   0x02U
#define W25Q_CMD_SECTOR_ERASE   0x20U
#define W25Q_CMD_READ_STATUS    0x05U
#define W25Q_STATUS_BUSY        0x01U
#define W25Q_BUSY_TIMEOUT_MS    500UL

static uint8_t lock_bus(const W25q64Device *dev, uint32_t timeout_ms)
{
    if (dev->ops.lock == NULL) {
        return 1U;
    }
    return dev->ops.lock(timeout_ms, dev->ops.ctx);
}

static void unlock_bus(const W25q64Device *dev)
{
    if (dev->ops.unlock != NULL) {
        dev->ops.unlock(dev->ops.ctx);
    }
}

static uint8_t xfer(const W25q64Device *dev, uint8_t tx, uint8_t *rx)
{
    uint8_t dummy = 0xFFU;
    if (dev->ops.spi_xfer == NULL) {
        return 0U;
    }
    return dev->ops.spi_xfer(tx, rx != NULL ? rx : &dummy, dev->ops.ctx);
}

static uint8_t send_addr(const W25q64Device *dev, uint32_t addr)
{
    if (xfer(dev, (uint8_t)(addr >> 16), NULL) == 0U ||
        xfer(dev, (uint8_t)(addr >> 8), NULL) == 0U ||
        xfer(dev, (uint8_t)(addr & 0xFFU), NULL) == 0U) {
        return 0U;
    }
    return 1U;
}

static uint8_t write_enable(const W25q64Device *dev)
{
    uint8_t ok;
    dev->ops.cs_low(dev->ops.ctx);
    ok = xfer(dev, W25Q_CMD_WRITE_ENABLE, NULL);
    dev->ops.cs_high(dev->ops.ctx);
    return ok;
}

static uint8_t wait_ready(const W25q64Device *dev)
{
    uint32_t start = dev->ops.get_ms != NULL ? dev->ops.get_ms(dev->ops.ctx) : 0UL;
    uint32_t spins = 0UL;

    for (;;) {
        uint8_t status = W25Q_STATUS_BUSY;
        dev->ops.cs_low(dev->ops.ctx);
        if (xfer(dev, W25Q_CMD_READ_STATUS, NULL) == 0U ||
            xfer(dev, 0xFFU, &status) == 0U) {
            dev->ops.cs_high(dev->ops.ctx);
            return 0U;
        }
        dev->ops.cs_high(dev->ops.ctx);

        if ((status & W25Q_STATUS_BUSY) == 0U) {
            return 1U;
        }
        if (dev->ops.get_ms != NULL) {
            if ((uint32_t)(dev->ops.get_ms(dev->ops.ctx) - start) >= W25Q_BUSY_TIMEOUT_MS) {
                return 0U;
            }
        } else if (++spins >= 500UL) {
            return 0U;
        }
        if (dev->ops.delay_ms != NULL) {
            dev->ops.delay_ms(1UL, dev->ops.ctx);
        }
    }
}

void w25q64_dev_init(W25q64Device *dev, W25q64BusOps ops)
{
    if (dev == NULL) {
        return;
    }
    dev->ops = ops;
    dev->jedec_id = 0UL;
    if (dev->ops.cs_high != NULL) {
        dev->ops.cs_high(dev->ops.ctx);
    }
}

uint32_t w25q64_dev_read_id(W25q64Device *dev)
{
    uint8_t b0 = 0U, b1 = 0U, b2 = 0U;
    uint32_t id = 0UL;

    if (dev == NULL || dev->ops.cs_low == NULL || dev->ops.cs_high == NULL) {
        return 0UL;
    }
    if (lock_bus(dev, 20UL) == 0U) {
        return 0UL;
    }
    dev->ops.cs_low(dev->ops.ctx);
    if (xfer(dev, W25Q_CMD_READ_ID, NULL) != 0U &&
        xfer(dev, 0xFFU, &b0) != 0U &&
        xfer(dev, 0xFFU, &b1) != 0U &&
        xfer(dev, 0xFFU, &b2) != 0U) {
        id = ((uint32_t)b0 << 16) | ((uint32_t)b1 << 8) | (uint32_t)b2;
    }
    dev->ops.cs_high(dev->ops.ctx);
    unlock_bus(dev);
    dev->jedec_id = id;
    return id;
}

uint8_t w25q64_dev_read(W25q64Device *dev, uint32_t addr, uint8_t *buf, uint32_t len)
{
    uint32_t i;
    uint8_t ok = 1U;

    if (dev == NULL || buf == NULL || len == 0UL ||
        addr > EFUSE_W25Q_TOTAL_SIZE || len > (EFUSE_W25Q_TOTAL_SIZE - addr)) {
        return 0U;
    }
    if (lock_bus(dev, 50UL) == 0U) {
        return 0U;
    }
    dev->ops.cs_low(dev->ops.ctx);
    if (xfer(dev, W25Q_CMD_READ_DATA, NULL) == 0U || send_addr(dev, addr) == 0U) {
        ok = 0U;
    } else {
        for (i = 0UL; i < len; ++i) {
            if (xfer(dev, 0xFFU, &buf[i]) == 0U) {
                ok = 0U;
                break;
            }
        }
    }
    dev->ops.cs_high(dev->ops.ctx);
    unlock_bus(dev);
    return ok;
}

uint8_t w25q64_dev_write(W25q64Device *dev, uint32_t addr, const uint8_t *buf, uint32_t len)
{
    uint32_t idx = 0UL;

    if (dev == NULL || buf == NULL || len == 0UL ||
        addr > EFUSE_W25Q_TOTAL_SIZE || len > (EFUSE_W25Q_TOTAL_SIZE - addr)) {
        return 0U;
    }
    if (lock_bus(dev, 0xFFFFFFFFUL) == 0U) {
        return 0U;
    }

    while (idx < len) {
        uint32_t page_rem = EFUSE_W25Q_PAGE_SIZE - ((addr + idx) & (EFUSE_W25Q_PAGE_SIZE - 1UL));
        uint32_t chunk = len - idx;
        uint32_t b;

        if (chunk > page_rem) {
            chunk = page_rem;
        }
        if (write_enable(dev) == 0U) {
            unlock_bus(dev);
            return 0U;
        }
        dev->ops.cs_low(dev->ops.ctx);
        if (xfer(dev, W25Q_CMD_PAGE_PROGRAM, NULL) == 0U ||
            send_addr(dev, addr + idx) == 0U) {
            dev->ops.cs_high(dev->ops.ctx);
            unlock_bus(dev);
            return 0U;
        }
        for (b = 0UL; b < chunk; ++b) {
            if (xfer(dev, buf[idx + b], NULL) == 0U) {
                dev->ops.cs_high(dev->ops.ctx);
                unlock_bus(dev);
                return 0U;
            }
        }
        dev->ops.cs_high(dev->ops.ctx);
        if (wait_ready(dev) == 0U) {
            unlock_bus(dev);
            return 0U;
        }
        idx += chunk;
    }

    unlock_bus(dev);
    return 1U;
}

uint8_t w25q64_dev_erase_sector(W25q64Device *dev, uint32_t addr)
{
    return w25q64_dev_erase_range(dev, addr & ~(EFUSE_W25Q_SECTOR_SIZE - 1UL),
                                  EFUSE_W25Q_SECTOR_SIZE);
}

uint8_t w25q64_dev_erase_range(W25q64Device *dev, uint32_t addr, uint32_t len)
{
    uint32_t sec;
    uint32_t end_sec;

    if (dev == NULL || len == 0UL ||
        addr > EFUSE_W25Q_TOTAL_SIZE || len > (EFUSE_W25Q_TOTAL_SIZE - addr)) {
        return 0U;
    }
    if (lock_bus(dev, 0xFFFFFFFFUL) == 0U) {
        return 0U;
    }

    sec = addr & ~(EFUSE_W25Q_SECTOR_SIZE - 1UL);
    end_sec = (addr + len - 1UL) & ~(EFUSE_W25Q_SECTOR_SIZE - 1UL);

    while (sec <= end_sec) {
        if (write_enable(dev) == 0U) {
            unlock_bus(dev);
            return 0U;
        }
        dev->ops.cs_low(dev->ops.ctx);
        if (xfer(dev, W25Q_CMD_SECTOR_ERASE, NULL) == 0U ||
            send_addr(dev, sec) == 0U) {
            dev->ops.cs_high(dev->ops.ctx);
            unlock_bus(dev);
            return 0U;
        }
        dev->ops.cs_high(dev->ops.ctx);
        if (wait_ready(dev) == 0U) {
            unlock_bus(dev);
            return 0U;
        }
        sec += EFUSE_W25Q_SECTOR_SIZE;
    }

    unlock_bus(dev);
    return 1U;
}
