#ifndef EFUSE_IMAGE_CONTRACT_H
#define EFUSE_IMAGE_CONTRACT_H

#include <stdint.h>

#define EFUSE_IMAGE_MAGIC   0x45465553UL /* "EFUS" */
#define EFUSE_IMAGE_SCHEMA  1UL

/* Naturally 4-byte aligned, zero implicit padding, 32 bytes total. */
typedef struct {
    uint32_t magic;
    uint32_t schema;
    uint32_t fw_version;
    uint32_t security_epoch;
    uint32_t image_size;
    uint32_t image_crc32;
    uint32_t target_addr;
    uint32_t header_crc32;
} EfuseImageHeader;

_Static_assert(sizeof(EfuseImageHeader) == 32U, "EfuseImageHeader must be 32 bytes");

void efuse_image_header_build(EfuseImageHeader *hdr,
                              uint32_t fw_version,
                              uint32_t security_epoch,
                              uint32_t image_size,
                              uint32_t image_crc32,
                              uint32_t target_addr);

uint8_t efuse_image_header_is_valid(const EfuseImageHeader *hdr,
                                    uint32_t max_image_size,
                                    uint32_t expected_target_addr);

uint8_t efuse_app_vector_is_valid(uint32_t initial_msp,
                                  uint32_t reset_handler,
                                  uint32_t app_start,
                                  uint32_t app_end,
                                  uint32_t ram_start,
                                  uint32_t ram_end);

uint8_t efuse_version_allowed(uint32_t new_version,
                              uint32_t current_version,
                              uint8_t allow_same);

#endif /* EFUSE_IMAGE_CONTRACT_H */
