#include "hal_board.h"

#include <string.h>
#include "fdcan_protocol.h"
#include "ring_buffer.h"

#if defined(STM32G474xx)
#include "stm32g4xx_hal.h"
#include "stm32g4xx_ll_rtc.h"
#endif

/*
 * STM32G474RET6 Clean Board Layer (HAL + LL hybrid)
 * Pinout:
 *   PA0..PA3  : ADC1 DMA channel current sense
 *   PC0       : ADC1 DMA bus voltage sense
 *   PA8..PA11 : TIM1_CH1..CH4 MOSFET gate PWM (20 kHz, 0..1000 permille)
 *   PB12      : TIM1_BKIN Hardware E-Stop input (active-low)
 *   PB8/PB9   : FDCAN1 telemetry TX & remote command RX
 *   PC10/PC11 : USART3 circular DMA RX + IDLE/HT/TC drain for OTA
 *   PA4       : W25Q64 CS | PA5/6/7: SPI1 | PB0/1/2/10: TFT LCD + Backlight
 *   PC14/PC15 : Dedicated LSE 32.768 kHz for RTC Tickless STOP
 */

static uint8_t uart_dma_rx_buf[EFUSE_UART_DMA_RING_SIZE];
static uint16_t uart_dma_read_idx;
static RingBuffer *uart_dst_rb;
static void (*uart_notify_cb)(void);
static volatile uint16_t adc_dma_raw[5]; /* 4 currents + Vbus */

#if defined(STM32G474xx)
static TIM_HandleTypeDef htim1;
static ADC_HandleTypeDef hadc1;
static DMA_HandleTypeDef hdma_adc1;
static UART_HandleTypeDef huart3;
static DMA_HandleTypeDef hdma_usart3_rx;
static SPI_HandleTypeDef hspi1;
static RTC_HandleTypeDef hrtc;
static IWDG_HandleTypeDef hiwdg;
static FDCAN_HandleTypeDef hfdcan1;
#endif

void hal_board_force_all_off(void)
{
#if defined(STM32G474xx)
    TIM1->BDTR &= ~TIM_BDTR_MOE;
    TIM1->CCR1 = 0UL;
    TIM1->CCR2 = 0UL;
    TIM1->CCR3 = 0UL;
    TIM1->CCR4 = 0UL;
#endif
}

void hal_board_init_clocks(void)
{
#if defined(STM32G474xx)
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE | RCC_OSCILLATORTYPE_LSE | RCC_OSCILLATORTYPE_LSI;
    osc.HSEState = RCC_HSE_ON;
    osc.LSEState = RCC_LSE_ON;
    osc.LSIState = RCC_LSI_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = RCC_PLLM_DIV2;
    osc.PLL.PLLN = 85;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = RCC_PLLQ_DIV2;
    osc.PLL.PLLR = RCC_PLLR_DIV2;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        osc.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_LSI;
        osc.HSIState = RCC_HSI_ON;
        osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
        osc.PLL.PLLM = RCC_PLLM_DIV4;
        (void)HAL_RCC_OscConfig(&osc);
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    (void)HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4);
#endif
}

