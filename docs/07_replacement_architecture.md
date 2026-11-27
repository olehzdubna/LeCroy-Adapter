# 07 — Replacement CPU board: architecture

Status: **proposal, 2026-10-11**. Based on reports 01–06; nothing verified on hardware yet.
Items marked **[verify]** must be confirmed by measurement or datasheet before PCB layout.

> **Update 2026-10-23:** the host link is now **SPI to a queued-command bus engine**
> ([10_spi_bus_engine.md](10_spi_bus_engine.md)). It replaces the GPMC link of §5.1, §5.2, §5.4
> and §6.1, and makes the STM32 (§7) optional: front-panel link → bus engine, RTC/CK32K → RTC chip.
> The backplane side (§4, §5.3, §5.5, §5.6), the J2 front-panel facts (§7.1) and §8–§10 still apply.
> The first target is a 100 × 100 mm board for the BBB (doc 10 §7).

## 1. Goals and scope

Replace the obsolete 9601-11 PowerPC CPU board **and** the CRT of the LC584 with:
- a BeagleBone Black (AM3358, Linux) as main processor, UI host and acquisition controller,
- a small 3.3 V CPLD/FPGA ("bus engine") between the BBB and the 5 V acquisition-board backplane,
- an STM32 microcontroller for the front panel and housekeeping,
- an HDMI (or eDP via HDMI→eDP converter) flat panel replacing the CRT.

The acquisition board (9614/9615/9616 family), front panel, power supply and probes stay unchanged.
New software is a clean re-implementation that uses reports 01–05 as the hardware specification.

## 2. Block diagram

```
                       +-------------------- replacement CPU board --------------------+
 HDMI/eDP panel <--HDMI--| BBB (AM3358, Linux)                                           |
 Ethernet, USB  <------->|  GPMC 16-bit AD-mux ---+                                      |
                         |  GPIO IRQ <-----------+|                                      |
                         |  UART1 <-------------+||                                      |
                         +----------------------|||--------------------------------------+
                                                ||v
                         +-----------------+   ||   +--------------------------+
                         | STM32           |<--+|   | Bus engine CPLD/FPGA     |
 Front panel J2 <-5V---->| FP link, CK4M,  |    +-->| 68k-style master, serial |<==translators==> J6500 (acq board)
 (68HC05, keys)          | supervisor, RTC |        | I/F, timeout, clocks     |   6x LVC16T245    rows A/B/C, 5 V
                         +-----------------+        +--------------------------+
 Power: +5 V (and +/-15 V, unused) come FROM the acquisition board via J6500 rows 1-5.
```

## 3. Partitioning

| Function | Owner | Notes |
|---|---|---|
| UI, display, waveform math, measurements, remote control (SCPI/TCP), storage (USB stick replaces floppy) | BBB | Linux user space |
| Acquisition driver: register programming, arm/stop, readout, calibration | BBB | user space via `spidev` command batches + IRQ via gpio-cdev (doc 10; was: `mmap` of GPMC window) |
| 68k-style async bus cycles, `_DSACK` wait, bus-error timeout, page register, PP1/PP2 | Bus engine | replaces MC68150 + GALs GRANDS/BUDGET/RETINE/ASSISE |
| Bit-serial interface (`_SCKA`, SDWA, SDRA, `_STRA`, `_SCBA`) | Bus engine | replaces GALs SEVERE/SAVEUR; one bit per bus access, as the original |
| BCK/`_BCK`/HBCKC 16 MHz, CK32K 32.768 kHz, acq-board `_RESET` | Bus engine (+ STM32 LSCO for CK32K) | |
| Front-panel 68HC05 link, CK4M, panel reset/boot, LED | STM32 | events to BBB over UART |
| RTC + serial-number storage (was 68HC68T1 RAM), BBB watchdog, power/overheat supervision | STM32 | |
| GPIB/RS-232 (F9301-4), internal printer, floppy | dropped in v1 | Ethernet/USB replace them; GPIB could return later on the bus engine (8-bit small-peripheral bus) |

## 4. Backplane interface (J6500, rows A/B/C, 5 V TTL)

Pinout: [06_hardware_interface.md](06_hardware_interface.md) §1. Direction from the CPU side.

