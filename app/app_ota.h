#ifndef EFUSE_APP_OTA_H
#define EFUSE_APP_OTA_H

#include <stdint.h>
#include "boot_engine.h"
#include "ring_buffer.h"
#include "supervisor_logic.h"

typedef void (*OtaSafeStopRequestFn)(void);

void app_ota_init(const BootStorageOps *ops,
                  SupervisorLogic *sup,
                  uint8_t sup_task_id,
                  OtaSafeStopRequestFn req_safe_stop);

RingBuffer *app_ota_rx_ring(void);
void app_ota_task_step(void);
void app_ota_commit_after_safe_state(void);
void app_ota_confirm_boot_health(void);

#endif /* EFUSE_APP_OTA_H */
