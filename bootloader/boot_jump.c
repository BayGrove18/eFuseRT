#include "boot_jump.h"

#include "efuse_config.h"
#include "image_contract.h"

#if defined(STM32G474xx)
#include "stm32g4xx.h"
#else
/* Host / static-analysis fallback stubs */
typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t LOAD;
    volatile uint32_t VAL;
} CoreSysTickRegs;
typedef struct {
    volatile uint32_t ICER[8];
    uint32_t RESERVED[24];
    volatile uint32_t ICPR[8];
} CoreNvicRegs;
typedef struct {
    volatile uint32_t VTOR;
} CoreScbRegs;
#endif

typedef void (*AppEntryFn)(void);

uint8_t boot_jump_to_app(uint32_t app_base_addr)
{
    uint32_t msp;
    uint32_t reset_handler;

#if defined(STM32G474xx)
    msp = *(__IO uint32_t *)app_base_addr;
    reset_handler = *(__IO uint32_t *)(app_base_addr + 4UL);
#else
    (void)app_base_addr;
    msp = 0UL;
    reset_handler = 0UL;
#endif

    if (efuse_app_vector_is_valid(msp, reset_handler,
                                  EFUSE_APP_FLASH_START, EFUSE_APP_FLASH_END,
                                  EFUSE_SRAM_START, EFUSE_SRAM_END) == 0U) {
        return 0U;
    }

#if defined(STM32G474xx)
    __disable_irq();

    /* Stop SysTick completely so old tick interrupts cannot fire after VTOR switch */
    SysTick->CTRL = 0UL;
    SysTick->LOAD = 0UL;
    SysTick->VAL  = 0UL;

    /* Mask and clear all NVIC interrupts and pending flags */
    for (uint32_t i = 0U; i < 8U; ++i) {
        NVIC->ICER[i] = 0xFFFFFFFFUL;
        NVIC->ICPR[i] = 0xFFFFFFFFUL;
    }

    /* Reset peripherals used by Bootloader (USART3, SPI1, GPIOA/B/C) */
    RCC->APB1RSTR1 |= RCC_APB1RSTR1_USART3RST;
    RCC->APB1RSTR1 &= ~RCC_APB1RSTR1_USART3RST;
    RCC->APB2RSTR  |= RCC_APB2RSTR_SPI1RST;
    RCC->APB2RSTR  &= ~RCC_APB2RSTR_SPI1RST;

    SCB->VTOR = app_base_addr;
    __DSB();
    __ISB();

    __set_MSP(msp);
    __enable_irq();

    ((AppEntryFn)reset_handler)();
#endif
    return 1U;
}
