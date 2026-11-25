#include "pdu_controller.h"

#include <stddef.h>
#include <string.h>

static void update_output_flags(PduSnapshot *snap)
{
    uint8_t mask = 0U;
    uint8_t safe = 1U;
    uint8_t i;

    for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
        if (snap->channels[i].state == CH_ON ||
            snap->channels[i].state == CH_SOFT_START ||
            snap->channels[i].duty_permille > 0U) {
            mask |= (uint8_t)(1U << i);
            safe = 0U;
        }
    }
    snap->channel_mask = mask;
    snap->all_outputs_safe = safe;
}

static void cut_all_channels(PduSnapshot *snap, ChannelState ch_state)
{
    uint8_t i;
    for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
        snap->channels[i].state = ch_state;
        snap->channels[i].duty_permille = 0U;
        snap->channels[i].oc_timer_ms = 0U;
        snap->channels[i].ramp_timer_ms = 0U;
        snap->channels[i].user_enabled = 0U;
    }
    update_output_flags(snap);
}

static void enable_channel(ChannelRuntime *ch, uint16_t soft_start_ms)
{
    ch->user_enabled = 1U;
    ch->oc_timer_ms = 0U;
    ch->ramp_timer_ms = 0U;
    if (soft_start_ms == 0U) {
        ch->state = CH_ON;
        ch->duty_permille = 1000U;
    } else {
        ch->state = CH_SOFT_START;
        ch->duty_permille = 0U;
    }
}

void pdu_config_defaults(PduConfig *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->uvlo_mv = EFUSE_VBUS_UVLO_MV;
    cfg->ovp_mv = EFUSE_VBUS_OVP_MV;
    cfg->soft_start_ms = EFUSE_SOFT_START_MS;
    cfg->ocp_trip_ms = EFUSE_OCP_TRIP_MS;
    cfg->ch_limit_ma[0] = EFUSE_CH0_LIMIT_MA;
    cfg->ch_limit_ma[1] = EFUSE_CH1_LIMIT_MA;
    cfg->ch_limit_ma[2] = EFUSE_CH2_LIMIT_MA;
    cfg->ch_limit_ma[3] = EFUSE_CH3_LIMIT_MA;
}

void pdu_controller_init(PduController *ctrl, const PduConfig *cfg)
{
    if (ctrl == NULL) {
        return;
    }
    memset(ctrl, 0, sizeof(*ctrl));
    if (cfg != NULL) {
        ctrl->cfg = *cfg;
    } else {
        pdu_config_defaults(&ctrl->cfg);
    }
    ctrl->snapshot.state = PDU_STATE_STANDBY;
    ctrl->snapshot.fault = PDU_FAULT_NONE;
    ctrl->snapshot.fault_channel = 0xFFU;
    ctrl->snapshot.vbus_mv = EFUSE_VBUS_NOMINAL_MV;
    ctrl->snapshot.all_outputs_safe = 1U;
}