| Group | Signals | Dir | Translator group |
|---|---|---|---|
| Data | BD0..BD15 | bidir | T1 (16), DIR = read, OE during data phase |
| Address low | BA0..BA15 | out | T2 |
| Address high | BA16..BA31 | out | T3 (BA26..31 only take a few patterns; keep all for safety) |
| Strobes/control | `_BAS`, `_BDS`, `_BUD`, `_BLD`, BR_W, `_RESET`, PP1, PP2, `_BWT1..4`, BCK, `_BCK`, HBCKC, CK32K, `_FIN` (9374: CPU-side byte-lane/sizer output — doc 09) | out | T4 (16) |
| Serial out | `_SCKA`, SDWA, `_STRA`, `_SCBA` | out | T5 (part) |
| Inputs | `_DSACK0`, `_DSACK1`, SDRA (C9, confirmed by 9374), `_ITMB`, `_INT4`, `_FAST` (9374: `_ITST` interrupt input), LINE (into CPU), `_TA`/`_DBB` (A18/A17; 9374: bus arbitration) [verify use] | in | T6 (16, DIR fixed B→A) |

- Translators: **SN74LVC16T245** (dual supply, VCCA = 3.3 V, VCCB = 5 V). Their outputs give full 5 V
  CMOS levels, which matters because some acq-board inputs are HC (e.g. 74HC4351 on BA8..10) and
  need V_IH ≈ 3.5 V. Keep OE low for outputs only after the bus engine is configured (pull-ups on OE)
  so the backplane is not driven during BBB boot.
- Series resistors 22–33 Ω on all outputs (the original used 22 Ω arrays on serial lines).
- `_CPU` (C32) is grounded on the acq side = CPU-present detect; leave it as is.
- **[verify]** with a meter and the original board: direction of `_FAST`, `_FIN`, LINE, `_TA`, `_DBB`, PP1/PP2.
  Doc 09 (9374 predecessor) indicates: `_FIN` = CPU output, `_FAST` = interrupt input, LINE = input,
  C21 was `_CCPU` (sole enable of the main-board parallel decoder) → likely ancestor of PP1.

## 5. Bus engine (CPLD/FPGA)

**Proposed part:** Lattice MachXO2-2000HC-TQFP144 (114 I/O, on-chip flash/oscillator, single 3.3 V).
I/O budget: ~82 backplane + ~25 GPMC + IRQ/reset/clock ≈ 110. Alternative: XC95144XL-TQ144
(5 V-tolerant inputs, 117 I/O, older). An external 64 MHz oscillator drives the state machines.

### 5.1 BBB GPMC side (superseded by the SPI link, doc 10 §3)
- GPMC CS0, **16-bit address/data multiplexed, asynchronous**, ADV/ALE, OE, WE, BE0/BE1, WAIT0
  (active while the backplane cycle is in progress). Window = 128 KB (A16..A1 on AD15..0).
- GPMC timings: start with very relaxed values (CS on 0, ADV off 20 ns, OE/WE on 40 ns, cycle
  driven by WAIT). WAIT monitoring on read and write. **[verify]** in TRM (SPRUH73) whether
  GPMC_TIMEOUT_CONTROL can be used as an extra safety net (max 511 L3 clocks ≈ 5 µs).

### 5.2 Window and register map (as seen by the BBB; superseded by doc 10 §3.3/§3.5)

| GPMC offset | Content |
|---|---|
| 0x0_0000–0x0_FFFF | **Backplane page**: BA15..0 = offset, BA31..16 = PAGE register |
| 0x1_0000 | PAGE (16 bit) — e.g. 0x2342 (MST429), 0x2349 (MTC428), 0x3440/0x3441 (serial), 0x2800+ (buffer memory) |
| 0x1_0002 | CTRL: bit0 backplane enable (translator OE), bit1 acq `_RESET`, bit2 auto-increment page on wrap (block reads), bit3 IRQ enable, bits 8..9 PP mode (auto/forced) |
| 0x1_0004 | STATUS: bit0 BERR (sticky, write 1 to clear), bit1 last `_DSACK` port size (8/16), bits 4..6 raw `_ITMB`/`_INT4`/`_FIN`, bit7 SDRA |
| 0x1_0006 | IRQ pending/mask (`_ITMB`, `_INT4`, `_FIN`), single IRQ line to a BBB GPIO |
| 0x1_0008 | Timeout (BCK cycles, default 160 ≈ 10 µs) |
| 0x1_000A | Serial timing: min `_SCKA` high/low, `_STRA` width (in 64 MHz ticks) |
| 0x1_000E | Version/ID |

