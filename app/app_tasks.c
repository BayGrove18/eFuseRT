#include "app_tasks.h"

#include <string.h>
#include "app_ota.h"
#include "app_power.h"
#include "app_ui.h"
#include "fault_log.h"
#include "fdcan_protocol.h"
#include "hal_board.h"
#include "pdu_controller.h"
#include "supervisor_logic.h"
#include "w25q64.h"

#if defined(STM32G474xx)
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"
#endif

volatile AppDiagnostics g_app_diagnostics;

static PduController g_pdu;
static FaultLog g_fault_log;
static SupervisorLogic g_supervisor;
static W25q64Device g_w25q64;
static uint8_t g_boot_confirmed;

#if defined(STM32G474xx)

#define CONTROL_STACK_WORDS     512U
#define SUPERVISOR_STACK_WORDS  256U
#define UI_STACK_WORDS          384U
#define OTA_STACK_WORDS         512U

static StaticTask_t control_tcb;
static StackType_t  control_stack[CONTROL_STACK_WORDS];

static StaticTask_t supervisor_tcb;
static StackType_t  supervisor_stack[SUPERVISOR_STACK_WORDS];

static StaticTask_t ui_tcb;
static StackType_t  ui_stack[UI_STACK_WORDS];

static StaticTask_t ota_tcb;
static StackType_t  ota_stack[OTA_STACK_WORDS];

static TaskHandle_t ota_task_handle;

static StaticQueue_t event_queue_cb;
static uint8_t       event_queue_storage[EFUSE_EVENT_QUEUE_LENGTH * sizeof(PduEvent)];
static QueueHandle_t event_queue;

static StaticQueue_t ui_mailbox_cb;
static uint8_t       ui_mailbox_storage[sizeof(PduSnapshot)];
static QueueHandle_t ui_mailbox;

static StaticSemaphore_t spi_mutex_cb;
static SemaphoreHandle_t spi_mutex;

static volatile uint8_t event_overflow_flag;

static StaticTask_t idle_tcb;
static StackType_t  idle_stack[configMINIMAL_STACK_SIZE];

void vApplicationGetIdleTaskMemory(StaticTask_t **ppxIdleTaskTCBBuffer,
                                   StackType_t **ppxIdleTaskStackBuffer,
                                   uint32_t *pulIdleTaskStackSize)
{
    *ppxIdleTaskTCBBuffer = &idle_tcb;
    *ppxIdleTaskStackBuffer = idle_stack;
    *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
}

static void w25q_cs_low(void *ctx)  { (void)ctx; HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET); }
static void w25q_cs_high(void *ctx) { (void)ctx; HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET); }
static uint8_t w25q_xfer(uint8_t tx, uint8_t *rx, void *ctx) { (void)ctx; return hal_board_spi1_xfer(tx, rx); }
static uint8_t w25q_lock(uint32_t ms, void *ctx)
{
    (void)ctx;
    TickType_t ticks = (ms == 0xFFFFFFFFUL) ? portMAX_DELAY : pdMS_TO_TICKS(ms);
    return (uint8_t)(xSemaphoreTake(spi_mutex, ticks) == pdPASS);
}
static void w25q_unlock(void *ctx) { (void)ctx; (void)xSemaphoreGive(spi_mutex); }
static void w25q_delay(uint32_t ms, void *ctx) { (void)ctx; vTaskDelay(pdMS_TO_TICKS(ms)); }
static uint32_t w25q_get_ms(void *ctx) { (void)ctx; return hal_board_get_ms(); }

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

static uint8_t post_event(const PduEvent *evt)
{
    if (xQueueSend(event_queue, evt, pdMS_TO_TICKS(20U)) != pdPASS) {
        event_overflow_flag = 1U;
        hal_board_force_all_off();
        return 0U;
    }
    return 1U;
}

static void request_ota_safe_hold(void)
{
    PduEvent evt;
    memset(&evt, 0, sizeof(evt));
    evt.type = PDU_EVT_OTA_PREPARE;
    (void)post_event(&evt);
}

