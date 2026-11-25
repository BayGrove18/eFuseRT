#include "app_power.h"

#include "efuse_config.h"
#include "hal_board.h"

#if defined(STM32G474xx)
#include "FreeRTOS.h"
#include "task.h"
#include "stm32g4xx.h"
#endif

static volatile PduSystemState pm_state = PDU_STATE_STANDBY;
static volatile uint8_t pm_ota_active;
static volatile uint32_t pm_last_activity_ms;
static volatile PowerStats pm_stats;

static uint8_t can_enter_stop(void)
{
    if (pm_ota_active != 0U) {
        return 0U;
    }
    return (uint8_t)(pm_state == PDU_STATE_STANDBY);
}

void app_power_init(void)
{
    pm_state = PDU_STATE_STANDBY;
    pm_ota_active = 0U;
    pm_last_activity_ms = hal_board_get_ms();
    pm_stats.stop_count = 0UL;
    pm_stats.stop_suppressed_ticks = 0UL;
    pm_stats.backlight_on = 1U;
    hal_board_lcd_backlight(1U);
}

void app_power_set_state(PduSystemState state)
{
    pm_state = state;
}

void app_power_set_ota_active(uint8_t active)
{
    pm_ota_active = active;
}

void app_power_notify_user_activity(uint32_t now_ms)
{
    pm_last_activity_ms = now_ms;
    if (pm_stats.backlight_on == 0U) {
        pm_stats.backlight_on = 1U;
        hal_board_lcd_backlight(1U);
    }
}

void app_power_update_backlight(uint32_t now_ms)
{
    if (pm_state == PDU_STATE_STANDBY && pm_stats.backlight_on != 0U &&
        (uint32_t)(now_ms - pm_last_activity_ms) >= EFUSE_UI_BACKLIGHT_TIMEOUT_MS) {
        pm_stats.backlight_on = 0U;
        hal_board_lcd_backlight(0U);
    }
}

PowerStats app_power_get_stats(void)
{
    return pm_stats;
}

#if defined(STM32G474xx)
void vPortSuppressTicksAndSleep(TickType_t expected_idle_ticks)
{
    uint32_t rtc_before;
    uint32_t rtc_after;
    uint32_t elapsed_ticks;

    if (expected_idle_ticks < EFUSE_STOP_MIN_IDLE_TICKS || can_enter_stop() == 0U) {
        __WFI();
        return;
    }
    if (expected_idle_ticks > EFUSE_MAX_STOP_TICKS) {
        expected_idle_ticks = EFUSE_MAX_STOP_TICKS;
    }

    __disable_irq();
    if (eTaskConfirmSleepModeStatus() == eAbortSleep) {
        __enable_irq();
        return;
    }

    rtc_before = hal_board_rtc_get_ticks();
    hal_board_rtc_set_wakeup_ticks((uint32_t)expected_idle_ticks * 2UL);

    SysTick->CTRL &= ~(SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk);
    hal_board_enter_stop_and_restore_clock();

    rtc_after = hal_board_rtc_get_ticks();
    elapsed_ticks = (rtc_after >= rtc_before) ? (rtc_after - rtc_before) : expected_idle_ticks;
    if (elapsed_ticks > expected_idle_ticks) {
        elapsed_ticks = expected_idle_ticks;
    }

    SysTick->LOAD = (SystemCoreClock / configTICK_RATE_HZ) - 1UL;
    SysTick->VAL = 0UL;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;

    if (elapsed_ticks > 0UL) {
        vTaskStepTick((TickType_t)elapsed_ticks);
        pm_stats.stop_suppressed_ticks += elapsed_ticks;
    }
    pm_stats.stop_count++;
    __enable_irq();
}
#endif
