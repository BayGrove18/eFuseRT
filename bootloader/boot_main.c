#include <stdio.h>
#include <string.h>

#include "boot_engine.h"
#include "boot_jump.h"
#include "efuse_config.h"
#include "upgrade_journal.h"

#if defined(STM32G474xx)
#include "stm32g4xx_hal.h"
#endif

/*
 * STM32G474RET6 Transactional Bootloader Entry
 * - Internal Dual-Bank Flash: 2 KiB pages (single-bank/dual-bank configurable;
 *   journals occupy two 4 KiB slots at 0x0807E000 / 0x0807F000).
 * - External W25Q64: Slot 1 (0x000000) & Slot 2 (0x040000).
 * - Recovery CLI on USART3 (PC10/PC11, 115200 8N1) with 500 ms 'w' entry window.
 */

static uint8_t target_read_journal(uint8_t copy_idx, UpgradeJournalRecord *rec, void *ctx)
{
    uint32_t addr = (copy_idx == 0U) ? EFUSE_JOURNAL_A_FLASH_ADDR : EFUSE_JOURNAL_B_FLASH_ADDR;
    (void)ctx;
#if defined(STM32G474xx)
    memcpy(rec, (const void *)addr, sizeof(*rec));
    return 1U;
#else
    (void)addr;
    (void)rec;
    return 0U;
#endif
}

static uint8_t target_write_journal(uint8_t copy_idx, const UpgradeJournalRecord *rec, void *ctx)
{
    uint32_t addr = (copy_idx == 0U) ? EFUSE_JOURNAL_A_FLASH_ADDR : EFUSE_JOURNAL_B_FLASH_ADDR;
    (void)ctx;
#if defined(STM32G474xx)
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_err = 0UL;
    uint32_t page_idx = (addr - EFUSE_FLASH_BASE) / EFUSE_FLASH_PAGE_SIZE;
    const uint64_t *dw = (const uint64_t *)rec;
    size_t words = (sizeof(*rec) + 7U) / 8U;

    HAL_FLASH_Unlock();
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks = (page_idx >= 128U) ? FLASH_BANK_2 : FLASH_BANK_1;
    erase.Page = page_idx % 128U;
    erase.NbPages = EFUSE_JOURNAL_SLOT_BYTES / EFUSE_FLASH_PAGE_SIZE;
    if (HAL_FLASHEx_Erase(&erase, &page_err) != HAL_OK) {
        HAL_FLASH_Lock();
        return 0U;
    }
    for (size_t i = 0U; i < words; ++i) {
        uint64_t val = 0xFFFFFFFFFFFFFFFFULL;
        size_t remain = sizeof(*rec) - i * 8U;
        memcpy(&val, &((const uint8_t *)dw)[i * 8U], remain > 8U ? 8U : remain);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr + i * 8UL, val) != HAL_OK) {
            HAL_FLASH_Lock();
            return 0U;
        }
    }
    HAL_FLASH_Lock();
    return 1U;
#else
    (void)addr;
    (void)rec;
    return 0U;
#endif
}

static uint8_t target_erase_app(uint32_t image_size, void *ctx)
{
    (void)ctx;
#if defined(STM32G474xx)
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_err = 0UL;
    uint32_t start_page = (EFUSE_APP_FLASH_START - EFUSE_FLASH_BASE) / EFUSE_FLASH_PAGE_SIZE;
    uint32_t nb_pages = (image_size + EFUSE_FLASH_PAGE_SIZE - 1UL) / EFUSE_FLASH_PAGE_SIZE;

    HAL_FLASH_Unlock();
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks = FLASH_BANK_1;
    erase.Page = start_page;
    erase.NbPages = nb_pages;
    if (HAL_FLASHEx_Erase(&erase, &page_err) != HAL_OK) {
        HAL_FLASH_Lock();
        return 0U;
    }
    HAL_FLASH_Lock();
    return 1U;
#else
    (void)image_size;
    return 0U;
#endif
}

static uint8_t target_write_app(uint32_t offset, const uint8_t *data, uint32_t len, void *ctx)
{
    (void)ctx;
#if defined(STM32G474xx)
    HAL_FLASH_Unlock();
    for (uint32_t i = 0UL; i < len; i += 8UL) {
        uint64_t val = 0xFFFFFFFFFFFFFFFFULL;
        uint32_t chunk = (len - i) > 8UL ? 8UL : (len - i);
        memcpy(&val, &data[i], chunk);
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                              EFUSE_APP_FLASH_START + offset + i, val) != HAL_OK) {
            HAL_FLASH_Lock();
            return 0U;
        }
    }
    HAL_FLASH_Lock();
    return 1U;
