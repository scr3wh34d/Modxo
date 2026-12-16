#!/usr/bin/env python3
"""Standalone host decoder & live capture client for the Modxo General LPC Bus Analyzer.

Supports both firmware phases over the OOB CDC1 port (/dev/modxo-ctl or
/dev/serial/by-id/usb-Team_Resurgent_Modxo_*-if02):
  - Phase 1 (Option A): Software IO analyzer (`lpc log`, `lpc status`, HB-STALE
    post-mortem) with Xbox LPC port symbol table + stateful SuperIO/RTC/UART
    decoding.
  - Phase 2 (Option B): Passive PIO1 full-cycle tap (`lpc tap dump` and framed
    binary `lpc tap stream`) with wire-level TAR/SYNC/unclaimed decoding and
    flash-fetch basic-block control-flow trace reconstruction.

Examples::

    python3 tools/lpc_decode.py io --all
    python3 tools/lpc_decode.py io --file capture.txt --summary
    python3 tools/lpc_decode.py tap-dump --all --blocks
    python3 tools/lpc_decode.py tap-stream --cyc mem --seconds 5 --blocks
"""

from __future__ import annotations

import argparse
import glob
import json
import os
import re
import select
import struct
import termios
import time
from collections import Counter
from dataclasses import asdict, dataclass
from typing import Iterable

DEFAULT_DEVICE_CANDIDATES = (
    "/dev/modxo-ctl",
    "/dev/serial/by-id/usb-Team_Resurgent_Modxo_*-if02",
)


def find_device(explicit: str | None = None) -> str:
    if explicit:
        if not os.path.exists(explicit):
            raise FileNotFoundError(f"OOB device not found: {explicit}")
        return explicit
    for pattern in DEFAULT_DEVICE_CANDIDATES:
        if "*" in pattern:
            hits = sorted(glob.glob(pattern))
            if hits:
                return hits[0]
        elif os.path.exists(pattern):
            return pattern
    raise FileNotFoundError(
        "No Modxo OOB port; expected /dev/modxo-ctl or "
        "usb-Team_Resurgent_Modxo_*-if02"
    )