static void on_uart_rx_from_isr(void)
{
    BaseType_t woken = pdFALSE;
    if (ota_task_handle != NULL) {
        vTaskNotifyGiveFromISR(ota_task_handle, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

static void control_task(void *arg)
{
    HalElectricalSample elec;
    PduEvent evt;
    uint32_t last_sample_ms = hal_board_get_ms();
    uint32_t last_telem_ms = last_sample_ms;

    (void)arg;
    for (;;) {
        if (event_overflow_flag != 0U) {
            event_overflow_flag = 0U;
            g_app_diagnostics.event_overflow_count++;
            memset(&evt, 0, sizeof(evt));
            evt.type = PDU_EVT_SYSTEM_FAULT;
            evt.arg = (uint8_t)PDU_FAULT_EVENT_OVERFLOW;
            (void)pdu_controller_dispatch(&g_pdu, &evt);
            hal_board_apply_pwm(&g_pdu.snapshot);
        }

        /* Poll FDCAN1 remote control frames */
        uint32_t rx_id = 0UL;
        uint8_t rx_data[8];
        uint8_t rx_len = 0U;
        if (hal_board_fdcan_poll_rx(&rx_id, rx_data, &rx_len) != 0U) {
            PduEvent can_evt;
            if (fdcan_decode_command(rx_id, rx_data, rx_len, &can_evt) != 0U) {
                (void)post_event(&can_evt);
                app_power_notify_user_activity(hal_board_get_ms());
            }
        }

        if (xQueueReceive(event_queue, &evt, pdMS_TO_TICKS(EFUSE_CONTROL_TICK_MS)) == pdTRUE) {
            uint8_t res = pdu_controller_dispatch(&g_pdu, &evt);
            if ((res & 1U) != 0U) {
                hal_board_apply_pwm(&g_pdu.snapshot);
                app_power_set_state(g_pdu.snapshot.state);
                (void)xQueueOverwrite(ui_mailbox, &g_pdu.snapshot);
            }
            if ((res & 2U) != 0U) {
                uint8_t ch = g_pdu.snapshot.fault_channel;
                uint16_t ch_ma = (ch < EFUSE_CHANNEL_COUNT)
                                 ? g_pdu.snapshot.channels[ch].current_ma : 0U;
                (void)fault_log_append(&g_fault_log, hal_board_get_ms(),
                                       (uint8_t)g_pdu.snapshot.fault, ch,
                                       g_pdu.snapshot.vbus_mv, ch_ma);
            }
            if (g_pdu.snapshot.state == PDU_STATE_OTA_HOLD &&
                g_pdu.snapshot.all_outputs_safe != 0U) {
                app_ota_commit_after_safe_state();
            }
        }

        uint32_t now_ms = hal_board_get_ms();
        if ((uint32_t)(now_ms - last_sample_ms) >= EFUSE_CONTROL_TICK_MS) {
            last_sample_ms = now_ms;
            hal_board_read_electrical(&elec);

            memset(&evt, 0, sizeof(evt));
            evt.type = PDU_EVT_ELECTRICAL_TICK;
            evt.dt_ms = EFUSE_CONTROL_TICK_MS;
            evt.vbus_mv = elec.vbus_mv;
            memcpy(evt.currents_ma, elec.currents_ma, sizeof(evt.currents_ma));

            uint8_t res = pdu_controller_dispatch(&g_pdu, &evt);
            if ((res & 1U) != 0U) {
                hal_board_apply_pwm(&g_pdu.snapshot);
                app_power_set_state(g_pdu.snapshot.state);
                (void)xQueueOverwrite(ui_mailbox, &g_pdu.snapshot);
            }
            if ((res & 2U) != 0U) {
                uint8_t ch = g_pdu.snapshot.fault_channel;
                uint16_t ch_ma = (ch < EFUSE_CHANNEL_COUNT)
                                 ? g_pdu.snapshot.channels[ch].current_ma : 0U;
                (void)fault_log_append(&g_fault_log, now_ms,
                                       (uint8_t)g_pdu.snapshot.fault, ch,
                                       g_pdu.snapshot.vbus_mv, ch_ma);
            }
        }

        /* Send 100 ms periodic FDCAN telemetry when awake */
        if ((uint32_t)(now_ms - last_telem_ms) >= 100UL) {
            uint8_t frame[8];
            last_telem_ms = now_ms;
            fdcan_encode_telemetry(&g_pdu.snapshot, frame);
            (void)hal_board_fdcan_send_telemetry(frame);
        }

        g_app_diagnostics.system_state = (uint8_t)g_pdu.snapshot.state;
        g_app_diagnostics.fault_code = (uint8_t)g_pdu.snapshot.fault;
        g_app_diagnostics.control_stack_min_words = (uint16_t)uxTaskGetStackHighWaterMark(NULL);
        g_app_diagnostics.queue_min_free_slots = (uint16_t)uxQueueSpacesAvailable(event_queue);

        supervisor_logic_report(&g_supervisor, SUP_TASK_CONTROL);
    }
}

static void supervisor_task(void *arg)
{
    uint32_t healthy_cycles = 0UL;
    (void)arg;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(EFUSE_SUPERVISOR_PERIOD_MS));
        if (supervisor_logic_evaluate(&g_supervisor, EFUSE_SUPERVISOR_PERIOD_MS) != 0U) {
            hal_board_iwdg_feed();
            if (g_boot_confirmed == 0U && ++healthy_cycles >= 20UL) {
                app_ota_confirm_boot_health();
                g_boot_confirmed = 1U;
                g_app_diagnostics.boot_confirmed = 1U;
            }
        } else {
            hal_board_force_all_off();
        }
        app_power_update_backlight(hal_board_get_ms());
        g_app_diagnostics.supervisor_stack_min_words = (uint16_t)uxTaskGetStackHighWaterMark(NULL);
    }
}

static void ui_task(void *arg)
{
    PduSnapshot snap;
    (void)arg;

    for (;;) {
        if (xQueueReceive(ui_mailbox, &snap, pdMS_TO_TICKS(250U)) == pdTRUE) {
            app_ui_render_dirty(&snap);
        }
        g_app_diagnostics.ui_stack_min_words = (uint16_t)uxTaskGetStackHighWaterMark(NULL);
    }
}

static void ota_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000U));
        app_ota_task_step();
        g_app_diagnostics.ota_stack_min_words = (uint16_t)uxTaskGetStackHighWaterMark(NULL);
    }
}

