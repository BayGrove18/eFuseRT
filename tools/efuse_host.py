#!/usr/bin/env python3
"""eFuseRT Host Tooling: OTA Frame Packer and C-ABI Self-Test."""

import argparse
import struct
import sys
import zlib
from pathlib import Path

FRAME_SYNC_0 = 0xA5
FRAME_SYNC_1 = 0x5A
FRAME_TYPE_BEGIN = 0x01
FRAME_TYPE_DATA = 0x02
FRAME_TYPE_FINISH = 0x03

EFUSE_IMAGE_MAGIC = 0x45465553
EFUSE_IMAGE_SCHEMA = 1
EFUSE_APP_FLASH_START = 0x0800C000
EFUSE_FRAME_MAX_PAYLOAD = 240


def crc16_ccitt(data: bytes, init: int = 0xFFFF) -> int:
    crc = init
    for b in data:
        crc ^= (b << 8) & 0xFFFF
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def crc32_ieee(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def build_image_header(fw_bytes: bytes, fw_version: int, security_epoch: int = 1,
                       target_addr: int = EFUSE_APP_FLASH_START) -> bytes:
    img_crc = crc32_ieee(fw_bytes)
    body = struct.pack(
        "<7I",
        EFUSE_IMAGE_MAGIC,
        EFUSE_IMAGE_SCHEMA,
        fw_version,
        security_epoch,
        len(fw_bytes),
        img_crc,
        target_addr,
    )
    hdr_crc = crc32_ieee(body)
    return body + struct.pack("<I", hdr_crc)


def encode_frame(frame_type: int, seq: int, payload: bytes = b"") -> bytes:
    if len(payload) > EFUSE_FRAME_MAX_PAYLOAD:
        raise ValueError(f"Payload too large: {len(payload)}")
    core = struct.pack("<BHH", frame_type, seq, len(payload)) + payload
    crc = crc16_ccitt(core)
    return bytes([FRAME_SYNC_0, FRAME_SYNC_1]) + core + struct.pack("<H", crc)


def pack_ota_stream(fw_bytes: bytes, fw_version: int, chunk_size: int = 128) -> list[bytes]:
    if len(fw_bytes) == 0 or (len(fw_bytes) % 4) != 0:
        raise ValueError("Firmware size must be non-zero and 4-byte aligned")
    hdr = build_image_header(fw_bytes, fw_version)
    frames = [encode_frame(FRAME_TYPE_BEGIN, 0, hdr)]
    seq = 0
    for off in range(0, len(fw_bytes), chunk_size):
        chunk = fw_bytes[off:off + chunk_size]
        frames.append(encode_frame(FRAME_TYPE_DATA, seq, chunk))
        seq += 1
    frames.append(encode_frame(FRAME_TYPE_FINISH, seq, b""))
    return frames


def decode_frame(raw: bytes) -> tuple[int, int, bytes]:
    if len(raw) < 9 or raw[0] != FRAME_SYNC_0 or raw[1] != FRAME_SYNC_1:
        raise ValueError("Invalid frame sync")
    ftype, seq, length = struct.unpack("<BHH", raw[2:7])
    if len(raw) != 9 + length:
        raise ValueError("Frame length mismatch")
    payload = raw[7:7 + length]
    (rx_crc,) = struct.unpack("<H", raw[7 + length:9 + length])
    calc_crc = crc16_ccitt(raw[2:7 + length])
    if rx_crc != calc_crc:
        raise ValueError(f"CRC16 mismatch: got 0x{rx_crc:04X}, expected 0x{calc_crc:04X}")
    return ftype, seq, payload


def cmd_pack(args: argparse.Namespace) -> int:
    fw_bytes = Path(args.input).read_bytes()
    pad = (-len(fw_bytes)) % 4
    if pad:
        fw_bytes += b"\xFF" * pad
    ver = int(args.version, 0)
    frames = pack_ota_stream(fw_bytes, ver, args.chunk)
    Path(args.output).write_bytes(b"".join(frames))
    print(f"Packed {len(fw_bytes)} B into {len(frames)} frames -> {args.output}")
    return 0


def cmd_self_test(_args: argparse.Namespace) -> int:
    assert crc32_ieee(b"123456789") == 0xCBF43926, "CRC32 vector mismatch"
    assert crc16_ccitt(b"123456789") == 0x29B1, "CRC16-CCITT vector mismatch"

    synthetic_fw = bytes((i & 0xFF) for i in range(512))
    frames = pack_ota_stream(synthetic_fw, fw_version=0x00020000, chunk_size=128)
    assert len(frames) == 6

    reconstructed = bytearray()
    hdr_rx = None
    for idx, f in enumerate(frames):
        ftype, seq, payload = decode_frame(f)
        if idx == 0:
            assert ftype == FRAME_TYPE_BEGIN and seq == 0 and len(payload) == 32
            hdr_rx = payload
        elif idx < len(frames) - 1:
            assert ftype == FRAME_TYPE_DATA and seq == idx - 1
            reconstructed.extend(payload)
        else:
            assert ftype == FRAME_TYPE_FINISH and seq == 4 and len(payload) == 0

    assert bytes(reconstructed) == synthetic_fw
    assert hdr_rx is not None
    magic, schema, ver, epoch, sz, crc, addr, hcrc = struct.unpack("<8I", hdr_rx)
    assert magic == EFUSE_IMAGE_MAGIC and schema == EFUSE_IMAGE_SCHEMA
    assert ver == 0x00020000 and epoch == 1 and sz == 512
    assert crc == crc32_ieee(synthetic_fw) and addr == EFUSE_APP_FLASH_START
    assert hcrc == crc32_ieee(hdr_rx[:28])
    print("efuse_host.py self-test passed (CRC16/CRC32/Header/Frames verified)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="eFuseRT Host Utility")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_pack = sub.add_parser("pack", help="Pack binary into A5 5A OTA frame stream")
    p_pack.add_argument("input", help="Input .bin path")
    p_pack.add_argument("output", help="Output .ota stream path")
    p_pack.add_argument("--version", default="0x00010000", help="FW version hex/int")
    p_pack.add_argument("--chunk", type=int, default=128, help="Data chunk size")
    p_pack.set_defaults(func=cmd_pack)

    p_test = sub.add_parser("self-test", help="Run C-ABI framing & CRC verification")
    p_test.set_defaults(func=cmd_self_test)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