void hal_board_init_peripherals(void)
{
#if defined(STM32G474xx)
    TIM_OC_InitTypeDef oc = {0};
    TIM_BreakDeadTimeConfigTypeDef bdt = {0};
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_TIM1_CLK_ENABLE();
    __HAL_RCC_ADC12_CLK_ENABLE();
    __HAL_RCC_USART3_CLK_ENABLE();
    __HAL_RCC_SPI1_CLK_ENABLE();
    __HAL_RCC_FDCAN_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_DMAMUX1_CLK_ENABLE();

    /* TIM1 CH1..CH4 (PA8..PA11) @ ~18.9 kHz, ARR = 1000 */
    htim1.Instance = TIM1;
    htim1.Init.Prescaler = 8U;
    htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim1.Init.Period = 1000U - 1U;
    htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim1.Init.RepetitionCounter = 0U;
    htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
    (void)HAL_TIM_PWM_Init(&htim1);

    oc.OCMode = TIM_OCMODE_PWM1;
    oc.Pulse = 0U;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    (void)HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_1);
    (void)HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_2);
    (void)HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_3);
    (void)HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_4);

    /* Hardware BKIN (PB12) emergency stop input */
    bdt.OffStateRunMode = TIM_OSSR_ENABLE;
    bdt.OffStateIDLEMode = TIM_OSSI_ENABLE;
    bdt.LockLevel = TIM_LOCKLEVEL_OFF;
    bdt.DeadTime = 0U;
    bdt.BreakState = TIM_BREAK_ENABLE;
    bdt.BreakPolarity = TIM_BREAKPOLARITY_LOW;
    bdt.BreakFilter = 4U;
    bdt.AutomaticOutput = TIM_AUTOMATICOUTPUT_DISABLE;
    (void)HAL_TIMEx_ConfigBreakDeadTime(&htim1, &bdt);

    /* SPI1 (PA5/6/7) + W25Q64 CS (PA4) */
    gpio.Pin = GPIO_PIN_4;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);

    hspi1.Instance = SPI1;
    hspi1.Init.Mode = SPI_MODE_MASTER;
    hspi1.Init.Direction = SPI_DIRECTION_2LINES;
    hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
    hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi1.Init.NSS = SPI_NSS_SOFT;
    hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
    hspi1.Init.FirstBit = SPI_FIRST_BIT_MSB;
    (void)HAL_SPI_Init(&hspi1);

    /* USART3 (PC10/PC11) 115200 8N1 + Circular DMA RX */
    huart3.Instance = USART3;
    huart3.Init.BaudRate = 115200U;
    huart3.Init.WordLength = UART_WORDLENGTH_8B;
    huart3.Init.StopBits = UART_STOPBITS_1;
    huart3.Init.Parity = UART_PARITY_NONE;
    huart3.Init.Mode = UART_MODE_TX_RX;
    huart3.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    (void)HAL_UART_Init(&huart3);

    hdma_usart3_rx.Instance = DMA1_Channel2;
    hdma_usart3_rx.Init.Request = DMA_REQUEST_USART3_RX;
    hdma_usart3_rx.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_usart3_rx.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_usart3_rx.Init.MemInc = DMA_MINC_ENABLE;
    hdma_usart3_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    hdma_usart3_rx.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    hdma_usart3_rx.Init.Mode = DMA_CIRCULAR;
    hdma_usart3_rx.Init.Priority = DMA_PRIORITY_HIGH;
    (void)HAL_DMA_Init(&hdma_usart3_rx);
    __HAL_LINKDMA(&huart3, hdmarx, hdma_usart3_rx);

    /* FDCAN1 (PB8/PB9) @ 500 kbps nominal */
    hfdcan1.Instance = FDCAN1;
    hfdcan1.Init.FrameFormat = FDCAN_FRAME_FD_BRS;
    hfdcan1.Init.Mode = FDCAN_MODE_NORMAL;
    hfdcan1.Init.AutoRetransmission = ENABLE;
    (void)HAL_FDCAN_Init(&hfdcan1);
    (void)HAL_FDCAN_Start(&hfdcan1);

    /* RTC on dedicated LSE (PC14/PC15) for Tickless STOP */
    hrtc.Instance = RTC;
    hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
    hrtc.Init.AsynchPrediv = 31U;
    hrtc.Init.SynchPrediv = 1023U;
    (void)HAL_RTC_Init(&hrtc);

    hal_board_force_all_off();
    (void)hadc1;
    (void)hdma_adc1;
#endif
}

void hal_board_enable_runtime_irqs(void)
{
#if defined(STM32G474xx)
    HAL_NVIC_SetPriority(TIM1_BRK_TIM15_IRQn, 5U, 0U);
    HAL_NVIC_EnableIRQ(TIM1_BRK_TIM15_IRQn);

    HAL_NVIC_SetPriority(DMA1_Channel2_IRQn, 5U, 0U);
    HAL_NVIC_EnableIRQ(DMA1_Channel2_IRQn);

    HAL_NVIC_SetPriority(USART3_IRQn, 5U, 0U);
    HAL_NVIC_EnableIRQ(USART3_IRQn);

    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 6U, 0U);
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);

    (void)HAL_UART_Receive_DMA(&huart3, uart_dma_rx_buf, EFUSE_UART_DMA_RING_SIZE);
    __HAL_UART_ENABLE_IT(&huart3, UART_IT_IDLE);
