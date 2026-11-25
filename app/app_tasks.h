#ifndef EFUSE_APP_TASKS_H
#define EFUSE_APP_TASKS_H

#include <stdint.h>
#include "efuse_config.h"

typedef enum {
    SUP_TASK_CONTROL = 0,
    SUP_TASK_OTA,
    SUP_TASK_COUNT
} AppSupTaskId;

typedef struct {
    uint32_t event_overflow_count;
    uint16_t queue_min_free_slots;
    uint16_t control_stack_min_words;
    uint16_t supervisor_stack_min_words;
    uint16_t ui_stack_min_words;
    uint16_t ota_stack_min_words;
    uint8_t  system_state;
    uint8_t  fault_code;
    uint8_t  boot_confirmed;
} AppDiagnostics;

extern volatile AppDiagnostics g_app_diagnostics;

void app_tasks_start(void);

#endif /* EFUSE_APP_TASKS_H */