def open_oob_tty(path: str) -> int:
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    attrs[0] = 0
    attrs[1] = 0
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attrs[3] = 0
    attrs[4] = attrs[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    time.sleep(0.2)
    try:
        while os.read(fd, 4096):
            pass
    except BlockingIOError:
        pass
    return fd


# ---------------------------------------------------------------------------
# Xbox LPC port symbol table
# ---------------------------------------------------------------------------

EXACT_PORTS: dict[int, str] = {
    0x0020: "PIC1_CMD",
    0x0021: "PIC1_DATA",
    0x002E: "SUPERIO_IDX",
    0x002F: "SUPERIO_DATA",
    0x0040: "PIT_CH0",
    0x0041: "PIT_CH1",
    0x0042: "PIT_CH2",
    0x0043: "PIT_CMD",
    0x0060: "KBC_DATA",
    0x0061: "NMI_SPKR",
    0x0064: "KBC_STATUS",
    0x0070: "CMOS_IDX",
    0x0071: "CMOS_DATA",
    0x0080: "POST_80",
    0x00A0: "PIC2_CMD",
    0x00A1: "PIC2_DATA",
    0x00F7: "MODXO_BANKING",
    0x0CF8: "PCI_CFG_ADDR",
    0x0CFC: "PCI_CFG_DATA0",
    0x0CFD: "PCI_CFG_DATA1",
    0x0CFE: "PCI_CFG_DATA2",
    0x0CFF: "PCI_CFG_DATA3",
    0xDEA0: "OOB_HEARTBEAT",
    0xDEA4: "MODXO_NVM_SEL",
    0xDEA5: "MODXO_NVM_VAL",
    0xDEA8: "MODXO_LCD_CMD",
    0xDEA9: "MODXO_LCD_DATA",
    0xDEAA: "MODXO_LED_CMD",
    0xDEAB: "MODXO_LED_DATA",
    0xDEAD: "MODXO_CHIP_ID",
    0xDEAF: "MODXO_VARIANT_ID",
}

RTC_REG_NAMES: dict[int, str] = {
    0x00: "SEC",
    0x02: "MIN",
    0x04: "HOUR",
    0x06: "DOW",
    0x07: "DOM",
    0x08: "MON",
    0x09: "YEAR",
    0x0A: "REG_A(UIP)",
    0x0B: "REG_B(CTRL)",
    0x0C: "REG_C(IRQ)",
    0x0D: "REG_D(VRT)",
}

UART_REG_NAMES_DLAB0: dict[int, tuple[str, str]] = {
    0: ("COM1_RBR", "COM1_THR"),
    1: ("COM1_IER", "COM1_IER"),
    2: ("COM1_IIR", "COM1_FCR"),
    3: ("COM1_LCR", "COM1_LCR"),
    4: ("COM1_MCR", "COM1_MCR"),
    5: ("COM1_LSR", "COM1_LSR"),
    6: ("COM1_MSR", "COM1_MSR"),
    7: ("COM1_SCR", "COM1_SCR"),
}

UART_REG_NAMES_DLAB1: dict[int, tuple[str, str]] = {
    0: ("COM1_DLL", "COM1_DLL"),
    1: ("COM1_DLM", "COM1_DLM"),
}

LPC_CYCTYPE_NAMES: dict[int, str] = {
    0x0: "IO_R",
    0x2: "IO_W",
    0x4: "MEM_R",
    0x6: "MEM_W",
}


class PortSymbolDecoder:
    """Stateful Xbox LPC I/O symbol and register-context decoder."""

    def __init__(self) -> None:
        self.com1_dlab = False
        self.superio_idx: int | None = None
        self.cmos_idx: int | None = None

    def symbol(self, port: int, data: int, is_write: bool) -> tuple[str, str]:
        """Return (port_name, note) and update stateful register tracking."""
        if 0x03F8 <= port <= 0x03FF:
            off = port - 0x03F8
            if off == 3 and is_write:
                self.com1_dlab = bool(data & 0x80)
            if self.com1_dlab and off in UART_REG_NAMES_DLAB1:
                name = UART_REG_NAMES_DLAB1[off][1 if is_write else 0]
            else:
                name = UART_REG_NAMES_DLAB0[off][1 if is_write else 0]
            note = ""
            if off == 0 and not self.com1_dlab:
                if 0x20 <= data <= 0x7E:
                    note = f"'{chr(data)}'"
                elif data == 0x0A:
                    note = "'\\n'"
                elif data == 0x0D:
                    note = "'\\r'"
            return name, note

        if port == 0x002E and is_write:
            self.superio_idx = data
            if data == 0x55:
                return "SUPERIO_IDX", "enter config"
            if data == 0xAA:
                return "SUPERIO_IDX", "exit config"
            return "SUPERIO_IDX", f"reg=0x{data:02X}"

        if port == 0x002F:
            note = f"reg[0x{self.superio_idx:02X}]" if self.superio_idx is not None else ""
            return "SUPERIO_DATA", note

        if port == 0x0070 and is_write:
            self.cmos_idx = data & 0x7F
            rname = RTC_REG_NAMES.get(self.cmos_idx, f"0x{self.cmos_idx:02X}")
            return "CMOS_IDX", f"{rname} nmi_dis={int(bool(data & 0x80))}"

        if port == 0x0071:
            if self.cmos_idx is not None:
                rname = RTC_REG_NAMES.get(self.cmos_idx, f"0x{self.cmos_idx:02X}")
                extra = " UIP=1" if (self.cmos_idx == 0x0A and (data & 0x80)) else ""
                return "CMOS_DATA", f"{rname}{extra}"
            return "CMOS_DATA", ""

        if 0xC800 <= port <= 0xC8FF:
            return f"MCPX_DBG_{port:04X}", ""
        if 0x8000 <= port <= 0x80FF:
            return f"MCPX_ACPI_{port - 0x8000:02X}", ""

        if port in EXACT_PORTS:
            return EXACT_PORTS[port], ""

        return f"PORT_{port:04X}", ""


# ---------------------------------------------------------------------------
# Phase 1 (Option A) IO log parser
# ---------------------------------------------------------------------------

_IO_LINE_RE = re.compile(
    r"^(?P<idx>\d+)\s+\+(?P<rel>\d+)\s+(?P<dir>[RW])\s+"
    r"(?P<port>[0-9A-Fa-f]{4})\s+(?P<data>[0-9A-Fa-f]{2})\s+(?P<flags>\S+)$"
)


@dataclass
class IoLogEntry:
    idx: int
    rel_us: int
    is_write: bool
    port: int
    data: int
    claimed: bool
    watch_hit: bool
    symbol: str = ""
    note: str = ""


def parse_io_log_lines(lines: Iterable[str]) -> list[IoLogEntry]:
    dec = PortSymbolDecoder()
    entries: list[IoLogEntry] = []
    for raw in lines:
        m = _IO_LINE_RE.match(raw.strip())
        if not m:
            continue
        is_write = m.group("dir") == "W"
        port = int(m.group("port"), 16)
        data = int(m.group("data"), 16)
        flags = m.group("flags")
        sym, note = dec.symbol(port, data, is_write)
        entries.append(
            IoLogEntry(
                idx=int(m.group("idx")),
                rel_us=int(m.group("rel")),
                is_write=is_write,
                port=port,
                data=data,
                claimed="C" in flags,
                watch_hit="*" in flags,
                symbol=sym,
                note=note,
            )
        )
    return entries


# ---------------------------------------------------------------------------
# Phase 2 (Option B) Passive PIO1 tap record decoder + binary stream framing
# ---------------------------------------------------------------------------

_TAP_LINE_RE = re.compile(r"^(?P<idx>\d+)\s+(?P<addr>[0-9A-Fa-f]{8})\s+(?P<meta>[0-9A-Fa-f]{8})$")


@dataclass
class TapCycle:
    idx: int
    cyctype: int
    cyc_name: str
    is_mem: bool
    is_write: bool
    addr: int
    data: int | None
    claimed: bool
    sync_waits: int
    raw_meta: int
    symbol: str = ""
    note: str = ""


def decode_tap_record(idx: int, addr: int, meta: int, dec: PortSymbolDecoder | None = None) -> TapCycle:
    """Decode one 64-bit PIO1 lpc_tap record ({addr, meta})."""
    cyctype = (meta >> 28) & 0xF
    cyc_name = LPC_CYCTYPE_NAMES.get(cyctype, f"CYC_{cyctype:X}")
    is_mem = bool(cyctype & 0x4)
    is_write = bool(cyctype & 0x2)

    nibbles = [(meta >> (24 - 4 * i)) & 0xF for i in range(7)]

    data: int | None = None
    claimed = False
    sync_waits = 0

    if is_write:
        data = (nibbles[1] << 4) | nibbles[0]
        for n in nibbles[4:]:
            if n == 0x0:
                claimed = True
                break
            if n in (0x5, 0x6):
                sync_waits += 1
            elif n == 0xF:
                break
    else:
        for i in range(2, 5):
            n = nibbles[i]
            if n == 0x0:
                claimed = True
                if i + 2 < len(nibbles):
                    data = (nibbles[i + 2] << 4) | nibbles[i + 1]
                break
            if n in (0x5, 0x6):
                sync_waits += 1
            elif n == 0xF:
                break

    sym = ""
    note = ""
    if not is_mem:
        # lpc_tap.pio captures 9 nibbles starting at the MCPX's post-CT/DR pad
        # clock; the pad spills off the 32-bit ISR, so the 16-bit IO port lands
        # at word0[31:16]. MEM words are right-aligned 32-bit addresses.
        addr = (addr >> 16) & 0xFFFF
        if dec is not None and data is not None:
            sym, note = dec.symbol(addr, data, is_write)
    else:
        sym = "BIOS_FLASH" if 0xFFF00000 <= addr <= 0xFFFFFFFF else "LPC_MEM"

    return TapCycle(
        idx=idx,
        cyctype=cyctype,
        cyc_name=cyc_name,
        is_mem=is_mem,
        is_write=is_write,
        addr=addr,
        data=data,
        claimed=claimed,
        sync_waits=sync_waits,
        raw_meta=meta,
        symbol=sym,
        note=note,
    )


def parse_tap_dump_lines(lines: Iterable[str]) -> list[TapCycle]:
    dec = PortSymbolDecoder()
    out: list[TapCycle] = []
    for raw in lines:
        m = _TAP_LINE_RE.match(raw.strip())
        if not m:
            continue
        out.append(
            decode_tap_record(
                int(m.group("idx")),
                int(m.group("addr"), 16),
                int(m.group("meta"), 16),
                dec,
            )
        )
    return out


def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def parse_tap_stream_bytes(buf: bytes) -> tuple[list[tuple[int, int, list[tuple[int, int]]]], bytes]:
    """Parse framed binary packets from a CDC1 stream buffer."""
    frames: list[tuple[int, int, list[tuple[int, int]]]] = []
    pos = 0
    n = len(buf)
    while pos + 10 <= n:
        if buf[pos] != 0xAA or buf[pos + 1] != 0x55:
            pos += 1
            continue
        seq, count, drops = struct.unpack_from("<HHH", buf, pos + 2)
        if count > 64:
            pos += 1
            continue
        frame_len = 8 + count * 8 + 2
        if pos + frame_len > n:
            break
        expected_crc = struct.unpack_from("<H", buf, pos + 8 + count * 8)[0]
        actual_crc = crc16_ccitt(buf[pos : pos + 8 + count * 8])
        if actual_crc != expected_crc:
            pos += 2
            continue
        recs = [
            struct.unpack_from("<II", buf, pos + 8 + i * 8)
            for i in range(count)
        ]
        frames.append((seq, drops, recs))
        pos += frame_len
    return frames, buf[pos:]


@dataclass
class FlashBasicBlock:
    start_addr: int
    end_addr: int
    length: int
    first_idx: int


def collapse_flash_blocks(cycles: Iterable[TapCycle]) -> list[FlashBasicBlock]:
    """Collapse sequential MEM_R fetches into basic-block address ranges."""
    blocks: list[FlashBasicBlock] = []
    cur: FlashBasicBlock | None = None
    for c in cycles:
        if not (c.is_mem and not c.is_write):
            continue
        if cur is not None and c.addr == cur.end_addr + 1:
            cur.end_addr = c.addr
            cur.length += 1
        else:
            if cur is not None:
                blocks.append(cur)
            cur = FlashBasicBlock(
                start_addr=c.addr,
                end_addr=c.addr,
                length=1,
                first_idx=c.idx,
            )
    if cur is not None:
        blocks.append(cur)
    return blocks


def transact_multiline(fd: int, cmd: str, timeout: float = 2.0) -> str:
    os.write(fd, (cmd + "\r\n").encode())
    out = b""
    deadline = time.time() + timeout
    while time.time() < deadline:
        ready, _, _ = select.select([fd], [], [], 0.15)
        if not ready:
            if out:
                text = out.decode(errors="replace")
                if text.rstrip().endswith("OK") or text.lstrip().startswith("ERR"):
                    break
            continue
        try:
            chunk = os.read(fd, 4096)
        except BlockingIOError:
            continue
        if not chunk:
            break
        out += chunk
        text = out.decode(errors="replace")
        lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
        if lines and (lines[-1] == "OK" or lines[0].startswith("ERR")):
            break
    return out.decode(errors="replace")


def fetch_all_pages(fd: int, prefix: str, page_size: int = 48) -> list[str]:
    all_lines: list[str] = []
    offset = 0
    while True:
        reply = transact_multiline(fd, f"{prefix} {page_size} {offset}")
        lines = reply.splitlines()
        if not lines or lines[0].startswith("ERR"):
            raise RuntimeError(f"OOB error: {reply.strip()}")
        m = re.search(r"total=(\d+)\s+offset=(\d+)\s+n=(\d+)", lines[0])
        if not m:
            break
        total = int(m.group(1))
        got = int(m.group(3))
        all_lines.extend(lines[1:])
        offset += got
        if got == 0 or offset >= total:
            break
    return all_lines


def print_io_entries(entries: list[IoLogEntry], as_json: bool, summary: bool) -> None:
    if as_json:
        for e in entries:
            print(json.dumps(asdict(e)))
        return
    prev_us = entries[0].rel_us if entries else 0
    for e in entries:
        dt = e.rel_us - prev_us
        prev_us = e.rel_us
        rw = "W" if e.is_write else "R"
        flg = ("C" if e.claimed else "-") + ("*" if e.watch_hit else "-")
        extra = f"  ; {e.note}" if e.note else ""
        print(
            f"{e.idx:4d}  +{e.rel_us:8d}us (+{dt:5d}us)  {rw}  0x{e.port:04X}  "
            f"0x{e.data:02X}  [{flg}]  {e.symbol}{extra}"
        )
    if summary and entries:
        counts = Counter((e.port, e.symbol) for e in entries)
        print("\n--- Hang-forensics summary ---")
        print(f"Total entries: {len(entries)}, span: {entries[-1].rel_us - entries[0].rel_us} us")
        print("Top ports:")
        for (port, sym), cnt in counts.most_common(10):
            print(f"  0x{port:04X} ({sym}): {cnt}")


def print_tap_cycles(cycles: list[TapCycle], as_json: bool, blocks: bool) -> None:
    if blocks:
        for b in collapse_flash_blocks(cycles):
            print(f"[{b.first_idx:5d}] 0x{b.start_addr:08X}..0x{b.end_addr:08X} ({b.length} B)")
        return
    if as_json:
        for c in cycles:
            print(json.dumps(asdict(c)))
        return
    for c in cycles:
        addr_s = f"0x{c.addr:08X}" if c.is_mem else f"0x{c.addr:04X}    "
        data_s = f"0x{c.data:02X}" if c.data is not None else " -- "
        clm = "C" if c.claimed else "U"
        extra = f"  ; {c.note}" if c.note else ""
        print(f"{c.idx:5d}  {c.cyc_name:5s}  {addr_s}  {data_s}  [{clm} w={c.sync_waits}]  {c.symbol}{extra}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Modxo General LPC Bus Analyzer decoder")
    ap.add_argument("-d", "--device", default=None, help="OOB tty (default: /dev/modxo-ctl)")
    sub = ap.add_subparsers(dest="mode", required=True)

    p_io = sub.add_parser("io", help="Fetch or decode Phase 1 software IO log")
    p_io.add_argument("--file", default=None, help="Decode saved `lpc log` text file instead of live device")
    p_io.add_argument("--all", action="store_true", help="Fetch all pages from ring")
    p_io.add_argument("--count", type=int, default=32, help="Entries to fetch (when not --all)")
    p_io.add_argument("--json", action="store_true", help="Emit JSONL")
    p_io.add_argument("--summary", action="store_true", help="Append hang-forensics summary")

    p_td = sub.add_parser("tap-dump", help="Fetch or decode Phase 2 `lpc tap dump`")
    p_td.add_argument("--file", default=None, help="Decode saved `lpc tap dump` text file")
    p_td.add_argument("--all", action="store_true", help="Fetch all pages from SRAM tap buffer")
    p_td.add_argument("--count", type=int, default=32)
    p_td.add_argument("--json", action="store_true")
    p_td.add_argument("--blocks", action="store_true", help="Collapse sequential flash fetches into basic blocks")

    p_ts = sub.add_parser("tap-stream", help="Capture live Phase 2 binary stream from CDC1")
    p_ts.add_argument("--cyc", choices=("all", "mem", "io"), default="all")
    p_ts.add_argument("--seconds", type=float, default=3.0, help="Capture duration in seconds")
    p_ts.add_argument("--json", action="store_true")
    p_ts.add_argument("--blocks", action="store_true")

    args = ap.parse_args(argv)

    if args.mode == "io":
        if args.file:
            with open(args.file, encoding="utf-8") as fh:
                lines = fh.readlines()
        else:
            fd = open_oob_tty(find_device(args.device))
            try:
                lines = (
                    fetch_all_pages(fd, "lpc log")
                    if args.all
                    else transact_multiline(fd, f"lpc log {args.count}").splitlines()
                )
            finally:
                os.close(fd)
        print_io_entries(parse_io_log_lines(lines), as_json=args.json, summary=args.summary)
        return 0

    if args.mode == "tap-dump":
        if args.file:
            with open(args.file, encoding="utf-8") as fh:
                lines = fh.readlines()
        else:
            fd = open_oob_tty(find_device(args.device))
            try:
                lines = (
                    fetch_all_pages(fd, "lpc tap dump")
                    if args.all
                    else transact_multiline(fd, f"lpc tap dump {args.count}").splitlines()
                )
            finally:
                os.close(fd)
        print_tap_cycles(parse_tap_dump_lines(lines), as_json=args.json, blocks=args.blocks)
        return 0

    if args.mode == "tap-stream":
        fd = open_oob_tty(find_device(args.device))
        dec = PortSymbolDecoder()
        cycles: list[TapCycle] = []
        raw_buf = b""
        idx = 0
        try:
            os.write(fd, f"lpc tap start {args.cyc} stream\r\n".encode())
            deadline = time.time() + args.seconds
            while time.time() < deadline:
                ready, _, _ = select.select([fd], [], [], 0.1)
                if not ready:
                    continue
                try:
                    chunk = os.read(fd, 8192)
                except BlockingIOError:
                    continue
                if not chunk:
                    break
                raw_buf += chunk
                frames, raw_buf = parse_tap_stream_bytes(raw_buf)
                for _seq, _drops, recs in frames:
                    for addr, meta in recs:
                        cycles.append(decode_tap_record(idx, addr, meta, dec))
                        idx += 1
        finally:
            try:
                os.write(fd, b"q")
                time.sleep(0.1)
            except OSError:
                pass
            os.close(fd)
        print_tap_cycles(cycles, as_json=args.json, blocks=args.blocks)
        return 0

    return 2


if __name__ == "__main__":
    raise SystemExit(main())