static uint8_t handle_electrical_tick(PduController *ctrl, const PduEvent *event)
{
    PduSnapshot *snap = &ctrl->snapshot;
    const PduConfig *cfg = &ctrl->cfg;
    uint16_t dt = (event->dt_ms == 0U) ? 1U : event->dt_ms;
    uint32_t total_ma = 0UL;
    uint8_t any_ramping = 0U;
    uint8_t any_enabled = 0U;
    uint8_t i;

    snap->vbus_mv = event->vbus_mv;
    snap->uptime_ms += dt;

    for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
        snap->channels[i].current_ma = event->currents_ma[i];
        total_ma += event->currents_ma[i];
    }
    snap->total_current_ma = total_ma;

    if (snap->state != PDU_STATE_SOFT_START && snap->state != PDU_STATE_ACTIVE) {
        return 0U;
    }

    /* 1. Bus Over-Voltage / Under-Voltage protection */
    if (event->vbus_mv > cfg->ovp_mv) {
        cut_all_channels(snap, CH_TRIPPED);
        snap->state = PDU_STATE_FAULT;
        snap->fault = PDU_FAULT_OVP;
        snap->fault_channel = 0xFFU;
        return 1U;
    }
    if (event->vbus_mv < cfg->uvlo_mv) {
        cut_all_channels(snap, CH_TRIPPED);
        snap->state = PDU_STATE_FAULT;
        snap->fault = PDU_FAULT_UVLO;
        snap->fault_channel = 0xFFU;
        return 1U;
    }

    /* 2. PWM soft-start ramp & definite-time overcurrent protection */
    for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
        ChannelRuntime *ch = &snap->channels[i];
        if (ch->state == CH_SOFT_START) {
            uint32_t next_ramp = (uint32_t)ch->ramp_timer_ms + dt;
            if (next_ramp >= cfg->soft_start_ms) {
                ch->ramp_timer_ms = cfg->soft_start_ms;
                ch->duty_permille = 1000U;
                ch->state = CH_ON;
            } else {
                ch->ramp_timer_ms = (uint16_t)next_ramp;
                ch->duty_permille = (uint16_t)((next_ramp * 1000UL) / cfg->soft_start_ms);
                any_ramping = 1U;
            }
        }

        if (ch->state == CH_SOFT_START || ch->state == CH_ON) {
            any_enabled = 1U;
            if (event->currents_ma[i] > cfg->ch_limit_ma[i]) {
                ch->oc_timer_ms = (uint16_t)(ch->oc_timer_ms + dt);
                if (ch->oc_timer_ms >= cfg->ocp_trip_ms) {
                    cut_all_channels(snap, CH_TRIPPED);
                    snap->state = PDU_STATE_FAULT;
                    snap->fault = PDU_FAULT_OVERCURRENT;
                    snap->fault_channel = i;
                    return 1U;
                }
            } else {
                ch->oc_timer_ms = 0U;
            }
        }
    }

    if (any_enabled != 0U) {
        snap->state = (any_ramping != 0U) ? PDU_STATE_SOFT_START : PDU_STATE_ACTIVE;
    }
    update_output_flags(snap);
    return 0U;
}

