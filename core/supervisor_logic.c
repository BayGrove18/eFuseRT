#include "supervisor_logic.h"

#include <stddef.h>
#include <string.h>

void supervisor_logic_init(SupervisorLogic *sup)
{
    if (sup == NULL) {
        return;
    }
    memset(sup, 0, sizeof(*sup));
    sup->fault_task_id = 0xFFU;
}

uint8_t supervisor_logic_register(SupervisorLogic *sup,
                                  uint8_t task_id,
                                  uint32_t timeout_ms,
                                  uint8_t initially_active)
{
    if (sup == NULL || task_id >= SUPERVISOR_MAX_TASKS || timeout_ms == 0UL) {
        return 0U;
    }
    sup->slots[task_id].registered = 1U;
    sup->slots[task_id].active = initially_active;
    sup->slots[task_id].long_op_active = 0U;
    sup->slots[task_id].faulted = 0U;
    sup->slots[task_id].heartbeat = 0UL;
    sup->slots[task_id].last_heartbeat = 0UL;
    sup->slots[task_id].stall_ms = 0UL;
    sup->slots[task_id].timeout_ms = timeout_ms;
    sup->slots[task_id].long_op_elapsed_ms = 0UL;
    sup->slots[task_id].long_op_max_ms = 0UL;
    return 1U;
}

void supervisor_logic_set_active(SupervisorLogic *sup, uint8_t task_id, uint8_t active)
{
    if (sup == NULL || task_id >= SUPERVISOR_MAX_TASKS || sup->slots[task_id].registered == 0U) {
        return;
    }
    sup->slots[task_id].active = active;
    sup->slots[task_id].stall_ms = 0UL;
}

void supervisor_logic_report(SupervisorLogic *sup, uint8_t task_id)
{
    if (sup == NULL || task_id >= SUPERVISOR_MAX_TASKS || sup->slots[task_id].registered == 0U) {
        return;
    }
    ++sup->slots[task_id].heartbeat;
}

void supervisor_logic_begin_long_op(SupervisorLogic *sup, uint8_t task_id, uint32_t max_ms)
{
    if (sup == NULL || task_id >= SUPERVISOR_MAX_TASKS || sup->slots[task_id].registered == 0U) {
        return;
    }
    sup->slots[task_id].long_op_active = 1U;
    sup->slots[task_id].long_op_elapsed_ms = 0UL;
    sup->slots[task_id].long_op_max_ms = max_ms;
    sup->slots[task_id].stall_ms = 0UL;
}

void supervisor_logic_end_long_op(SupervisorLogic *sup, uint8_t task_id)
{
    if (sup == NULL || task_id >= SUPERVISOR_MAX_TASKS || sup->slots[task_id].registered == 0U) {
        return;
    }
    sup->slots[task_id].long_op_active = 0U;
    sup->slots[task_id].long_op_elapsed_ms = 0UL;
    sup->slots[task_id].stall_ms = 0UL;
    ++sup->slots[task_id].heartbeat;
}

uint8_t supervisor_logic_evaluate(SupervisorLogic *sup, uint32_t dt_ms)
{
    uint8_t i;

    if (sup == NULL) {
        return 0U;
    }
    if (sup->fault_latched != 0U) {
        return 0U;
    }

    for (i = 0U; i < SUPERVISOR_MAX_TASKS; ++i) {
        SupervisorSlot *slot = &sup->slots[i];

        if (slot->registered == 0U) {
            continue;
        }

        if (slot->heartbeat != slot->last_heartbeat) {
            slot->last_heartbeat = slot->heartbeat;
            slot->stall_ms = 0UL;
            continue;
        }

        if (slot->active == 0U && slot->long_op_active == 0U) {
            continue;
        }

        if (slot->long_op_active != 0U) {
            slot->long_op_elapsed_ms += dt_ms;
            if (slot->long_op_elapsed_ms > slot->long_op_max_ms) {
                slot->faulted = 1U;
                sup->fault_latched = 1U;
                sup->fault_task_id = i;
                return 0U;
            }
            continue;
        }

        slot->stall_ms += dt_ms;
        if (slot->stall_ms > slot->timeout_ms) {
            slot->faulted = 1U;
            sup->fault_latched = 1U;
            sup->fault_task_id = i;
            return 0U;
        }
    }

    return 1U;
}