PP1/PP2 are generated from PAGE (auto mode), reproducing GRANDS-B. They are the two parallel-window
selects into MTC428-1: the register window 0x23xx and the buffer-memory window 0x28xx–0x29xx. Serial
0x34xx cycles do not assert either (docs/06 §3.1). Which PP belongs to which window, and the active level,
are unknown → **[verify]** by GAL read-out, logic analyser, or the signature test in docs/06 §3.1. Forced
mode lets software experiment.

### 5.3 Bus cycle state machine (68030-style, replaces BUDGET/RETINE/MC68150)
1. GPMC ADV latches the offset; PAGE supplies BA31..16; BA0/`_BUD`/`_BLD` from BE0/BE1 (see 5.4).
2. Drive address, BR_W, PP1/PP2; after ≥1 BCK assert `_BAS`, then `_BDS` (write: data valid first).
3. Wait for `_DSACK1`/`_DSACK0` (16-bit / 8-bit port), synchronised to BCK; latch read data.
4. Negate strobes, release WAIT; honour minimum recovery time.
5. If no `_DSACK` within TIMEOUT: negate strobes, return 0xFFFF, set BERR, release WAIT.
   The firmware's bus-probe service (`0x180`, used to detect fitted chips) becomes
   `probe(addr) = clear BERR; read; return !BERR`.

`_BWT1..4` are the CPU-side wait-state counter outputs (GAL RETINE). **Do not hold them inactive:**
on the 9374 the main board derives its `_DSACK` from `_BWT1` (doc 09), and the 9374 serial GAL also
times its pulses from `_BWT1`. The bus engine must reproduce the counter: during each cycle assert
`_BWT1..4` after the corresponding number of BCK wait states (exact encoding **[verify]** by capture).

### 5.4 Byte lanes and sizing (GPMC only; the SPI protocol carries 68k byte order, doc 10 §3.1)
68k convention: even byte on D15..8. GPMC (little-endian) puts the even byte on AD7..0. The bus engine
**swaps lanes** so that a BBB byte address equals the acq-board byte address. Consequences:
- 8-bit registers: use byte accesses (the original's 8-bit devices answer `_DSACK0` on D15..8;
  serial read bit = D7 of that byte = BD15).
- 16-bit buffer-memory words arrive byte-swapped relative to a 68k word: the ADC code (high byte
  in 68k terms) is the even byte. Handle in software.
- No dynamic bus sizing in v1: a 16-bit access to an 8-bit port is flagged in STATUS.

### 5.5 Serial interface (replaces SEVERE/SAVEUR)
Firmware protocol (doc 01 §3) + 9374 CPU-board GALs SOLDAT/SERAIL (doc 09): all accesses go to
`device_base + {0x000, 0x100, 0x200}`; BA12..16 (and BA10/11 for the DAC group) select the device on
the acq board **during every access**.
- **every write** in the serial window latches D15 (byte D7) onto SDWA (SDWD for CPU-board devices);
  **every read** returns SDRA (SDRD) on D15 — independent of BA8/BA9.
- BA8 set (`+0x100`): additionally one `_SCKA` pulse (`_SCKD` for CPU-board devices). Receivers shift
  on the **rising (trailing) edge** of `_SCKA`; `_SCKA` goes to every shift register.
- BA9 set (`+0x200`): `_STRA` pulse → acq-board decoders strobe/latch the selected device.
- `+0x000`: data latch only (exchange mode, clockless sample).
- 0x3440F000: deselect; also pulses `_SCBA`, which resets the latch that `_TRPRG` (0x34417000) sets to
  hold the watchdog-ADC chip select.
- On the 9374 the pulses are combinational on the address strobe and `_BWT1`, i.e. a fixed number
  of 16 MHz clocks; the cycle is acknowledged by the CPU board itself (`_DSACK0`), not by the acq
  board → the bus engine acknowledges serial-window accesses internally.
Exact GAL timing (pulse widths, whether `_SCKA`/`_STRA` follow `_BAS`) → capture on the original
board (Phase 0). Start conservative: ≥0.5 µs per bit. An optional frame-shifter (write N bits in one
command) can be added later; it is not needed for performance.

