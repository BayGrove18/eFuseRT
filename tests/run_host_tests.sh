#!/usr/bin/env bash
set -euo pipefail

CFLAGS="-std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
INCLUDES="-Ishared -Icore -Ibootloader -Iapp/drivers"

mkdir -p build_host

echo "[1/3] Building & running test_shared..."
gcc $CFLAGS $INCLUDES \
    shared/crc.c shared/image_contract.c shared/upgrade_journal.c \
    shared/ring_buffer.c shared/frame_codec.c tests/test_shared.c \
    -o build_host/test_shared
./build_host/test_shared

echo "[2/3] Building & running test_pdu..."
gcc $CFLAGS $INCLUDES \
    shared/crc.c core/pdu_controller.c core/fdcan_protocol.c \
    core/fault_log.c core/supervisor_logic.c app/drivers/w25q64.c \
    tests/test_pdu.c \
    -o build_host/test_pdu
./build_host/test_pdu

echo "[3/3] Building & running test_ota_e2e..."
gcc $CFLAGS $INCLUDES \
    shared/crc.c shared/image_contract.c shared/upgrade_journal.c \
    shared/frame_codec.c bootloader/boot_engine.c tests/test_ota_e2e.c \
    -o build_host/test_ota_e2e
./build_host/test_ota_e2e

echo "ALL HOST TESTS PASSED!"