#else
    (void)offset;
    (void)data;
    (void)len;
    return 0U;
#endif
}

static uint8_t target_read_app(uint32_t offset, uint8_t *data, uint32_t len, void *ctx)
{
    (void)ctx;
#if defined(STM32G474xx)
    memcpy(data, (const void *)(EFUSE_APP_FLASH_START + offset), len);
    return 1U;
#else
    (void)offset;
    (void)data;
    (void)len;
    return 0U;
#endif
}

/* External W25Q64 slot primitives wired in board SPI init */
extern uint8_t boot_w25q_erase_slot(uint8_t slot, uint32_t length, void *ctx);
extern uint8_t boot_w25q_write_slot(uint8_t slot, uint32_t offset, const uint8_t *data, uint32_t len, void *ctx);
extern uint8_t boot_w25q_read_slot(uint8_t slot, uint32_t offset, uint8_t *data, uint32_t len, void *ctx);
extern void boot_board_init(void);
extern uint8_t boot_uart_getc_timeout(uint32_t timeout_ms, uint8_t *ch);
extern void boot_uart_puts(const char *s);

static void run_recovery_cli(const BootStorageOps *ops)
{
    uint8_t ch = 0U;
    boot_uart_puts("\r\n[eFuseRT Bootloader Recovery]\r\n"
                   "  [1] Status\r\n"
                   "  [2] Force rollback to Slot 1\r\n"
                   "  [3] Attempt jump to Active App\r\n"
                   "  [4] System Reset\r\n");
    for (;;) {
        if (boot_uart_getc_timeout(1000U, &ch) == 0U) {
            continue;
        }
        if (ch == '1') {
            UpgradeJournalRecord rec;
            if (boot_engine_load_journal(ops, &rec, NULL) != 0U) {
                char msg[96];
                snprintf(msg, sizeof(msg),
                         "Journal seq=%u state=%u cand=%u rb=%u tries=%u\r\n",
                         (unsigned)rec.sequence, rec.state, rec.candidate_slot,
                         rec.rollback_slot, rec.boot_attempts);
                boot_uart_puts(msg);
            } else {
                boot_uart_puts("Journal empty\r\n");
            }
        } else if (ch == '2') {
            if (boot_engine_install(ops, 1U) != 0U) {
                boot_uart_puts("Install OK -> jumping\r\n");
                (void)boot_jump_to_app(EFUSE_APP_FLASH_START);
            } else {
                boot_uart_puts("Install failed\r\n");
            }
        } else if (ch == '3') {
            (void)boot_jump_to_app(EFUSE_APP_FLASH_START);
            boot_uart_puts("App vector invalid\r\n");
        } else if (ch == '4') {
#if defined(STM32G474xx)
            NVIC_SystemReset();
#endif
        }
    }
}

int main(void)
{
    BootStorageOps ops = {
        .read_journal = target_read_journal,
        .write_journal = target_write_journal,
        .erase_slot = boot_w25q_erase_slot,
        .write_slot = boot_w25q_write_slot,
        .read_slot = boot_w25q_read_slot,
        .erase_app = target_erase_app,
        .write_app = target_write_app,
        .read_app = target_read_app,
        .ctx = NULL
    };
    uint8_t slot = 0U;
    uint8_t key = 0U;
    BootAction action;

    boot_board_init();
    boot_uart_puts("eFuseRT Bootloader: press 'w' within 500ms for recovery...\r\n");
    if (boot_uart_getc_timeout(500U, &key) != 0U && key == 'w') {
        run_recovery_cli(&ops);
    }

    action = boot_engine_on_boot(&ops, &slot);
    if (action == BOOT_ACTION_INSTALL_CANDIDATE ||
        action == BOOT_ACTION_RESTORE_ROLLBACK) {
        boot_uart_puts(action == BOOT_ACTION_RESTORE_ROLLBACK
                           ? "Restoring confirmed rollback image...\r\n"
                           : "Installing staged candidate image...\r\n");
        if (boot_engine_install(&ops, slot) == 0U) {
            boot_uart_puts("Install failed -> recovery CLI\r\n");
            run_recovery_cli(&ops);
        }
    } else if (action == BOOT_ACTION_STAY_IN_BOOTLOADER) {
        boot_uart_puts("No valid rollback source -> recovery CLI\r\n");
        run_recovery_cli(&ops);
    }

    if (boot_jump_to_app(EFUSE_APP_FLASH_START) == 0U) {
        boot_uart_puts("Invalid App vector -> recovery CLI\r\n");
        run_recovery_cli(&ops);
    }
    return 0;
}