### 5.6 Clocks and reset
- BCK/`_BCK`/HBCKC: 16 MHz from the 64 MHz clock (phase relation as close as practical to the
  original 88916 outputs **[verify]**).
- CK32K: 32.768 kHz — on the 9374 the RTC's software-enabled clock output (doc 09); on the acq board
  an MTC428 input (likely buffer-DRAM refresh). Source: STM32 LSE via LSCO pin, or a dedicated
  32.768 kHz oscillator. Must run before buffer memory is used.
- `_RESET` to the acq board: held active until the BBB enables the backplane (CTRL bit1).

## 6. BeagleBone Black

### 6.1 Pin allocation (**[verify]** against BBB SRM and the AM335x pin-mux before layout)

Superseded: with the SPI link the BBB uses only SPI0 (P9_17/18/21/22), IRQ P9_15, reset P9_23,
optional JTAG GPIOs and I2C2 (doc 10 §6), and the eMMC can stay enabled. The GPMC allocation below
is kept for reference.

| Function | BBB pins |
|---|---|
| GPMC AD0..AD15 | P8_25, P8_24, P8_5, P8_6, P8_23, P8_22, P8_3, P8_4, P8_19, P8_13, P8_14, P8_17, P8_12, P8_11, P8_16, P8_15 |
| GPMC CSn0, ADVn_ALE, OEn_REn, WEn, BE0n_CLE | P8_26, P8_7, P8_8, P8_10, P8_9 |
| GPMC BE1n, WAIT0 | P9_12, P9_11 |
| GPMC CLK (optional, unused in async mode) | P8_18 |
| Bus-engine IRQ → BBB GPIO | P9_15 (GPIO1_16) |
| Bus-engine reset / JTAG-enable | P9_23, P9_27 |
| UART1 to STM32 (TX/RX) | P9_24 / P9_26 |
| STM32 NRST / BOOT0 (BBB can flash STM32 via its UART bootloader) | P9_30, P9_42 |
| HDMI (on-board, uses LCD pins P8_27..46 and McASP P9_25/28/29/31) | reserved |
| I2C2 (cape EEPROM) | P9_19/P9_20 reserved |

- **eMMC must be disabled** (GPMC AD0..7, CSn1/CSn2 are wired to it): boot from µSD, disable the
  eMMC in the device tree (`disable_uboot_overlay_emmc=1`), keep HDMI video enabled, HDMI audio off.
- All BBB pins are 3.3 V only — never connect them to the 5 V backplane directly.

### 6.2 Software stack
> Superseded 2026-11-13: the firmware runs on RTEMS 7, not Linux. See [17_rtems_software_plan.md](17_rtems_software_plan.md).
```
UI (Qt Quick on EGLFS / or LVGL on fbdev)  ── remote: SCPI over TCP, web UI later
Waveform engine (processing, math, measurements)
Acquisition manager  (FSM: STOP/AUTO/NORMAL/SINGLE, modes, calibration manager)
Chip drivers         (MCG426, MTB411A, MST429A, MTC428, MNX427, MAM, FE 40-bit frame,
                      MP7610 DACs, HTR420, PCD8584 + EEPROM)  ← spec: reports 03–05
Register library     (named registers with cached "last loaded" value, like the original 0xF8404 classes)
Bus HAL  libbus:     rd8/rd16/wr8/wr16, probe, block_read16, ser_shift(base, mode, flags, buf, nbits)
Kernel               spidev + gpio-cdev (doc 10; was UIO mmap of GPMC CS0) — no custom driver
```
- `ser_shift` keeps the original semantics (flags 0x39/0x3A etc., doc 01 §3) so driver code can be
  ported 1:1 from the decompiled functions.
- Run acquisition in one process/thread owning the bus (the original used a software lock).
- Optional PREEMPT_RT kernel; nothing in the analysis needs hard real time (acquisition done is
  polled/IRQ, front panel is on the STM32).

## 7. STM32 (optional since doc 10 §7.2)

**Proposed part:** STM32G474 (or G431): 5 V-tolerant FT pins, LSE + LSCO output, MCO for 4 MHz,
UART bootloader. Prototype: Nucleo-G474RE.

### 7.1 Front-panel link (connector J2, 2x10, from the CPU board drawing)

