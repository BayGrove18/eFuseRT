#ifndef EFUSE_CONFIG_H
#define EFUSE_CONFIG_H

#include <stdint.h>

/* ========================================================================== */
/*  Target MCU & Internal Dual-Bank Flash Memory Map (STM32G474RET6, 512 KiB) */
/* ========================================================================== */
#define EFUSE_FLASH_BASE                0x08000000UL
#define EFUSE_FLASH_TOTAL_SIZE          (512UL * 1024UL)
#define EFUSE_FLASH_PAGE_SIZE           2048UL

#define EFUSE_SRAM_START                0x20000000UL
#define EFUSE_SRAM_SIZE                 (128UL * 1024UL)
#define EFUSE_SRAM_END                  (EFUSE_SRAM_START + EFUSE_SRAM_SIZE)

/* Bootloader: 48 KiB (Bank 1) */
#define EFUSE_BOOT_FLASH_START          0x08000000UL
#define EFUSE_BOOT_FLASH_SIZE           (48UL * 1024UL)

/* Active App: 208 KiB (Bank 1, 0x0800C000..0x0803FFFF) */
#define EFUSE_APP_FLASH_START           0x0800C000UL
#define EFUSE_APP_FLASH_SIZE            (208UL * 1024UL)
#define EFUSE_APP_FLASH_END             (EFUSE_APP_FLASH_START + EFUSE_APP_FLASH_SIZE)

/* Staging Bank (Bank 2, 0x08040000..0x08073FFF) */
#define EFUSE_STAGE_BANK_START          0x08040000UL
#define EFUSE_STAGE_BANK_SIZE           (208UL * 1024UL)

/* Dual-Copy WAL Transaction Journals at end of Bank 2 (2 x 4 KiB) */
#define EFUSE_JOURNAL_A_FLASH_ADDR      0x0807E000UL
#define EFUSE_JOURNAL_B_FLASH_ADDR      0x0807F000UL
#define EFUSE_JOURNAL_SLOT_BYTES        4096UL

/* ========================================================================== */
/*  External W25Q64 Storage Layout (8 MiB = 0x00800000)                       */
/* ========================================================================== */
#define EFUSE_W25Q_TOTAL_SIZE           0x00800000UL
#define EFUSE_W25Q_PAGE_SIZE            256UL
#define EFUSE_W25Q_SECTOR_SIZE          4096UL

/* Protected Rollback / Staging Slots (each 256 KiB >= 208 KiB App) */
#define EFUSE_W25Q_SLOT_COUNT           2U
#define EFUSE_W25Q_SLOT_SIZE            (256UL * 1024UL)
#define EFUSE_W25Q_SLOT1_OFFSET         0x000000UL
#define EFUSE_W25Q_SLOT2_OFFSET         0x040000UL

/* Simple 4 KiB Fault Log Sector */
#define EFUSE_W25Q_FAULT_LOG_OFFSET     0x080000UL

/* ========================================================================== */
/*  Firmware Version, Upgrade & Bootloader Policy                             */
/* ========================================================================== */
#define EFUSE_FW_VERSION_CURRENT        0x00010000UL /* v1.0.0 */
#define EFUSE_SECURITY_EPOCH_CURRENT    1UL
#define UPGRADE_MAX_BOOT_ATTEMPTS       3U

/* ========================================================================== */
/*  DC Power Distribution Protection Parameters (mV, mA, ms)                  */
/* ========================================================================== */
#define EFUSE_CHANNEL_COUNT             4U

#define EFUSE_VBUS_NOMINAL_MV           12000U
#define EFUSE_VBUS_UVLO_MV              9500U
#define EFUSE_VBUS_OVP_MV               15000U

#define EFUSE_CH0_LIMIT_MA              3000U
#define EFUSE_CH1_LIMIT_MA              2000U
#define EFUSE_CH2_LIMIT_MA              5000U
#define EFUSE_CH3_LIMIT_MA              1500U

#define EFUSE_OCP_TRIP_MS               50U
#define EFUSE_SOFT_START_MS             20U
#define EFUSE_CONTROL_TICK_MS           5U

/* ========================================================================== */
/*  Transport, Supervision & RTC Tickless STOP                                */
/* ========================================================================== */
#define EFUSE_UART_DMA_RING_SIZE        256U
#define EFUSE_SPSC_RING_CAPACITY        1024U   /* Power of two */
#define EFUSE_FRAME_MAX_PAYLOAD         240U
#define EFUSE_EVENT_QUEUE_LENGTH        16U
#define EFUSE_SUPERVISOR_PERIOD_MS      250U
#define EFUSE_IWDG_TIMEOUT_MS           4000U

#define EFUSE_STOP_MIN_IDLE_TICKS       20U
#define EFUSE_MAX_STOP_TICKS            1000U
#define EFUSE_UI_BACKLIGHT_TIMEOUT_MS   30000U

#endif /* EFUSE_CONFIG_H */