uint8_t pdu_controller_dispatch(PduController *ctrl, const PduEvent *event)
{
    PduSnapshot before;
    PduSnapshot *snap;
    uint8_t tripped = 0U;
    uint8_t changed;

    if (ctrl == NULL || event == NULL) {
        return 0U;
    }

    snap = &ctrl->snapshot;
    before = *snap;

    switch (event->type) {
    case PDU_EVT_POWER_ON:
        if (snap->state == PDU_STATE_STANDBY &&
            snap->estop_active == 0U &&
            snap->fault == PDU_FAULT_NONE &&
            snap->vbus_mv >= ctrl->cfg.uvlo_mv &&
            snap->vbus_mv <= ctrl->cfg.ovp_mv) {
            uint8_t i;
            for (i = 0U; i < EFUSE_CHANNEL_COUNT; ++i) {
                enable_channel(&snap->channels[i], ctrl->cfg.soft_start_ms);
            }
            snap->state = (ctrl->cfg.soft_start_ms == 0U) ? PDU_STATE_ACTIVE : PDU_STATE_SOFT_START;
            update_output_flags(snap);
        }
        break;

    case PDU_EVT_POWER_OFF:
        if (snap->state == PDU_STATE_SOFT_START || snap->state == PDU_STATE_ACTIVE) {
            cut_all_channels(snap, CH_OFF);
            snap->state = PDU_STATE_STANDBY;
        }
        break;

    case PDU_EVT_CHANNEL_CMD:
        if (event->channel < EFUSE_CHANNEL_COUNT &&
            snap->state != PDU_STATE_ESTOP &&
            snap->state != PDU_STATE_FAULT &&
            snap->state != PDU_STATE_OTA_HOLD) {
            if (event->arg != 0U) {
                if (snap->estop_active == 0U) {
                    enable_channel(&snap->channels[event->channel], ctrl->cfg.soft_start_ms);
                    snap->state = (ctrl->cfg.soft_start_ms == 0U) ? PDU_STATE_ACTIVE : PDU_STATE_SOFT_START;
                }
            } else {
                snap->channels[event->channel].state = CH_OFF;
                snap->channels[event->channel].duty_permille = 0U;
                snap->channels[event->channel].oc_timer_ms = 0U;
                snap->channels[event->channel].user_enabled = 0U;
            }
            update_output_flags(snap);
            if (snap->all_outputs_safe != 0U) {
                snap->state = PDU_STATE_STANDBY;
            }
        }
        break;

    case PDU_EVT_ELECTRICAL_TICK:
        tripped = handle_electrical_tick(ctrl, event);
        break;

    case PDU_EVT_HW_ESTOP_TRIP:
        snap->estop_active = 1U;
        cut_all_channels(snap, CH_TRIPPED);
        snap->fault = PDU_FAULT_HW_ESTOP;
        snap->fault_channel = 0xFFU;
        snap->state = PDU_STATE_ESTOP;
        tripped = 1U;
        break;

    case PDU_EVT_HW_ESTOP_RELEASE:
        snap->estop_active = 0U;
        break;

    case PDU_EVT_CLEAR_FAULTS:
        if (snap->estop_active == 0U &&
            snap->state != PDU_STATE_OTA_HOLD &&
            snap->fault != PDU_FAULT_EVENT_OVERFLOW &&
            snap->vbus_mv >= ctrl->cfg.uvlo_mv &&
            snap->vbus_mv <= ctrl->cfg.ovp_mv) {
            cut_all_channels(snap, CH_OFF);
            snap->fault = PDU_FAULT_NONE;
            snap->fault_channel = 0xFFU;
            snap->state = PDU_STATE_STANDBY;
        }
        break;

    case PDU_EVT_OTA_PREPARE:
        cut_all_channels(snap, CH_OFF);
        snap->state = PDU_STATE_OTA_HOLD;
        break;

    case PDU_EVT_SYSTEM_FAULT:
        cut_all_channels(snap, CH_TRIPPED);
        snap->fault = (event->arg != 0U) ? (PduFaultCode)event->arg : PDU_FAULT_EVENT_OVERFLOW;
        snap->fault_channel = 0xFFU;
        snap->state = PDU_STATE_FAULT;
        tripped = 1U;
        break;

    default:
        break;
    }

    changed = (uint8_t)(memcmp(&before, snap, sizeof(PduSnapshot)) != 0);
    return (uint8_t)((changed != 0U ? 1U : 0U) | (tripped != 0U ? 2U : 0U));
}

const char *pdu_state_text(PduSystemState state)
{
    switch (state) {
    case PDU_STATE_STANDBY:    return "STANDBY";
    case PDU_STATE_SOFT_START: return "SOFT_START";
    case PDU_STATE_ACTIVE:     return "ACTIVE";
    case PDU_STATE_ESTOP:      return "ESTOP";
    case PDU_STATE_FAULT:      return "FAULT";
    case PDU_STATE_OTA_HOLD:   return "OTA_HOLD";
    default:                   return "UNKNOWN";
    }
}

const char *pdu_fault_text(PduFaultCode fault)
{
    switch (fault) {
    case PDU_FAULT_NONE:           return "NONE";
    case PDU_FAULT_OVP:            return "OVP";
    case PDU_FAULT_UVLO:           return "UVLO";
    case PDU_FAULT_OVERCURRENT:    return "OVERCURR";
    case PDU_FAULT_HW_ESTOP:       return "HW_ESTOP";
    case PDU_FAULT_EVENT_OVERFLOW: return "EVT_OVF";
    default:                       return "UNKNOWN";
    }
}
