cmake_minimum_required(VERSION 3.16)
project(eFuseRT C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(BUILD_HOST_TESTS "Build host simulation and unit tests" ON)
option(BUILD_TARGET_FIRMWARE "Build STM32G474 target binaries (requires STM32CubeG4 & FreeRTOS)" OFF)

add_library(efuse_shared STATIC
    shared/crc.c
    shared/image_contract.c
    shared/upgrade_journal.c
    shared/ring_buffer.c
    shared/frame_codec.c
)
target_include_directories(efuse_shared PUBLIC shared)
target_compile_options(efuse_shared PRIVATE -Wall -Wextra -Werror)

add_library(efuse_core STATIC
    core/pdu_controller.c
    core/fdcan_protocol.c
    core/fault_log.c
    core/supervisor_logic.c
)
target_include_directories(efuse_core PUBLIC core shared)
target_link_libraries(efuse_core PUBLIC efuse_shared)
target_compile_options(efuse_core PRIVATE -Wall -Wextra -Werror)

add_library(efuse_boot_engine STATIC
    bootloader/boot_engine.c
)
target_include_directories(efuse_boot_engine PUBLIC bootloader shared)
target_link_libraries(efuse_boot_engine PUBLIC efuse_shared)
target_compile_options(efuse_boot_engine PRIVATE -Wall -Wextra -Werror)

if(BUILD_HOST_TESTS)
    enable_testing()

    add_executable(test_shared tests/test_shared.c)
    target_link_libraries(test_shared PRIVATE efuse_shared)
    add_test(NAME test_shared COMMAND test_shared)

    add_executable(test_pdu tests/test_pdu.c app/drivers/w25q64.c)
    target_include_directories(test_pdu PRIVATE app/drivers)
    target_link_libraries(test_pdu PRIVATE efuse_core)
    add_test(NAME test_pdu COMMAND test_pdu)

    add_executable(test_ota_e2e tests/test_ota_e2e.c)
    target_link_libraries(test_ota_e2e PRIVATE efuse_boot_engine)
    add_test(NAME test_ota_e2e COMMAND test_ota_e2e)
endif()

if(BUILD_TARGET_FIRMWARE)
    if(NOT DEFINED STM32CUBEG4_DIR OR NOT DEFINED FREERTOS_DIR)
        message(FATAL_ERROR "Set -DSTM32CUBEG4_DIR=... and -DFREERTOS_DIR=... to build G474 ELF targets")
    endif()

    add_executable(efuse_bootloader.elf
        bootloader/boot_main.c
        bootloader/boot_jump.c
    )
    target_compile_definitions(efuse_bootloader.elf PRIVATE STM32G474xx USE_HAL_DRIVER)
    target_link_libraries(efuse_bootloader.elf PRIVATE efuse_boot_engine)
    target_link_options(efuse_bootloader.elf PRIVATE
        -T${CMAKE_CURRENT_SOURCE_DIR}/bootloader/stm32g474_boot.ld
        -Wl,-Map=efuse_bootloader.map,--gc-sections
    )

    add_executable(efuse_app.elf
        app/app_main.c
        app/app_tasks.c
        app/app_ota.c
        app/app_ui.c
        app/app_power.c
        app/drivers/hal_board_g474.c
        app/drivers/w25q64.c
    )
    target_include_directories(efuse_app.elf PRIVATE app app/port app/drivers)
    target_compile_definitions(efuse_app.elf PRIVATE STM32G474xx USE_HAL_DRIVER)
    target_link_libraries(efuse_app.elf PRIVATE efuse_core efuse_boot_engine)
    target_link_options(efuse_app.elf PRIVATE
        -T${CMAKE_CURRENT_SOURCE_DIR}/app/stm32g474_app.ld
        -Wl,-Map=efuse_app.map,--gc-sections
    )
endif()
