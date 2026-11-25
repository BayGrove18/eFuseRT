#ifndef EFUSE_HAL_BOARD_H
#define EFUSE_HAL_BOARD_H

#include <stdint.h>
#include "efuse_config.h"
#include "pdu_controller.h"
#include "ring_buffer.h"

typedef struct {
    uint16_t vbus_mv;
    uint16_t currents_ma[EFUSE_CHANNEL_COUNT];
} HalElectricalSample;

void hal_board_init_clocks(void);
void hal_board_init_peripherals(void);
void hal_board_enable_runtime_irqs(void);

/* Register-level immediate TIM1 MOE cut (callable from Faults, BKIN, or ISR). */
void hal_board_force_all_off(void);
void hal_board_apply_pwm(const PduSnapshot *snapshot);

/* Read latest ADC DMA converted values (mV / mA). */
void hal_board_read_electrical(HalElectricalSample *out);

/* FDCAN1 telemetry TX & command RX */
uint8_t hal_board_fdcan_send_telemetry(const uint8_t data[8]);
uint8_t hal_board_fdcan_poll_rx(uint32_t *can_id, uint8_t data[8], uint8_t *len);

/* SPI1 & LCD helpers (timeout-protected). */
uint8_t hal_board_spi1_xfer(uint8_t tx, uint8_t *rx);
void hal_board_lcd_backlight(uint8_t on);
void hal_board_status_led(uint8_t on);
void hal_board_buzzer(uint8_t on);

/* UART3 OTA TX & RX ring binding */
void hal_board_uart3_bind_rx_ring(RingBuffer *rx_rb, void (*on_rx_notify_from_isr)(void));
uint8_t hal_board_uart3_send(const uint8_t *data, uint16_t len);

/* IWDG (~4 s timeout) & RTC Tickless STOP helpers */
void hal_board_iwdg_init(void);
void hal_board_iwdg_feed(void);
uint32_t hal_board_rtc_get_ticks(void);
void hal_board_rtc_set_wakeup_ticks(uint32_t rtc_ticks);
void hal_board_enter_stop_and_restore_clock(void);
uint32_t hal_board_get_ms(void);

#endif /* EFUSE_HAL_BOARD_H */
