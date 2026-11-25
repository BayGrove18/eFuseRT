#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "efuse_config.h"
#include "fault_log.h"
#include "fdcan_protocol.h"
#include "pdu_controller.h"
#include "supervisor_logic.h"
#include "w25q64.h"

#define TEST_SECTOR_BYTES EFUSE_W25Q_SECTOR_SIZE

typedef struct {
    uint8_t mem[TEST_SECTOR_BYTES];
    uint8_t cmd_state;
    uint8_t cmd;
    uint8_t addr_bytes_left;
    uint32_t addr;
    uint8_t page_buf[EFUSE_W25Q_PAGE_SIZE];
    uint8_t page_offset;
    uint8_t cs_is_low;
    uint8_t force_busy_forever;
    uint32_t fake_ms;
} MockW25Q;

static void mock_cs_low(void *ctx)
{
    MockW25Q *m = (MockW25Q *)ctx;
    m->cs_is_low = 1U;
    m->cmd_state = 0U;
}

static void mock_cs_high(void *ctx)
{
    MockW25Q *m = (MockW25Q *)ctx;
    if (m->cs_is_low != 0U && m->cmd == 0x02U && m->cmd_state == 3U) {
        uint32_t base = (m->addr & ~(EFUSE_W25Q_PAGE_SIZE - 1UL)) % TEST_SECTOR_BYTES;
        uint32_t i;
        for (i = 0U; i < EFUSE_W25Q_PAGE_SIZE; ++i) {
            m->mem[base + i] &= m->page_buf[i];
        }
    }
    m->cs_is_low = 0U;
}

static uint8_t mock_spi_xfer(uint8_t tx, uint8_t *rx, void *ctx)
{
    MockW25Q *m = (MockW25Q *)ctx;
    uint8_t out = 0xFFU;

    if (m->cmd_state == 0U) {
        m->cmd = tx;
        if (tx == 0x9FU) {
            m->cmd_state = 10U;
        } else if (tx == 0x05U) {
            m->cmd_state = 20U;
        } else if (tx == 0x03U || tx == 0x02U || tx == 0x20U) {
            m->cmd_state = 1U;
            m->addr_bytes_left = 3U;
            m->addr = 0UL;
        }
    } else if (m->cmd_state == 1U) {
        m->addr = (m->addr << 8) | tx;
        if (--m->addr_bytes_left == 0U) {
            if (m->cmd == 0x20U) {
                memset(m->mem, 0xFF, TEST_SECTOR_BYTES);
                m->cmd_state = 99U;
            } else if (m->cmd == 0x02U) {
                memset(m->page_buf, 0xFF, sizeof(m->page_buf));
                m->page_offset = (uint8_t)(m->addr & 0xFFU);
                m->cmd_state = 3U;
            } else {
                m->cmd_state = 2U;
            }
        }
    } else if (m->cmd_state == 2U) {
        out = m->mem[m->addr % TEST_SECTOR_BYTES];
        m->addr++;
    } else if (m->cmd_state == 3U) {
        m->page_buf[m->page_offset++] = tx;
    } else if (m->cmd_state >= 10U && m->cmd_state <= 12U) {
        static const uint8_t id[3] = {0xEFU, 0x40U, 0x17U};
        out = id[m->cmd_state - 10U];
        m->cmd_state++;
    } else if (m->cmd_state == 20U) {
        out = m->force_busy_forever != 0U ? 0x01U : 0x00U;
    }

    if (rx != NULL) {
        *rx = out;
    }
    return 1U;
}

static void mock_delay_ms(uint32_t ms, void *ctx) { ((MockW25Q *)ctx)->fake_ms += ms; }
static uint32_t mock_get_ms(void *ctx) { return ((MockW25Q *)ctx)->fake_ms; }

static uint8_t fl_read(uint32_t addr, uint8_t *buf, uint32_t len, void *ctx)
{
    return w25q64_dev_read((W25q64Device *)ctx, addr, buf, len);
}
static uint8_t fl_write(uint32_t addr, const uint8_t *buf, uint32_t len, void *ctx)
{
    return w25q64_dev_write((W25q64Device *)ctx, addr, buf, len);
}
static uint8_t fl_erase(uint32_t addr, void *ctx)
{
    return w25q64_dev_erase_sector((W25q64Device *)ctx, addr);
}