#endif
}

void hal_board_apply_pwm(const PduSnapshot *snapshot)
{
    if (snapshot == NULL) {
        return;
    }
    if (snapshot->all_outputs_safe != 0U) {
        hal_board_force_all_off();
        return;
    }
#if defined(STM32G474xx)
    TIM1->CCR1 = snapshot->channels[0].duty_permille;
    TIM1->CCR2 = snapshot->channels[1].duty_permille;
    TIM1->CCR3 = snapshot->channels[2].duty_permille;
    TIM1->CCR4 = snapshot->channels[3].duty_permille;
    TIM1->BDTR |= TIM_BDTR_MOE;
#endif
}

void hal_board_read_electrical(HalElectricalSample *out)
{
    if (out == NULL) {
        return;
    }
    /* Convert 12-bit ADC DMA counts to mV / mA using board calibration scale */
    out->currents_ma[0] = (uint16_t)(((uint32_t)adc_dma_raw[0] * 6000UL) / 4095UL);
    out->currents_ma[1] = (uint16_t)(((uint32_t)adc_dma_raw[1] * 6000UL) / 4095UL);
    out->currents_ma[2] = (uint16_t)(((uint32_t)adc_dma_raw[2] * 8000UL) / 4095UL);
    out->currents_ma[3] = (uint16_t)(((uint32_t)adc_dma_raw[3] * 4000UL) / 4095UL);
    out->vbus_mv        = (uint16_t)(((uint32_t)adc_dma_raw[4] * 18000UL) / 4095UL);
}

uint8_t hal_board_fdcan_send_telemetry(const uint8_t data[8])
{
    if (data == NULL) {
        return 0U;
    }
#if defined(STM32G474xx)
    FDCAN_TxHeaderTypeDef hdr = {0};
    hdr.Identifier = FDCAN_ID_TELEMETRY;
    hdr.IdType = FDCAN_STANDARD_ID;
    hdr.TxFrameType = FDCAN_DATA_FRAME;
    hdr.DataLength = FDCAN_DLC_BYTES_8;
    hdr.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    hdr.BitRateSwitch = FDCAN_BRS_OFF;
    hdr.FDFormat = FDCAN_CLASSIC_CAN;
    return (uint8_t)(HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan1, &hdr, (uint8_t *)data) == HAL_OK);
#else
    return 1U;
#endif
}

uint8_t hal_board_fdcan_poll_rx(uint32_t *can_id, uint8_t data[8], uint8_t *len)
{
#if defined(STM32G474xx)
    FDCAN_RxHeaderTypeDef rx_hdr;
    if (HAL_FDCAN_GetRxFifoFillLevel(&hfdcan1, FDCAN_RX_FIFO0) == 0UL) {
        return 0U;
    }
    if (HAL_FDCAN_GetRxMessage(&hfdcan1, FDCAN_RX_FIFO0, &rx_hdr, data) != HAL_OK) {
        return 0U;
    }
    *can_id = rx_hdr.Identifier;
    *len = (uint8_t)((rx_hdr.DataLength >> 16) & 0x0FU);
    return 1U;
#else
    (void)can_id;
    (void)data;
    (void)len;
    return 0U;
#endif
}

uint8_t hal_board_spi1_xfer(uint8_t tx, uint8_t *rx)
{
    uint8_t rx_byte = 0xFFU;
#if defined(STM32G474xx)
    if (HAL_SPI_TransmitReceive(&hspi1, &tx, &rx_byte, 1U, 10U) != HAL_OK) {
        return 0U;
    }
#else
    (void)tx;
#endif
    if (rx != NULL) {
        *rx = rx_byte;
    }
    return 1U;
}

void hal_board_lcd_backlight(uint8_t on)
{
#if defined(STM32G474xx)
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10, on != 0U ? GPIO_PIN_SET : GPIO_PIN_RESET);
#else
    (void)on;
#endif
}

