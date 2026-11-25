#ifndef EFUSE_SUPERVISOR_LOGIC_H
#define EFUSE_SUPERVISOR_LOGIC_H

#include <stdint.h>

#define SUPERVISOR_MAX_TASKS 8U

typedef struct {
    uint8_t  registered;
    uint8_t  active;         /* 0 = idle/event-gated task exempted from heartbeat */
    uint8_t  long_op_active;
    uint8_t  faulted;
    uint32_t heartbeat;
    uint32_t last_heartbeat;
    uint32_t stall_ms;
    uint32_t timeout_ms;
    uint32_t long_op_elapsed_ms;
    uint32_t long_op_max_ms;
} SupervisorSlot;

typedef struct {
    SupervisorSlot slots[SUPERVISOR_MAX_TASKS];
    uint8_t fault_latched;
    uint8_t fault_task_id;
} SupervisorLogic;

void supervisor_logic_init(SupervisorLogic *sup);
uint8_t supervisor_logic_register(SupervisorLogic *sup,
                                  uint8_t task_id,
                                  uint32_t timeout_ms,
                                  uint8_t initially_active);
void supervisor_logic_set_active(SupervisorLogic *sup, uint8_t task_id, uint8_t active);
void supervisor_logic_report(SupervisorLogic *sup, uint8_t task_id);
void supervisor_logic_begin_long_op(SupervisorLogic *sup, uint8_t task_id, uint32_t max_ms);
void supervisor_logic_end_long_op(SupervisorLogic *sup, uint8_t task_id);

/* Returns 1 if all supervised active tasks are healthy (safe to feed IWDG), 0 on stall. */
uint8_t supervisor_logic_evaluate(SupervisorLogic *sup, uint32_t dt_ms);

#endif /* EFUSE_SUPERVISOR_LOGIC_H */
