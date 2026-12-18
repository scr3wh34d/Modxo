![Modchip + Axolotl = Modxo](images/logo.png) <img src="images/Shalx-TR.png" height="176">

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://github.com/Team-Resurgent/Repackinator/blob/main/LICENSE.md)
[![.NET](https://github.com/Team-Resurgent/Modxo/actions/workflows/BundleModxo.yml/badge.svg)](https://github.com/Team-Resurgent/Modxo/actions/workflows/BundleModxo.yml)
[![Discord](https://img.shields.io/badge/chat-on%20discord-7289da.svg?logo=discord)](https://discord.gg/VcdSfajQGK)
<!--Translated by: Emmanuelito18-->

# Translated versions

> [!NOTE]
> Some translations could be outdated and may take a while to be updated than english version.

- [English](https://github.com/Team-Resurgent/Modxo/blob/main/README.md)
- [Español](https://github.com/Team-Resurgent/Modxo/blob/main/README%20ES-MX.md)
- [Portuguese](https://github.com/Team-Resurgent/Modxo/blob/main/README%20PT-BR.md)
- [Nederlands](https://github.com/Team-Resurgent/Modxo/blob/main/README%20NL.md)
- More translations coming soon

# Modxo

Modxo (pronnounced "Modsho") is an RP2040 firmware that converts a Raspberry Pi Pico (or similar RP2040-based device) into an Original Xbox-compatible LPC peripheral device.

Modxo can be used for loading an Xbox BIOS image from the LPC port, as well as for interfacing compatible Xbox software with peripheral devices such as HD44780 displays or addressable RGB LEDs.

Modxo is *not* a modchip. Whereas legacy modchips rely on largely obsolete hardware like LPC flash storage chips or expensive programmable logic ICs, Modxo is the first fully software-defined implementation of an LPC peripheral device. It is open source software, mostly written in C, developed using the official Raspberry Pi Pico SDK and designed to run on RP2040-based hardware.

No specialized hardware or complicated tooling is needed to load Modxo on a compatible device -- in most cased just a USB cable is all that is necessary. And installation works much like legacy devices -- all that is needed for installation is a compatible RP2040-based device, a few resistors, wire and basic soldering equipment. Custom PCBs exist to simplify the installation process even further.

## PrometheOS

If you want to upgrade the Modxo part of PrometheOS, see Upgrading PrometheOS's Modxo steps below.
However if you just want to install PrometheOS you can disregard the instructions below as PrometheOS already contains a working version of Modxo so all you need to do is:

1) Use Pandora
2) Download the relevant .uf2 for your pi variant e.g. RP2040 Zero & Tiny Prometheos VX.X.X.uf2 

## How to Install

### Requirements

- An Xbox (any revision) with a working LPC Port. 1.6 Xboxes will need an LPC rebuild.
- A RP2040 development board. There may be some clone boards that are not compatible. The following boards are known to work with Modxo:
- - Official Raspberry Pi Pico
  - Official Raspberry Pi Pico 2
  - YD-RP2040
  - RP2040 Zero/Tiny
  - XIAO RP2040
- 4 100 Ohm resistors (tested with 1/4 W resistors)
- 1 1N4148 Diode (technically optional but highly recommended with certain development boards, see board-specific installation instructions below for more information)

### Flashing firmware

#### Packing Bios

1. Go to [https://team-resurgent.github.io/modxo/](https://team-resurgent.github.io/Modxo/)
2. Drag and Drop your bios file
3. UF2 File with bios image will be downloaded

#### Flashing steps (Single Bios)

> [!IMPORTANT]
> The following steps are not required if you intend to use PrometheOS, and just flash PrometheOS-{board-variant}.uf2 directly...

1. Connect Raspberry Pi Pico to a PC with BOOTSEL button (or equivalent button on compatible RP2040 hardware) pressed and a new drive will become available.
2. Copy Modxo-{board variant}.uf2 into the Raspberry Pi Pico Drive.
3. Reconnect Raspberry Pi Pico with BOOTSEL button pressed, so the previous drive will showup again.
4. Copy your bios UF2 file into the drive

#### Upgrading PrometheOS's Modxo steps

> [!IMPORTANT]
> The following steps are only needed if wanting to upgrade PrometheOS with Modxo updates/fixes...

1. Assuming PrometheOS-{board-variant}.uf2 is already flashed.
2. Connect Raspberry Pi Pico to a PC with BOOTSEL button (or equivalent button on compatible RP2040 hardware) pressed and a new drive will become available.
3. Copy Modxo-{board variant}.uf2 into the Raspberry Pi Pico Drive.

### Wiring diagrams

---

#### LPC Header

   ![LPC Header wiring diagram](images/lpc_header_wiring.png)

  > [!NOTE]
  > - D0 is required for versions 1.0 - 1.5 unless it is grounded.
  > - LFrame connection is required by version 1.6.
  > - LPC 3.3V is required for all versions
  > - LPC Rebuild is required for version 1.6
  >
---

#### Official Raspberry Pi Pico

   ![LPC Header wiring diagram](images/official_pinout_pico1.png)

   > [!NOTE]
   > Please add the diode if connecting the Pico to USB. This avoid powering the LPC 5V Pin from the USB cable which could have unintended consequences.
   > LPC 3.3V is required for all versions
---

#### Official Raspberry Pi Pico 2

   ![LPC Header wiring diagram](images/official_pinout_pico2.png)

   > [!NOTE]
   > Please add the diode if connecting the Pico to USB. This avoid powering the LPC 5V Pin from the USB cable which could have unintended consequences.
   > LPC 3.3V is required for all versions
---

#### YD-RP2040

   ![LPC Header wiring diagram](images/YD_RP2040_pinout.png)

   > [!NOTE]
   > Dont forget to add solder to jumper R68 if using the onboard RGB Led.
   > LPC 3.3V is required for all versions
---

#### RP2040-Zero/Tiny

   ![LPC Header wiring diagram](images/RP2040_Zero_pinout.png)

   > [!NOTE]
   > Please add the diode if connecting the Pico to USB. This avoid powering the LPC 5V Pin from the USB cable which could have unintended consequences.
   > LPC 3.3V is required for all versions
---

#### XIAO-RP2040

   ![LPC Header wiring diagram](images/XIAO-RP2040_pnout.png)

---

## Firmware Build Instructions

Clone the repository with submodules:

```bash
git clone --recurse-submodules https://github.com/Team-Resurgent/Modxo.git
# or, if already cloned:
git submodule update --init --recursive
```

### Visual Studio Code (Windows/Linux/Mac)

1.- Download and Install [Visual Studio Code](https://code.visualstudio.com/download)

2.- Install extension: "Raspberry Pi Pico"

![Pico Extension](images/extension.png)

3.- Ensure SDK 2.0.0 is selected as below...

![SDK 2.0.0](images/sdk.png)

4.- Go to Raspberry Pi Pico Tab and click "Configure CMake"

5.- Go to Run and Debug Tab and select Build for your board

6.- Click "Start Debugging" (Green arrow)

7.- UF2 File will be generated on Build folder

### Docker

#### Setup

Build your base docker image with

```
docker build -t modxo-builder .
```

#### Firmware Build

Compose services use profiles, so pass `--profile` (or the matching profile env) when running:

```
docker compose --profile builder run --rm builder
```

Output will be `out/modxo_[pinout].uf2`

There are also some extra parameters that can be passed to the build script:

- MODXO_PINOUT=`official_pico` | `official_pico2` | `yd_rp2040` | `rp2040_zero_tiny` | `xiao_rp2040` | `r3mux` | `weact_rp2350b` - Default is `official_pico`.

- CLEAN=`y`: triggers a clean build. Default is disabled.

- BUILD_TYPE=`Release` | `Debug` - Default is `Debug`.

*Examples:*

```
MODXO_PINOUT=rp2040_zero_tiny BUILD_TYPE=Release docker compose --profile builder run --rm builder
```

```
CLEAN=y MODXO_PINOUT=yd_rp2040 docker compose --profile builder run --rm builder
```

#### Packing Bios locally

Place your bios file named `bios.bin` in this directory or place any bios files (regardless of their name) in the bios directory

```
docker compose --profile bios2uf2 run --rm bios2uf2
```

---

## Out-of-band debug / control (SMBus + dual CDC)

Modxo exposes a second USB CDC interface as an always-available control port.
Even if the Xbox CPU is hung, a Linux host can still probe SMBus, watch LPC
heartbeat age, and ask the PIC/SMC to reset, power-cycle, or power-off.

This does **not** drive `LRESET#` and does **not** use the Pico 1200-baud
BOOTSEL trick for Xbox power control. Power commands go to the Xbox PIC over
SMBus (same register values PrometheOS/Cerbios use via `HalWriteSMBusValue`).

### Wiring (Modxo V3 carrier + RP2040-Zero)

The OOB port needs the Xbox SMBus brought to two RP2040 pins. A stock
modzvilleusa V3 carrier does **not** do this for you: LPC header pins 13/14
are routed only to the carrier's "XB I2C" JST-SH connector (pins 2/3), not
to the RP2040. You have to add two wires.

| Xbox LPC header | Signal    | XB I2C connector | RP2040 GPIO | RP2040-Zero pad (USB-C at top) |
|-----------------|-----------|------------------|-------------|--------------------------------|
| Pin 14          | SMBus SDA | pin 2            | GP12        | bottom edge, 2nd from left     |
| Pin 13          | SMBus SCL | pin 3            | GP13        | bottom edge, leftmost          |
| GND             | Ground    | –                | GND         | already shared via the header  |

Steps:

1. Run a short insulated wire from header pin 14 (or XB I2C pin 2) to the
   GP12 pad, and from header pin 13 (or XB I2C pin 3) to the GP13 pad.
2. **Before** fitting the board, check with a meter (Xbox unpowered):
   - pin 14 ↔ GND and pin 13 ↔ GND: open (no beep);
   - pin 14 ↔ pin 13: open;
   - pin 14 ↔ GP12 and pin 13 ↔ GP13: continuity.
   A short on SDA or SCL can keep the Xbox from booting at all.
3. Flash the firmware and confirm two CDC ports enumerate (see checklist below).

Notes:

- Do **not** enable pull-ups on the RP2040; the Xbox SMBus already has
  pull-ups to 3.3V.
- If the console still won't boot, rule out the console side too: check
  that every LPC header pin is seated at the same height and that nearby
  surface-mount parts are intact.
- Firmware uses a **bit-banged open-drain multi-master** (not the HW I2C
  block): checks bus idle before START, detects arbitration loss / bus
  errors, retries with backoff, and always releases the lines.
- GP12/GP13 are the Zero's expansion I2C pins; the expansion HW I2C driver
  refuses to claim them while OOB owns them (LCD on GP14/15 is unaffected).
- Other boards: pins follow each board's `EXPANSION_PORT_I2C_*` defaults,
  overridable via `XBOX_SMBUS_SDA` / `XBOX_SMBUS_SCL` in the board cmake.

### USB interfaces

| Interface | Role                         | udev symlink   |
|-----------|------------------------------|----------------|
| CDC0 (IF 0) | SuperIO / COM1 bridge        | `/dev/modxo`     |
| CDC1 (IF 2) | OOB control port             | `/dev/modxo-ctl` |

Sample udev rules: [`udev/99-modxo.rules`](udev/99-modxo.rules) (`GROUP=uucp`, `MODE=0660`, `ENV{ID_MM_DEVICE_IGNORE}=1`).

### SuperIO COM1 (virtual 16550 on CDC0)

COM1 TX is non-blocking toward the Xbox guest. While the USB CDC0 TX FIFO
has room, LSR still shows real backpressure (THRE/TEMT follow
`tud_cdc_write_available()`), so a slow host drain loses nothing. If the
FIFO stays full for longer than a **20 ms** grace period, LSR reports
THRE|TEMT anyway and further guest writes are dropped and counted. Holding
DTR with no reader therefore no longer hangs the console; log bytes are
dropped instead. `status` reports `com1_dropped` / `com1_drop_mode`; `com1`
/ `com1 clear` show or reset the counters.

When a drop episode ends and at least one guest byte was lost, Modxo inserts
one ASCII gap marker into the CDC0 stream **before** the next guest byte:

```
\r\n[modxo: dropped N bytes]\r\n
```

`N` is that episode’s count only (a re-stall before the marker fits keeps
counting into the same episode so one later marker covers the combined
total). If there is not enough TX room for the whole marker, the guest sees
THRE clear until it fits; the marker is never split across writes. Episodes
that drop 0 bytes emit nothing. A deferred RAM spill buffer for dropped
payload was considered and is **not** implemented yet.

### Control protocol (line-based text on CDC1)

```
help
status
heartbeat
hb-stale <ms>              # 0 disables unsolicited HB-STALE
post                       # dump port 0x80 POST capture
post clear                 # reset first + recent buffers
com1                       # COM1 drop counters + LCR/IER/FCR/DLL/DLM
com1 clear                 # reset COM1 dropped-byte counter
lpc status|log|watch|arm|freeze|clear|count
lpc tap start|stop|status|filter|dump
smbus scan
smbus read <addr7> <reg>
smbus write <addr7> <reg> <val>
reset CONFIRM              # PIC 0x10 reg 0x02 = 0x01
cycle CONFIRM              # PIC 0x10 reg 0x02 = 0x40
off CONFIRM                # PIC 0x10 reg 0x02 = 0x80
```

Destructive commands require an explicit `CONFIRM` or `--confirm` token so a
stray line cannot reboot the box.

### SMBus PIC recipes (fan speed)

The firmware has no `fan` verb; fan speed is set with raw `smbus write`
commands to the PIC at 7-bit address `0x10`. The PIC fan speed register
`0x06` takes `0..50` (`0x00..0x32`), i.e. the desired percentage divided
by 2, and register `0x05` selects manual (`0x01`) or automatic (`0x00`)
fan control.

```
smbus write 0x10 0x06 0x19   # 50% -> 25 (0x19); scale 0..100% to 0..50
smbus write 0x10 0x05 0x01   # enable manual fan override
smbus write 0x10 0x05 0x00   # return fan control to automatic
```

### LPC bus analyzer (`lpc` / `lpc tap`)

**Phase 1: software LPC I/O analyzer.** Modxo's LPC I/O handler records
every LPC I/O read and write (post-dispatch) into an 8 KB ring buffer
(1024 entries of 8 bytes). It starts in `armed_hb_stale` mode.

```
lpc                              # same as lpc status
lpc status                       # state, freeze reason, ring use, counters, watches
lpc count                        # reads / writes / ring entries / dropped + watch hits
lpc log [count] [offset]         # ring entries oldest->newest; default last 32, max 48 per page
lpc watch                        # same as lpc watch list (= lpc status)
lpc watch <port> [mask] [r|w|rw] [log|trigger|ignore]
lpc watch del <0..7>
lpc watch clear
lpc arm [hb-stale|free|idle|trigger [post_n]]
lpc freeze                       # freeze the ring now
lpc clear                        # clear ring + counters; frozen/triggered -> running
```

- Up to 8 watch slots. `mask` defaults to `0xFFFF`, direction to `rw`,
  mode to `log`. `log` counts hits and marks matching entries with `*`;
  `ignore` keeps matching cycles out of the ring (they are still counted
  in reads/writes); `trigger` starts the post-trigger countdown when the
  analyzer was armed with `lpc arm trigger`.
- `lpc arm trigger [post_n]` keeps recording for `post_n` entries after a
  trigger watch hits, then freezes (default `post_n` 128; `0` freezes on
  the hit).
- `lpc arm hb-stale` (the default) freezes the ring when the heartbeat
  goes stale, so the I/O history leading up to a hang is kept. This only
  happens when `hb-stale <ms>` is non-zero, the guest has written the
  heartbeat port, and the control port (CDC1) is open. `lpc arm free` records continuously without auto-freeze;
  `lpc arm idle` stops recording. `lpc arm` also clears the ring.
- Each `lpc log` line is `index +rel_us R|W port data C|- *|-`, where
  `C` means Modxo claimed the cycle and `*` marks a watch hit.

**Phase 2: passive PIO1 full-cycle LPC tap.** A passive, input-only PIO1
program captures full LPC cycles (I/O and memory, including address and
the post-address TAR/SYNC/data nibbles) without driving the bus. It does
not rely on `LFRAME#` or the START field: Xbox v1.0–1.5 do not drive
`LFRAME#` at the LPC header and idle LAD at `0101`, so the scan anchors on
the CT/DR field instead.

```
lpc tap                            # same as lpc tap status
lpc tap start [all|mem|io] [ring|stream]
lpc tap stop
lpc tap status
lpc tap filter <addr> [mask] | clear   # keep records with (addr & mask) == (filter & mask); mask defaults to 0xFFFFFFFF
lpc tap dump [count] [offset]      # SRAM capture, oldest->newest; default last 32, max 48 per page
```

- `ring` (default) stores records in a 16 KB ping-pong DMA ring in SRAM
  (2 x 8 KB) that `lpc tap dump` reads after `lpc tap stop`. A ring
  capture is also stopped and frozen when HB-STALE fires.
- `stream` sends records live over CDC1 as binary frames (magic `AA 55`,
  sequence, drop count, up to 32 records, CRC-16/CCITT-FALSE). Send `q`
  or Ctrl-C on the control port to stop streaming. Streaming also stops
  if the host closes CDC1.
- Starting the tap temporarily suspends `ws2812` (the LED) so the tap
  fits on `pio1` alongside `serirq`; `lpc tap status` shows `led_off`.
  Stopping the tap restores the LED. pio0 emulation and SERIRQ are not
  affected.
- Ring captures and dumps were observed to survive soft resets and cold
  power cycles of the console (Xbox v1.0).
- Known limitation: during the boot-time BIOS shadow fetch storm, cycles
  run back-to-back with no idle gap and the scan mostly commits
  mid-cycle, so those MEM fetch records are not reliable yet.

**Host decoder.** [`tools/lpc_decode.py`](tools/lpc_decode.py) decodes
both phases on the host, adding Xbox LPC port names and stateful
SuperIO/RTC/UART decoding, and can collapse sequential flash fetches into
basic blocks:

```bash
python3 tools/lpc_decode.py io --all              # Phase 1 ring (or --file saved-lpc-log.txt)
python3 tools/lpc_decode.py tap-dump --all --blocks
python3 tools/lpc_decode.py tap-stream --cyc mem --seconds 5 --blocks
```

Use `-d/--device` to pick the OOB tty (default `/dev/modxo-ctl`).

### LPC heartbeat

Guest (or a BIOS/app) may write a counter to I/O port **`0xDEA0`**
(`LPC_HEARTBEAT_PORT`). `status` / `heartbeat` report the last value, ms since
that write, and ms since any LPC cycle was seen (hang detection without guest
cooperation). If `hb-stale` is non-zero, the control port emits an unsolicited
`HB-STALE` line when the heartbeat is older than that timeout.

### POST capture (port 0x80)

Step-0 probe: every LPC I/O **write** to port **`0x80`** is recorded in the
PIO IRQ (store byte + `time_us_32()` + count only — no USB/`printf`). The
firmware keeps:

- the **first 64** codes since Modxo boot (fixed buffer; stops when full)
- a **ring of the last 64** codes

`post` prints `count`, `last`, age, then both buffers with relative timestamps
(microseconds from the first sample in that list), ending with `OK`.
`post clear` resets both buffers and the counters. `status` appends
`post_count` / `post_last`, then `com1_dropped` / `com1_drop_mode`, after
the existing fields.

Reads of port 0x80 are left unchanged (same as an unclaimed I/O read). RAM
state does not survive an Xbox power cycle when USB DTR is not held on CDC0,
because Modxo reboots with the console — boot-time codes are still captured
while Modxo is up serving the BIOS.

How to use: open `/dev/modxo-ctl`, power on / boot the Xbox, then run `post`.
If `count` stays 0, POST writes are not reaching the Modxo LPC path.

### Safety caveats

- Shared bus with the MCPX: keep transactions short; the firmware never holds SCL/SDA indefinitely.
- SMBus power commands only work while the Xbox standby / SMBus rail is powered. You **cannot power ON a fully-off box** via SMBus from Modxo.
- Do not confuse Pico BOOTSEL / picotool reset with Xbox reset.
- Soft `reset` while Modxo is USB-powered can leave a weird boot state; prefer power-cycling the Xbox (or unplug USB) if that happens. LPC quiet-around-reset was tried and reverted — it broke PrometheOS boot.
- No Microsoft/retail Xbox BIOS binaries are bundled with this firmware.

### Host protocol unit test

```bash
cmake -S host -B build-host && cmake --build build-host && ctest --test-dir build-host --output-on-failure
```

### Hardware test checklist (not run in CI)

1. Flash `modxo_rp2040_zero_tiny.uf2` (or your board variant); confirm two CDC ports appear.
2. Install udev rules; check `/dev/modxo` and `/dev/modxo-ctl`.
3. `picocom /dev/modxo-ctl` → `help` → expect command list.
4. `smbus scan` → expect **0x10** (PIC). Often also **0x45** (video encoder) and/or **0x4C** / **0x54** (temp / other). Exact set varies by revision.
5. `smbus read 0x10 0x01` → PIC version (do this **before** any reset/cycle/off).
6. `status` → PIC version / temps if reachable; heartbeat + LPC age fields present; `post_count` / `post_last` / `com1_dropped` at the end.
7. With Xbox running, confirm `lpc_age_ms` stays small; freeze the box (or pull LPC activity) and watch age grow / optional `HB-STALE`.
8. Boot (or warm-reset) the Xbox, then `post` → expect `count` > 0 and first/recent code lists if the BIOS writes port 0x80 over LPC. `post clear` then `post` → empty buffers.
9. Only after scan+version look sane: `reset CONFIRM` (or `cycle` / `off`) and verify Xbox reacts. `reset` without `CONFIRM` must be rejected.
10. Confirm COM1 (`/dev/modxo`) SuperIO bridge still works independently of the control port.

**Hardware-validated** on an Xbox v1.0 only, with a Modxo V3 carrier + RP2040-Zero and PrometheOS layered: `smbus scan`, PIC temperature reads, `reset CONFIRM`, `cycle CONFIRM` and `off CONFIRM` work (re-checked on the current OOB firmware build). Not yet validated: other Xbox revisions (v1.1–v1.6), and arbitration under heavy MCPX traffic.

## Known bugs

- Windbg get stuck sometimes when connected to Modxo SuperIO's serial port

## Notes

> [!IMPORTANT]
> Currently, Modxo uses the ID 0xAF. Any derivative hardware with significant changes should ideally use a different ID. This is so that software like PrometheOS can target features appropriately.

## Attribution Requirement

     a) **Attribution:**  
       If you distribute or modify this work, you must provide proper 
       attribution to the original authors. This includes:
       - Mentioning the original project name: `Modxo`.
       - Listing the original authors: `Shalx / Team Resurgent`.
       - Including a link to the original project repository: 
           `https://github.com/Team-Resurgent/Modxo`.
       - Clearly stating any modifications made.

    b) **Logo and Branding:**  
       Any derivative work or distribution must include the logos provided by
       the original authors in accordance with the branding guidelines. The 
       logos must be displayed prominently in any interface or documentation 
       where the original project is referenced or attributed.

    c) **Branding Guidelines:**  
       You can find the logos and detailed branding guidelines in the 
       `BRANDING.md` file provided with this project. The logos must not be 
       altered in any way that would distort or misrepresent the original 
       branding.