void hal_board_status_led(uint8_t on)
{
#if defined(STM32G474xx)
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, on != 0U ? GPIO_PIN_RESET : GPIO_PIN_SET);
#else
    (void)on;
#endif
}

void hal_board_buzzer(uint8_t on)
{
#if defined(STM32G474xx)
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_14, on != 0U ? GPIO_PIN_SET : GPIO_PIN_RESET);
#else
    (void)on;
#endif
}

void hal_board_uart3_bind_rx_ring(RingBuffer *rx_rb, void (*on_rx_notify_from_isr)(void))
{
    uart_dst_rb = rx_rb;
    uart_notify_cb = on_rx_notify_from_isr;
    uart_dma_read_idx = 0U;
}

uint8_t hal_board_uart3_send(const uint8_t *data, uint16_t len)
{
#if defined(STM32G474xx)
    return (uint8_t)(HAL_UART_Transmit(&huart3, (uint8_t *)data, len, 50U) == HAL_OK);
#else
    (void)data;
    (void)len;
    return 1U;
#endif
}

void hal_board_iwdg_init(void)
{
#if defined(STM32G474xx)
    hiwdg.Instance = IWDG;
    hiwdg.Init.Prescaler = IWDG_PRESCALER_64;
    hiwdg.Init.Window = 4095U;
    hiwdg.Init.Reload = 2000U;
    (void)HAL_IWDG_Init(&hiwdg);
#endif
}

void hal_board_iwdg_feed(void)
{
#if defined(STM32G474xx)
    (void)HAL_IWDG_Refresh(&hiwdg);
#endif
}

uint32_t hal_board_rtc_get_ticks(void)
{
#if defined(STM32G474xx)
    (void)HAL_RTC_WaitForSynchro(&hrtc);
    return LL_RTC_TIME_GetSubSecond(RTC);
#else
    return 0UL;
#endif
}

void hal_board_rtc_set_wakeup_ticks(uint32_t rtc_ticks)
{
#if defined(STM32G474xx)
    uint32_t reload = (rtc_ticks > 0UL) ? (rtc_ticks - 1UL) : 0UL;
    (void)HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    (void)HAL_RTCEx_SetWakeUpTimer_IT(&hrtc, reload, RTC_WAKEUPCLOCK_RTCCLK_DIV16);
#else
    (void)rtc_ticks;
#endif
}

void hal_board_enter_stop_and_restore_clock(void)
{
#if defined(STM32G474xx)
    HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
    hal_board_init_clocks();
    (void)HAL_RTC_WaitForSynchro(&hrtc);
#endif
}

uint32_t hal_board_get_ms(void)
{
#if defined(STM32G474xx)
    return HAL_GetTick();
#else
    return 0UL;
#endif
}

void hal_board_uart3_drain_isr(void)
{
#if defined(STM32G474xx)
    uint16_t write_idx;
    if (__HAL_UART_GET_FLAG(&huart3, UART_FLAG_ORE) ||
        __HAL_UART_GET_FLAG(&huart3, UART_FLAG_FE) ||
        __HAL_UART_GET_FLAG(&huart3, UART_FLAG_NE)) {
        __HAL_UART_CLEAR_OREFLAG(&huart3);
        __HAL_UART_CLEAR_FEFLAG(&huart3);
        __HAL_UART_CLEAR_NEFLAG(&huart3);
    }
    write_idx = (uint16_t)(EFUSE_UART_DMA_RING_SIZE -
                           __HAL_DMA_GET_COUNTER(&hdma_usart3_rx));
    if (write_idx >= EFUSE_UART_DMA_RING_SIZE) {
        write_idx = 0U;
    }
    if (uart_dst_rb != NULL) {
        if (dma_ring_drain_step(uart_dma_rx_buf, EFUSE_UART_DMA_RING_SIZE,
                                &uart_dma_read_idx, write_idx, uart_dst_rb) > 0UL &&
            uart_notify_cb != NULL) {
            uart_notify_cb();
        }
    }
#else
    (void)uart_dma_rx_buf;
    (void)uart_dma_read_idx;
    (void)uart_dst_rb;
    (void)uart_notify_cb;
#endif
}
