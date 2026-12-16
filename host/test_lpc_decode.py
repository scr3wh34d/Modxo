"""Unit tests for tools/lpc_decode.py."""

from __future__ import annotations

import importlib.util
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]


def _load_decoder():
    name = "modxo_lpc_decode"
    spec = importlib.util.spec_from_file_location(name, REPO / "tools/lpc_decode.py")
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


lpc_decode = _load_decoder()


def test_parse_io_log_and_stateful_symbols() -> None:
    lines = [
        "OK lpc log total=7 offset=0 n=7",
        "0 +0 W 0080 A1 C-",
        "1 +10 W 0070 8A --",
        "2 +25 R 0071 80 --",
        "3 +40 W 03FB 83 C-",
        "4 +55 W 03F8 01 C-",
        "5 +70 W 03FB 03 C-",
        "6 +85 W 03F8 48 C*",
        "OK",
    ]
    entries = lpc_decode.parse_io_log_lines(lines)
    assert len(entries) == 7
    assert entries[0].symbol == "POST_80"
    assert entries[0].claimed is True
    assert entries[1].symbol == "CMOS_IDX"
    assert "REG_A(UIP)" in entries[1].note
    assert entries[2].symbol == "CMOS_DATA"
    assert "UIP=1" in entries[2].note
    assert entries[4].symbol == "COM1_DLL"
    assert entries[6].symbol == "COM1_THR"
    assert entries[6].note == "'H'"
    assert entries[6].watch_hit is True


def test_decode_tap_records_io_mem_and_unclaimed() -> None:
    dec = lpc_decode.PortSymbolDecoder()
    meta_iow = (0x2 << 28) | (0xA << 24) | (0x5 << 20) | (0xF << 16) | (0xF << 12) | (0x0 << 8) | (0xF << 4) | 0xF
    # lpc_tap.pio samples 9 nibbles; the CT/DR pad nibble spills off the ISR and
    # the 16-bit port lands at word0[31:16].
    c_iow = lpc_decode.decode_tap_record(0, 0x00800000, meta_iow, dec)
    assert c_iow.cyc_name == "IO_W"
    assert c_iow.addr == 0x0080
    assert c_iow.data == 0x5A
    assert c_iow.claimed is True
    assert c_iow.symbol == "POST_80"

    meta_memr = (0x4 << 28) | (0xF << 24) | (0xF << 20) | (0x5 << 16) | (0x0 << 12) | (0x9 << 8) | (0xE << 4) | 0xF
    c_memr = lpc_decode.decode_tap_record(1, 0xFFF00000, meta_memr, dec)
    assert c_memr.cyc_name == "MEM_R"
    assert c_memr.is_mem is True
    assert c_memr.data == 0xE9
    assert c_memr.claimed is True
    assert c_memr.sync_waits == 1
    assert c_memr.symbol == "BIOS_FLASH"

    meta_uncl = (0x0 << 28) | 0x0FFFFFFF
    c_uncl = lpc_decode.decode_tap_record(2, 0x01230000, meta_uncl, dec)
    assert c_uncl.claimed is False
    assert c_uncl.data is None


def test_tap_stream_framing_and_crc16() -> None:
    assert lpc_decode.crc16_ccitt(b"123456789") == 0x29B1

    recs = [(0xFFF00000, 0x4FF09EFF), (0xFFF00001, 0x4FF012FF)]
    header = struct.pack("<BBHHH", 0xAA, 0x55, 7, len(recs), 0)
    payload = b"".join(struct.pack("<II", a, m) for a, m in recs)
    crc = struct.pack("<H", lpc_decode.crc16_ccitt(header + payload))
    raw = b"noise" + header + payload + crc + b"\xAA\x55\x08"

    frames, rem = lpc_decode.parse_tap_stream_bytes(raw)
    assert len(frames) == 1
    seq, drops, got_recs = frames[0]
    assert seq == 7
    assert drops == 0
    assert got_recs == recs
    assert rem == b"\xAA\x55\x08"


def test_collapse_flash_blocks() -> None:
    meta = (0x4 << 28) | 0x0FF012FF
    cycles = [
        lpc_decode.decode_tap_record(0, 0xFFF00000, meta),
        lpc_decode.decode_tap_record(1, 0xFFF00001, meta),
        lpc_decode.decode_tap_record(2, 0xFFF00002, meta),
        lpc_decode.decode_tap_record(3, 0xFFF00100, meta),
        lpc_decode.decode_tap_record(4, 0xFFF00101, meta),
    ]
    blocks = lpc_decode.collapse_flash_blocks(cycles)
    assert len(blocks) == 2
    assert (blocks[0].start_addr, blocks[0].end_addr, blocks[0].length) == (0xFFF00000, 0xFFF00002, 3)
    assert (blocks[1].start_addr, blocks[1].end_addr, blocks[1].length) == (0xFFF00100, 0xFFF00101, 2)