static void step_elec(PduController *ctrl, uint16_t vbus_mv,
                      uint16_t i0, uint16_t i1, uint16_t i2, uint16_t i3, uint16_t dt_ms)
{
    PduEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = PDU_EVT_ELECTRICAL_TICK;
    evt.dt_ms = dt_ms;
    evt.vbus_mv = vbus_mv;
    evt.currents_ma[0] = i0;
    evt.currents_ma[1] = i1;
    evt.currents_ma[2] = i2;
    evt.currents_ma[3] = i3;
    (void)pdu_controller_dispatch(ctrl, &evt);
}

static void test_pdu_soft_start_and_protections(void)
{
    PduController ctrl;
    PduEvent evt;
    uint32_t ms;

    pdu_controller_init(&ctrl, NULL);
    memset(&evt, 0, sizeof(evt));
    evt.type = PDU_EVT_POWER_ON;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_SOFT_START);
    assert(ctrl.snapshot.channels[0].duty_permille == 0U);

    for (ms = 0U; ms < EFUSE_SOFT_START_MS; ++ms) {
        step_elec(&ctrl, 12000U, 500U, 500U, 1000U, 400U, 1U);
    }
    assert(ctrl.snapshot.state == PDU_STATE_ACTIVE);
    assert(ctrl.snapshot.channels[0].duty_permille == 1000U);
    assert(ctrl.snapshot.all_outputs_safe == 0U);

    /* Transient spike < 50 ms resets when current returns to normal */
    for (ms = 0U; ms < 20U; ++ms) {
        step_elec(&ctrl, 12000U, 500U, 2500U, 1000U, 400U, 1U);
    }
    assert(ctrl.snapshot.state == PDU_STATE_ACTIVE);
    step_elec(&ctrl, 12000U, 500U, 1000U, 1000U, 400U, 1U);
    assert(ctrl.snapshot.channels[1].oc_timer_ms == 0U);

    /* Sustained overcurrent >= 50 ms trips CH1 */
    for (ms = 0U; ms < EFUSE_OCP_TRIP_MS; ++ms) {
        step_elec(&ctrl, 12000U, 500U, 2500U, 1000U, 400U, 1U);
    }
    assert(ctrl.snapshot.state == PDU_STATE_FAULT);
    assert(ctrl.snapshot.fault == PDU_FAULT_OVERCURRENT);
    assert(ctrl.snapshot.fault_channel == 1U);
    assert(ctrl.snapshot.all_outputs_safe == 1U);

    /* Clear fault, restart, then test OVP & E-Stop */
    evt.type = PDU_EVT_CLEAR_FAULTS;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_STANDBY);

    evt.type = PDU_EVT_POWER_ON;
    pdu_controller_dispatch(&ctrl, &evt);
    step_elec(&ctrl, 15500U, 500U, 500U, 1000U, 400U, 5U);
    assert(ctrl.snapshot.state == PDU_STATE_FAULT);
    assert(ctrl.snapshot.fault == PDU_FAULT_OVP);

    evt.type = PDU_EVT_HW_ESTOP_TRIP;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_ESTOP);
    evt.type = PDU_EVT_CLEAR_FAULTS;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_ESTOP); /* Cannot clear while E-Stop held */

    evt.type = PDU_EVT_HW_ESTOP_RELEASE;
    pdu_controller_dispatch(&ctrl, &evt);
    step_elec(&ctrl, 12000U, 0U, 0U, 0U, 0U, 5U);
    evt.type = PDU_EVT_CLEAR_FAULTS;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_STANDBY);

    evt.type = PDU_EVT_OTA_PREPARE;
    pdu_controller_dispatch(&ctrl, &evt);
    assert(ctrl.snapshot.state == PDU_STATE_OTA_HOLD);
    assert(ctrl.snapshot.all_outputs_safe == 1U);
}

