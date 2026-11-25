#ifndef EFUSE_APP_POWER_H
#define EFUSE_APP_POWER_H

#include <stdint.h>
#include "pdu_controller.h"

typedef struct {
    uint32_t stop_count;
    uint32_t stop_suppressed_ticks;
    uint8_t  backlight_on;
} PowerStats;

void app_power_init(void);
void app_power_set_state(PduSystemState state);
void app_power_set_ota_active(uint8_t active);
void app_power_notify_user_activity(uint32_t now_ms);
void app_power_update_backlight(uint32_t now_ms);
PowerStats app_power_get_stats(void);

#endif /* EFUSE_APP_POWER_H */