| J2 pin | Signal | Dir (CPU side) | Function |
|---|---|---|---|
| 1, 20 | VCC | — | +5 V to the panel |
| 2 | `_FPCP` | in | handshake from the panel (was read as 0x34700000 bit7) |
| 3 | `_CPFP` | out | handshake to the panel (0x34700000 = 0x80 / 0) |
| 5 | `_FPRT` | out | panel reset |
| 6 | `_RESET` | out | system reset |
| 7 | `_BOOT` | in/out [verify] | panel boot/mode |
| 9 | CK4M | out | **4 MHz clock for the 68HC05** |
| 10 | `_SCKD` | out | serial clock |
| 12 | SDRD | in | serial data from the panel |
| 13 | SDWD | out | serial data to the panel |
| 15 | `_SFPR` | out | panel select |
| 16 | `_SLED` | out | LED select (LED = bit7 written via 0x3440D000) |
| 18, 19 | pulled up to VCC (10 k) | — | option/ID |
| 4, 8, 11, 14, 17 | GND | — | |

Protocol (doc 02 §4.2): byte handshake (wait `_FPCP`=0, set `_CPFP`, shift 8 bits, wait `_FPCP`=1,
clear `_CPFP`); init `81 5A 0D`, restart `81 53 06`; poll every 30 ms; heartbeat `5F 0C` required
(0x0C = expected FP version); keys `1s bbbbbb`, encoders `01 0rrrrr dd`; restart after ~5 s silence.
Physical layer (doc 09): the panel uses the 68HC05 SPI port, likely **SPI mode 3, ≤ 2 MHz** → the STM32
can use a hardware SPI master plus GPIO handshake. The 9374 front-panel connector J4 is identical to
the LC584 J2.
Levels: 68HC05 inputs are CMOS → use FT pins in open-drain with 4.7 k pull-ups to 5 V, or a 74HCT
buffer; check the S9615-21 buffer board first **[verify]**.

### 7.2 Housekeeping
- RTC (LSE + backup battery) and storage of serial number / ScopeID data (was RTC RAM).
- CK32K source for the backplane (LSCO), if not generated in the bus engine.
- Watchdog of the BBB (heartbeat over UART; reset BBB via its reset pin), power/overheat monitoring
  (acq-board `_PPOFF`/overheat status is read over the bus by the BBB; STM32 only acts if the BBB is dead).

### 7.3 BBB ↔ STM32 protocol (UART 1 Mbaud, framed)
`[0xA5][len][type][payload][crc8]`. Types: `KEY(code, press)`, `ENC(id, delta)`, `LED(state)`,
`FP_STATUS(version, alive)`, `RTC_GET/SET`, `NV_READ/WRITE(addr, data)`, `HEARTBEAT`, `LOG`.

## 8. Power
- +5 V from J6500 (PS9611 +5 V rail, 15 A nominal): BBB (~0.5–1 A with HDMI), bus engine and
  translators, STM32 (3.3 V LDO). ±15 V present on the connector but not needed.
- The original board power-up sequence is not documented; the PS9611 appears to need no control
  from the CPU board **[verify]** (power button path, `_PPOFF`).

## 9. Display (CRT replacement)
- BBB HDMI (TDA19988 framer driven by the LCDC): up to ~1280×1024@60, 1080p only at 24/30 Hz.
- eDP panels: HDMI→eDP converter board. Mechanically: panel behind the CRT bezel opening.
- The CRT's driver board and its supply connection are removed; check whether the CRT driver was
  powered from PS9611 rails that need a dummy load **[verify]**.

## 10. Risks and mitigations

| Risk | Mitigation |
|---|---|
| PP1/PP2 decode and serial GAL timing unknown | Phase 0 logic-analyzer capture on the original board; forced PP mode and programmable serial timing in the bus engine |
| Acq-board variant differs (9614/9616, rev B) | read EEPROM header + DIP first; drivers select encodings by board type (doc 05) |
| Missing schematic sheets (Timebase 1/6, ADC memory B 1/2) | firmware docs cover MTB411/MAM programming; probe the board |
| Unknown signal directions (`_FAST`, `_FIN`, LINE, `_TA`, `_DBB`) | measure before connecting; translator group T6 is input-only |
| Bus hangs on a missing `_DSACK` | timeout in the bus engine (+ GPMC timeout as a second line of defence) |
| Large porting effort (calibration, modes) | phased plan (08), golden traces from the original firmware run in an emulator (08 §Track B) |