static void test_fdcan_codec(void)
{
    PduController ctrl;
    PduEvent evt;
    uint8_t telem[8];
    uint8_t cmd[4];

    pdu_controller_init(&ctrl, NULL);
    ctrl.snapshot.vbus_mv = 12340U;
    ctrl.snapshot.total_current_ma = 2500UL;
    ctrl.snapshot.channel_mask = 0x0FU;
    fdcan_encode_telemetry(&ctrl.snapshot, telem);
    assert((uint16_t)(telem[4] | ((uint16_t)telem[5] << 8)) == 12340U);
    assert((uint16_t)(telem[6] | ((uint16_t)telem[7] << 8)) == 2500U);
    assert(telem[2] == 0x0FU);

    /* Valid CHANNEL_SET command */
    cmd[0] = FDCAN_CMD_CHANNEL_SET;
    cmd[1] = 2U;
    cmd[2] = 1U;
    cmd[3] = (uint8_t)(cmd[0] ^ cmd[1] ^ cmd[2]);
    assert(fdcan_decode_command(FDCAN_ID_COMMAND, cmd, 4U, &evt) != 0U);
    assert(evt.type == PDU_EVT_CHANNEL_CMD && evt.channel == 2U && evt.arg == 1U);

    /* Bad checksum / wrong ID rejected */
    cmd[3] ^= 1U;
    assert(fdcan_decode_command(FDCAN_ID_COMMAND, cmd, 4U, &evt) == 0U);
    cmd[3] ^= 1U;
    assert(fdcan_decode_command(0x300UL, cmd, 4U, &evt) == 0U);
}

static void test_w25q64_and_fault_log(void)
{
    MockW25Q hw;
    W25q64Device dev;
    FaultLog log;
    FaultLogEntry latest;
    uint8_t wr[300];
    uint8_t rd[300];
    uint32_t i;

    memset(&hw, 0, sizeof(hw));
    memset(hw.mem, 0xFF, sizeof(hw.mem));
    w25q64_dev_init(&dev, (W25q64BusOps){
        .cs_low = mock_cs_low,
        .cs_high = mock_cs_high,
        .spi_xfer = mock_spi_xfer,
        .delay_ms = mock_delay_ms,
        .get_ms = mock_get_ms,
        .ctx = &hw
    });

    assert(w25q64_dev_read_id(&dev) == 0xEF4017UL);
    for (i = 0U; i < sizeof(wr); ++i) {
        wr[i] = (uint8_t)(i ^ 0xA5U);
    }
    assert(w25q64_dev_write(&dev, 250UL, wr, sizeof(wr)) != 0U);
    assert(w25q64_dev_read(&dev, 250UL, rd, sizeof(rd)) != 0U);
    assert(memcmp(wr, rd, sizeof(wr)) == 0);

    hw.force_busy_forever = 1U;
    assert(w25q64_dev_erase_sector(&dev, 0UL) == 0U);
    hw.force_busy_forever = 0U;
    assert(w25q64_dev_erase_sector(&dev, 0UL) != 0U);

    assert(fault_log_init(&log, (FaultLogOps){
        .read = fl_read,
        .write = fl_write,
        .erase_sector = fl_erase,
        .ctx = &dev
    }, 0UL) != 0U);

    for (i = 0U; i < 180U; ++i) {
        assert(fault_log_append(&log, 1000UL + i, PDU_FAULT_OVERCURRENT,
                                (uint8_t)(i & 3U), 12000U, (uint16_t)(2100U + i)) != 0U);
    }
    assert(fault_log_init(&log, (FaultLogOps){
        .read = fl_read,
        .write = fl_write,
        .erase_sector = fl_erase,
        .ctx = &dev
    }, 0UL) != 0U);
    assert(fault_log_read_latest(&log, &latest) != 0U);
    assert(latest.sequence == 180UL);
    assert(latest.current_ma == 2279U);
}

static void test_supervisor(void)
{
    SupervisorLogic sup;
    uint32_t i;

    supervisor_logic_init(&sup);
    assert(supervisor_logic_register(&sup, 0U, 500U, 1U) != 0U);
    assert(supervisor_logic_register(&sup, 1U, 500U, 0U) != 0U);

    supervisor_logic_set_active(&sup, 1U, 1U);
    supervisor_logic_begin_long_op(&sup, 1U, 2000U);
    for (i = 0U; i < 6U; ++i) {
        supervisor_logic_report(&sup, 0U);
        assert(supervisor_logic_evaluate(&sup, 250U) != 0U);
    }
    supervisor_logic_end_long_op(&sup, 1U);
    supervisor_logic_set_active(&sup, 1U, 0U);

    assert(supervisor_logic_evaluate(&sup, 250U) != 0U);
    assert(supervisor_logic_evaluate(&sup, 250U) != 0U);
    assert(supervisor_logic_evaluate(&sup, 250U) == 0U);
}

int main(void)
{
    test_pdu_soft_start_and_protections();
    test_fdcan_codec();
    test_w25q64_and_fault_log();
    test_supervisor();
    puts("test_pdu passed");
    return 0;
}
