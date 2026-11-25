#ifndef EFUSE_PDU_CONTROLLER_H
#define EFUSE_PDU_CONTROLLER_H

#include <stdint.h>
#include "efuse_config.h"

typedef enum {
    PDU_STATE_STANDBY = 0,
    PDU_STATE_SOFT_START,
    PDU_STATE_ACTIVE,
    PDU_STATE_ESTOP,
    PDU_STATE_FAULT,
    PDU_STATE_OTA_HOLD
} PduSystemState;

typedef enum {
    PDU_FAULT_NONE = 0,
    PDU_FAULT_OVP,
    PDU_FAULT_UVLO,
    PDU_FAULT_OVERCURRENT,
    PDU_FAULT_HW_ESTOP,
    PDU_FAULT_EVENT_OVERFLOW
} PduFaultCode;

typedef enum {
    PDU_EVT_POWER_ON = 0,
    PDU_EVT_POWER_OFF,
    PDU_EVT_CHANNEL_CMD,      /* channel = 0..3, arg = 1 (ON) or 0 (OFF) */
    PDU_EVT_ELECTRICAL_TICK,  /* dt_ms, vbus_mv, currents_ma[4] */
    PDU_EVT_HW_ESTOP_TRIP,
    PDU_EVT_HW_ESTOP_RELEASE,
    PDU_EVT_CLEAR_FAULTS,
    PDU_EVT_OTA_PREPARE,
    PDU_EVT_SYSTEM_FAULT
} PduEventType;

typedef struct {
    PduEventType type;
    uint8_t  channel;
    uint8_t  arg;
    uint16_t dt_ms;
    uint16_t vbus_mv;
    uint16_t currents_ma[EFUSE_CHANNEL_COUNT];
} PduEvent;

typedef enum {
    CH_OFF = 0,
    CH_SOFT_START,
    CH_ON,
    CH_TRIPPED
} ChannelState;

typedef struct {
    ChannelState state;
    uint16_t duty_permille;   /* 0..1000 */
    uint16_t current_ma;
    uint16_t oc_timer_ms;
    uint16_t ramp_timer_ms;
    uint8_t  user_enabled;
} ChannelRuntime;

typedef struct {
    uint16_t uvlo_mv;
    uint16_t ovp_mv;
    uint16_t soft_start_ms;
    uint16_t ocp_trip_ms;
    uint16_t ch_limit_ma[EFUSE_CHANNEL_COUNT];
} PduConfig;

typedef struct {
    PduSystemState state;
    PduFaultCode   fault;
    uint8_t        fault_channel;
    uint8_t        estop_active;
    uint8_t        all_outputs_safe;
    uint8_t        channel_mask;
    uint16_t       vbus_mv;
    uint32_t       total_current_ma;
    uint32_t       uptime_ms;
    ChannelRuntime channels[EFUSE_CHANNEL_COUNT];
} PduSnapshot;

typedef struct {
    PduConfig   cfg;
    PduSnapshot snapshot;
} PduController;

void pdu_config_defaults(PduConfig *cfg);
void pdu_controller_init(PduController *ctrl, const PduConfig *cfg);

/* Returns bitmask: bit 0 = snapshot changed, bit 1 = new fault/trip occurred. */
uint8_t pdu_controller_dispatch(PduController *ctrl, const PduEvent *event);

const char *pdu_state_text(PduSystemState state);
const char *pdu_fault_text(PduFaultCode fault);

#endif /* EFUSE_PDU_CONTROLLER_H */
