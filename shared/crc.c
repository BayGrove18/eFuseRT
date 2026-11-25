#include "crc.h"

uint16_t efuse_crc16_ccitt(uint16_t init, const uint8_t *data, size_t len)
{
    uint16_t crc = init;
    size_t i;

    if (data == NULL && len != 0U) {
        return crc;
    }
    for (i = 0U; i < len; ++i) {
        uint8_t bit;
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0U; bit < 8U; ++bit) {
            if ((crc & 0x8000U) != 0U) {
                crc = (uint16_t)((crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

uint32_t efuse_crc32_init(void)
{
    return 0xFFFFFFFFUL;
}

uint32_t efuse_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    size_t i;

    if (data == NULL && len != 0U) {
        return crc;
    }
    for (i = 0U; i < len; ++i) {
        uint8_t bit;
        crc ^= (uint32_t)data[i];
        for (bit = 0U; bit < 8U; ++bit) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1) ^ 0xEDB88320UL;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

uint32_t efuse_crc32_finalize(uint32_t crc)
{
    return crc ^ 0xFFFFFFFFUL;
}

uint32_t efuse_crc32(const uint8_t *data, size_t len)
{
    return efuse_crc32_finalize(efuse_crc32_update(efuse_crc32_init(), data, len));
}
