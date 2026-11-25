# eFuseRT — STM32G474 DC Power Protection, FDCAN Telemetry & Transactional Bootloader

**eFuseRT** is a focused, clean 4-channel DC power distribution & protection firmware with a unified transactional Bootloader for **STM32G474RET6** (170 MHz Cortex-M4F, Dual-Bank Flash) and **FreeRTOS** (full static allocation).

Designed for power-electronics embedded software roles, it pairs deterministic RTOS scheduling, ADC DMA voltage/current protection, `FDCAN` telemetry & remote control, and `RTC Tickless STOP` standby with a power-cut-resilient Dual-Copy WAL Bootloader.

## Architecture Overview

```text
  [Inputs & Hardware Safety]
    ADC1 DMA (PA0..PA3, PC0) ──► control_task (Prio 6) ──► TIM1 CH1..CH4 PWM (PA8..PA11)
    E-Stop (PB12 / TIM1_BKIN) ─► Immediate hardware TIM1 MOE cut (CPU-independent)
    FDCAN1 (PB8/PB9) ──────────► Remote commands & 100 ms telemetry frames

  [FreeRTOS Tasks — Static Allocation Only]
    control_task (Prio 6)    ──► Single-writer PduController (Soft-Start, OVP/UVLO, 50 ms OCP)
    supervisor_task (Prio 4) ──► Adaptive IWDG watchdog + Trial Boot confirmation
    ui_task (Prio 2)         ──► 1-slot xQueueOverwrite mailbox + dirty-field SPI LCD
    ota_task (Prio 1)        ──► USART3 DMA+IDLE -> Lock-free SPSC Ring -> W25Q64 Slots

  [Low Power & Persistent Reliability]
    RTC WUT (LSE PC14/15)    ──► Tickless STOP in STANDBY + inactivity backlight dimming
    W25Q64 (SPI1 Mutex)      ──► FaultLog (4 KiB sector) + Protected Rollback Slots 1/2
    Internal Dual-Copy WAL   ──► READY -> INSTALLING -> TRIAL -> CONFIRMED / 3-crash ROLLBACK
```

## Hardware Pinout (`STM32G474RET6`, LQFP64)

| Subsystem | Peripheral / Pins | Role |
| --- | --- | --- |
| 4-Ch Gate PWM | `TIM1_CH1..CH4` (`PA8..PA11`) | 20 kHz PWM soft-start & fast cut |
| Hardware E-Stop | `TIM1_BKIN` (`PB12`) | Instant CPU-independent gate disable |
| Voltage & Current Sense | `ADC1` DMA (`PA0..PA3`, `PC0`) | 4 channel currents + bus voltage |
| Industrial / Vehicle Bus | `FDCAN1` (`PB8/PB9`) | Remote control (`0x201`) & telemetry (`0x101`) |
| OTA Serial Link | `USART3` (`PC10/PC11`) | Circular DMA RX + IDLE/HT/TC live-pointer drain |
| Shared SPI1 Storage/UI | `SPI1` (`PA5/6/7`), W25Q64 (`PA4`), LCD (`PB0/1/2/10`) | Mutex-serialized Flash + partial-refresh TFT |
| Low Power RTC | Dedicated `LSE` (`PC14/15`) + RTC WUT | Tickless STOP in `STANDBY` |

## Host Verification (Verified Now)

```bash
bash tests/run_host_tests.sh
python3 tools/efuse_host.py self-test
```

## Verification Boundary

- **Verified**: Host C11 `-Wall -Wextra -Werror -fsanitize=address,undefined` test suites (`test_shared`, `test_pdu`, `test_ota_e2e`), `-fsyntax-only` compilation of all STM32G474 target modules, and Python OTA framing/CRC self-tests.
- **Pending Board Bring-up**: Physical STM32G474 ADC calibration, oscilloscope `TIM1_BKIN` cut latency, live `FDCAN1` bus tests, Tickless STOP current measurement, and physical power-cut rig verification.
