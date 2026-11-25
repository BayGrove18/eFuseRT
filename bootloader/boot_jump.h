#ifndef EFUSE_BOOT_JUMP_H
#define EFUSE_BOOT_JUMP_H

#include <stdint.h>

uint8_t boot_jump_to_app(uint32_t app_base_addr);

#endif /* EFUSE_BOOT_JUMP_H */