void app_tasks_start(void)
{
    pdu_controller_init(&g_pdu, NULL);
    supervisor_logic_init(&g_supervisor);
    (void)supervisor_logic_register(&g_supervisor, SUP_TASK_CONTROL, 500U, 1U);
    (void)supervisor_logic_register(&g_supervisor, SUP_TASK_OTA, 500U, 0U);

    spi_mutex = xSemaphoreCreateMutexStatic(&spi_mutex_cb);
    event_queue = xQueueCreateStatic(EFUSE_EVENT_QUEUE_LENGTH, sizeof(PduEvent),
                                     event_queue_storage, &event_queue_cb);
    ui_mailbox = xQueueCreateStatic(1U, sizeof(PduSnapshot),
                                    ui_mailbox_storage, &ui_mailbox_cb);

    w25q64_dev_init(&g_w25q64, (W25q64BusOps){
        .cs_low = w25q_cs_low,
        .cs_high = w25q_cs_high,
        .spi_xfer = w25q_xfer,
        .lock = w25q_lock,
        .unlock = w25q_unlock,
        .delay_ms = w25q_delay,
        .get_ms = w25q_get_ms,
        .ctx = NULL
    });
    (void)fault_log_init(&g_fault_log, (FaultLogOps){
        .read = fl_read,
        .write = fl_write,
        .erase_sector = fl_erase,
        .ctx = &g_w25q64
    }, EFUSE_W25Q_FAULT_LOG_OFFSET);

    app_power_init();
    app_ui_init();
    app_ota_init(NULL, &g_supervisor, SUP_TASK_OTA, request_ota_safe_hold);
    hal_board_uart3_bind_rx_ring(app_ota_rx_ring(), on_uart_rx_from_isr);

    vTaskSuspendAll();
    (void)xTaskCreateStatic(control_task, "control", CONTROL_STACK_WORDS, NULL,
                            6U, control_stack, &control_tcb);
    (void)xTaskCreateStatic(supervisor_task, "super", SUPERVISOR_STACK_WORDS, NULL,
                            4U, supervisor_stack, &supervisor_tcb);
    (void)xTaskCreateStatic(ui_task, "ui", UI_STACK_WORDS, NULL,
                            2U, ui_stack, &ui_tcb);
    ota_task_handle = xTaskCreateStatic(ota_task, "ota", OTA_STACK_WORDS, NULL,
                                        1U, ota_stack, &ota_tcb);
    (void)xTaskResumeAll();

    hal_board_enable_runtime_irqs();
    hal_board_iwdg_init();

    vTaskStartScheduler();
    for (;;) {}
}

void HardFault_Handler(void)  { hal_board_force_all_off(); __disable_irq(); for (;;) {} }
void MemManage_Handler(void)  { hal_board_force_all_off(); __disable_irq(); for (;;) {} }
void BusFault_Handler(void)   { hal_board_force_all_off(); __disable_irq(); for (;;) {} }
void UsageFault_Handler(void) { hal_board_force_all_off(); __disable_irq(); for (;;) {} }

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    hal_board_force_all_off();
    __disable_irq();
    for (;;) {}
}

void vApplicationAssert(const char *file, int line)
{
    (void)file;
    (void)line;
    hal_board_force_all_off();
    __disable_irq();
    for (;;) {}
}

#else
void app_tasks_start(void) {}
#endif
