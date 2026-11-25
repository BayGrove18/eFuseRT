#include "image_contract.h"

#include <stddef.h>
#include "crc.h"

void efuse_image_header_build(EfuseImageHeader *hdr,
                              uint32_t fw_version,
                              uint32_t security_epoch,
                              uint32_t image_size,
                              uint32_t image_crc32,
                              uint32_t target_addr)
{
    if (hdr == NULL) {
        return;
    }
    hdr->magic = EFUSE_IMAGE_MAGIC;
    hdr->schema = EFUSE_IMAGE_SCHEMA;
    hdr->fw_version = fw_version;
    hdr->security_epoch = security_epoch;
    hdr->image_size = image_size;
    hdr->image_crc32 = image_crc32;
    hdr->target_addr = target_addr;
    hdr->header_crc32 = efuse_crc32((const uint8_t *)hdr,
                                    sizeof(EfuseImageHeader) - sizeof(uint32_t));
}

uint8_t efuse_image_header_is_valid(const EfuseImageHeader *hdr,
                                    uint32_t max_image_size,
                                    uint32_t expected_target_addr)
{
    uint32_t calc_crc;

    if (hdr == NULL) {
        return 0U;
    }
    if (hdr->magic != EFUSE_IMAGE_MAGIC ||
        hdr->schema != EFUSE_IMAGE_SCHEMA ||
        hdr->image_size == 0UL ||
        hdr->image_size > max_image_size ||
        (hdr->image_size & 3UL) != 0UL ||
        hdr->target_addr != expected_target_addr) {
        return 0U;
    }
    calc_crc = efuse_crc32((const uint8_t *)hdr,
                           sizeof(EfuseImageHeader) - sizeof(uint32_t));
    return (uint8_t)(calc_crc == hdr->header_crc32);
}

uint8_t efuse_app_vector_is_valid(uint32_t initial_msp,
                                  uint32_t reset_handler,
                                  uint32_t app_start,
                                  uint32_t app_end,
                                  uint32_t ram_start,
                                  uint32_t ram_end)
{
    uint32_t entry_addr;

    /* ARMv7-M requires 8-byte aligned initial MSP inside SRAM bounds */
    if (initial_msp < (ram_start + 8UL) ||
        initial_msp > ram_end ||
        (initial_msp & 7UL) != 0UL) {
        return 0U;
    }
    /* Thumb bit (LSB) must be 1 for Cortex-M4 */
    if ((reset_handler & 1UL) == 0UL) {
        return 0U;
    }
    entry_addr = reset_handler & ~1UL;
    if (entry_addr < app_start || entry_addr >= app_end) {
        return 0U;
    }
    return 1U;
}

uint8_t efuse_version_allowed(uint32_t new_version,
                              uint32_t current_version,
                              uint8_t allow_same)
{
    if (allow_same != 0U) {
        return (uint8_t)(new_version >= current_version);
    }
    return (uint8_t)(new_version > current_version);
}
