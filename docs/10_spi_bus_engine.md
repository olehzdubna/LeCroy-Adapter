# 10 — SPI-linked bus engine, host options (BeagleBone Black / BeagleBone AI-64)

> **Update (rev B, doc 11):** the board now uses a RAM-less 5 V-tolerant CPLD. The command queue and
> the §3.3 command set run in the **BBB PRU0** instead of the bus engine, and the PRU also produces the bit-serial
> frames. The CPLD keeps the 68k bus cycles (§5.3 of doc 07) behind a simple register-level SPI link (doc 11 §4).
> §3's semantics stay valid; read "engine" as "PRU + CPLD".

Status: **proposal, 2026-10-23**. This supersedes the GPMC host link of
[07_replacement_architecture.md](07_replacement_architecture.md) §5.1/§5.2/§6.1. The backplane side
(07 §4, §5.3–§5.6) is unchanged. Nothing has been verified on hardware yet. Items marked
**[verify]** must be checked before PCB layout.

## 1. Why change the host link

- The hard part of any replacement CPU board is the **5 V backplane side**: about 80 signals at
  J6500, the async 68k-style cycle, `_DSACK`/timeout and the serial pulse timing. The old BBB
  breadboard ([hw_notes.md](hw_notes.md) §1) showed that hand-wiring all of this point to point
  is the slow, error-prone part. It does not depend on which host is used.
- A GPMC link adds about 25 more parallel wires, a host-specific pin map, device-tree work and,
  on the BBB, the eMMC conflict (07 §6.1).
- A **narrow SPI link** (4 wires + IRQ + reset) to a bus engine that executes **queued commands**
  keeps all timing-critical behaviour in the engine. That is already what 01 §9 asks for: ordered
  write queue, local polling, serial frames in hardware, block reads. The host becomes
  interchangeable: BBB, BeagleBone AI-64, BeagleY-AI, or a PC through an FT2232H/FT4222H for
  bench bring-up.
- Bandwidth is sufficient (§4). The only bulk path is waveform readout, and the original PPC board
  read buffer memory with plain CPU loads at a few MB/s as well (04 §5.1).

## 2. Block diagram

```
 host SBC (3.3 V)                  replacement board (100 x 100 mm, see §7)
+-------------------+   SPI    +---------------------------------------------+
| BBB  SPI0         |--SCLK--->| Bus engine (MachXO2-4000HC)                 |
|  or AI-64 SPI6    |--MOSI--->|  SPI slave -> CMD FIFO -> sequencer         |   6x
|  (same P9 pins)   |<-MISO----|  RESP FIFO <- 68k cycle FSM, serial engine, |<=LVC16T245=> J6500
|                   |--CSn---->|  POLL / WAIT_IRQ / DELAY, local registers   |   (5 V)     rows A/B/C
|  GPIO  <----------|--IRQn----|  IRQ latch (_ITMB, _INT4, _FAST/_ITST, ..)  |
|  GPIO  ---------->|--RSTn--->|  clocks: BCK/_BCK/HBCKC 16 MHz, CK4M        |
|  I2C2  <--------->|          |  CPU-local serial devices (front panel, LED)|<==> J2 front panel
+-------------------+          +---------------------------------------------+
                                RTC + coin cell (I2C) -> 32.768 kHz -> CK32K
```

## 3. Link protocol

### 3.1 Physical layer
- SPI mode 0, host is master, one chip select. Engine is the slave.
- **v0:** SCLK oversampled in the engine's PLL clock domain (e.g. 133 MHz), SCLK ≤ 24 MHz. This is
  simple and robust.
- **v1 (if needed):** shifter clocked by SCLK itself with an async EBR FIFO into the core clock
  domain, SCLK up to 48 MHz (AM335x McSPI master maximum). TDA4VM McSPI reaches 50 MHz.
- `IRQn` (engine → host, active low, push-pull at 3.3 V): asserted while
  `(IRQ_PEND & IRQ_MASK) != 0` or, if enabled, while the response FIFO holds data.
- `RSTn` (host → engine): resets the FIFOs and sequencer. **It never enables the backplane.**
  Translators stay disabled until CTRL.BPEN is written (07 §4).
- Multi-byte fields on the wire are **big-endian**. Bus addresses are 68k byte addresses and
  16-bit data are BD15..0 exactly as the 68030 saw them. The engine performs no lane swap. The
  GPMC endianness problem of 07 §5.4 disappears.

### 3.2 SPI transactions
The first MOSI byte of each CS-low transaction selects the transaction type. The first 4 MISO bytes
of **every** transaction are a status header:

| MISO byte | Content |
|---|---|
| 0 | STATUS: bit0 BERR seen (sticky), bit1 POLL/WAIT timeout seen (sticky), bit2 CMD FIFO overflow (sticky), bit3 sequencer busy, bit4 IRQ pending (masked), bit5 backplane enabled, bit7 always 1 (link check: 0x00/0xFF = no engine) |
| 1–2 | response FIFO level in bytes (snapshot at the end of byte 0) |
| 3 | CMD FIFO free space in units of 16 bytes |

| MOSI byte 0 | Name | Rest of MOSI | Rest of MISO |
|---|---|---|---|
| `0x01` | CMD | command bytes, appended to the CMD FIFO | don't care |
| `0x02` | RESP | don't care | `min(level, len−4)` response bytes, then `0x00` padding. Only bytes actually clocked are popped. |
| `0x03` | LREG_RD | reg8, then dummy bytes | from byte 5: value16 |
| `0x04` | LREG_WR | reg8, value16 | don't care |

The host must not send more command bytes than the free space reported by the last header.
Overflow sets STATUS bit2 and drops the excess. Linux `spidev` defaults to 4096-byte transfers, so
raise `spidev.bufsiz` for block reads.

### 3.3 Queued commands (executed in order by the sequencer)

`off16` = BA15..0 within the current PAGE (BA31..16). Block commands carry into PAGE.
`st` = per-command status byte: bit0 BERR (no `_DSACK` before TIMEOUT), bit1 poll/wait timeout,
bit2 port answered with `_DSACK0` only (8-bit port), bit3 `_DSACK1` (16-bit port).

| Op | Name | Arguments | Response | Notes |
|---|---|---|---|---|
| `0x10` | PAGE | p16 | — | sets BA31..16 |
| `0x11` | WR8 | off16 d8 | — | even address → BD15..8 + `_BUD`, odd → BD7..0 + `_BLD` |
| `0x12` | WR16 | off16 d16 | — | |
| `0x13` | RD8 | off16 | st d8 | `probe(addr)` = RD8 and test st.bit0 (firmware service 0x180) |
| `0x14` | RD16 | off16 | st d16 | |
| `0x15` | RDBLK16 | off16 n24 | n × d16, st | address += 2 per word. Buffer DRAM 0x2800_0000 + ch·8 MB (04 §5) |
| `0x16` | RDBLK8H | off16 n24 | n × d8, st | high byte (BD15..8) of each word only. The ADC code is the high byte (04 §5.3), so this halves the link traffic. **[verify]** that the low byte carries nothing needed (RIS/averaged data). |
| `0x17` | WRBLK16 | off16 n16 d16×n | — | buffer test patterns, MST429 segment reload |
| `0x18` | POLL8 | off16 mask8 val8 tmo16 | st d8 | repeat RD8 until `(d & mask) == val` or tmo µs elapse. Used for MTB ST, MCG ST, PCD8584 S1. |
| `0x19` | POLL16 | off16 mask16 val16 tmo16 | st d16 | MTC428 busy (0x2349_0004 bit 15) |
| `0x20` | SER | off24 flags8 dir8 nbits16 [data] | [data] st | hardware `ser_shift` (01 §3), see §3.4 |
| `0x30` | DELAY | us16 | — | settle times (relays, DACs) |
| `0x31` | WAIT_IRQ | mask8 tmo16 (ms) | st pend8 | block the queue until an IRQ_PEND bit in mask is set |
| `0x32` | LREG_WRQ | reg8 d16 | — | local register write, ordered with the bus traffic (e.g. acq `_RESET`) |
| `0x3F` | SYNC | tag8 | `0xA5` tag | resynchronisation and debugging |

A BERR does not stop the queue. It sets the command's st and the sticky STATUS bit, because the
firmware probes absent chips on purpose. CTRL.ABORT_ON_BERR flushes the remaining queue for
debugging.

`WAIT_IRQ` lets the host queue "arm → wait for `_ITMB` → read trigger record → re-arm" as one
script. This replaces the firmware's fast sequence-mode ISR, which runs register scripts inside the
interrupt (`b8478`/`9d190`, 04 §4.3), without any host interrupt latency.

### 3.4 SER command (hardware `ser_shift`)
- `off24` = address relative to 0x3440_0000 of the device base, e.g. 0x01_B000 = `_TRDAC_AB`,
  0x00_E000 = front panel. BA16..BA10 select the device as in 06 §3.
- `flags` = original `ser_shift` flags: 0x01 strobe before, 0x02 strobe after, 0x04 end (`F000`)
  before, 0x08 end after. Lock bits 0x10/0x20 are ignored, because a queued command is atomic.
- `dir`: 0 read, 1 write, 2 exchange, 3 strobes only. Bit order and partial-byte rules are identical
  to 01 §3: MSB first, the top `nbits mod 8` bits of the last byte on write, right-justified on read.
  Driver code can be ported 1:1 from the decompiled callers.
- Electrical behaviour (07 §5.5 + 09 §5 #1–#4): SDWA follows D7 on every bit, `_SCKA` pulses per
  bit, `_STRA` pulses on strobe, `_SCBA` pulses on the end access. Pulse widths come from
  SER_TIMING. Default ≥ 0.5 µs per bit until the Phase-0 capture (08) gives real numbers.
- Devices that the CPU board itself contained (0x3440_C000 RTC, 0x3440_D000 LED, 0x3440_E000 front
  panel) are routed to the engine's **local** serial port (`_SCKD`/SDWD/SDRD, `_SFPR`/`_SLED`) instead
  of the backplane, as on the original board. The front-panel handshake (0x3470_0000 bit 7
  `_FPCP` / write `_CPFP`) is mapped to a local register pair, so POLL8 on page 0x3470 works
  unchanged. The 68HC05 link (07 §7.1) then needs no extra microcontroller (see §7.3).
- Raw serial-window accesses (WR8/RD8 to page 0x3440/0x3441 with +0x000/+0x100/+0x200 offsets)
  are also decoded, with the 9374 GAL semantics of 07 §5.5. This allows a 1:1 replay of
  emulator traces (08 Track B).

### 3.5 Local registers (LREG)

| Reg | Name | Content |
|---|---|---|
| 0x00 | ID | 0x584x, low nibble = protocol version |
| 0x01 | CTRL | bit0 BPEN (translator OE), bit1 acq `_RESET` released, bit2 IRQ on RESP non-empty, bit3 ABORT_ON_BERR, bits 8..9 PP mode (auto/forced), bits 12..15 clock enables (BCK, CK4M, CK32K pass, front-panel CK) |
| 0x02 | STATUS | as MISO byte 0. Write 1 to clear sticky bits. |
| 0x03 | IRQ_PEND | bit0 `_ITMB`, bit1 `_INT4`, bit2 `_FAST` (`_ITST`), bit3 `_FIN` (if it is an input, 09 §5 #9), bit4 queue done. Latched on the active edge, write 1 to clear. |
| 0x04 | IRQ_MASK | |
| 0x05 | IRQ_RAW | current pin levels + SDRA + `_DSACK0/1` (diagnostics) |
| 0x06 | TIMEOUT | bus-error timeout in BCK cycles (default 160 ≈ 10 µs, 01 §9) |
| 0x07–0x09 | SER_TIMING | `_SCKA` low/high, `_STRA`/`_SCBA` width, setup (core-clock ticks) |
| 0x0A | PP_FORCED | PP1/PP2 values for forced mode (07 §5.2) |
| 0x0B | BWT_CFG | `_BWT1..4` tap positions in BCK cycles (09 §5 #6) **[verify]** by capture |
| 0x0C–0x0D | FIFO levels | CMD / RESP |

## 4. Throughput estimate

Assumptions: 16-bit async read ≈ 0.25–0.5 µs on the backplane (4–8 MB/s, 01 §3.1). Serial bit
≥ 0.5 µs. spidev call overhead ≈ 30–80 µs per ioctl on a BBB **[verify]**.

| Operation | SPI 24 MHz (v0) | SPI 48 MHz (v1) |
|---|---|---|
| Link payload rate | ~2.8 MB/s | ~5.5 MB/s (backplane-limited above ~4–8 MB/s) |
| 10 k points × 4 ch, RDBLK8H (40 KB) | ~15 ms | ~8 ms |
| 50 k points × 4 ch, RDBLK8H (200 KB) | ~75 ms | ~40 ms |
| Full 4 MB/ch buffer, RDBLK16 (16 MB) | ~6 s | ~3–4 s (diagnostics only) |
| Front-panel change: 20 SER frames ≈ 250 bytes | one ioctl + ~1 ms backplane time | same |
| 8-bit serial register write (01 §3.1: 20 bus cycles originally) | 9 command bytes, ~6 µs on the backplane | same |

This is comparable to the original update rates. The CPU no longer handles each serial bit, so
register traffic is faster than on the original PPC board.

## 5. Bus engine resources

- **Part:** Lattice **LCMXO2-4000HC-4TG144C** (114 user I/O, 10 EBR = 92 kbit, 2 PLLs, on-chip
  flash, single 3.3 V). It is pin-compatible with the -2000HC in 07 §5 and the extra EBR holds the
  FIFOs: CMD 2 KB, RESP 4–8 KB.
- **I/O budget:** backplane ~82 + translator DIR/OE ~10 + SPI/IRQ/RST 6 + front-panel local
  port ~9 + clock input + 2 LEDs + spare ≈ 112. This is tight, so the PCB step must decide
  whether BA26..31 are wired individually or as fixed patterns (07 §4).
- **Clocking:** 64 MHz oscillator → PLL 128/133 MHz for the SPI oversampler. Core at 64 MHz,
  BCK = 16 MHz (07 §5.6), CK4M = 4 MHz for the 68HC05.
- **Programming:** JTAG header, plus four host GPIOs to JTAG so the host can update the engine in
  the field (`openFPGALoader` with a libgpiod cable) **[verify]** on BBB and AI-64.

## 6. Host options

Both hosts use the **same physical header pins** for the link. One replacement board serves either
host.

| Link signal | BBB pin (function) | AI-64 pin (function) |
|---|---|---|
| SCLK | P9_22 (SPI0_SCLK) | P9.22 (SPI6_CLK, mode 4, ball AC22) |
| MOSI | P9_18 (SPI0_D1) | P9.18 (SPI6_D1, mode 4, ball AH22) |
| MISO | P9_21 (SPI0_D0) | P9.21 (SPI6_D0, mode 4, ball AJ22) |
| CSn | P9_17 (SPI0_CS0) | P9.17 (SPI6_CS0, mode 4, ball AC21) |
| IRQn | P9_15 (GPIO1_16) | P9.15 (GPIO) |
| RSTn | P9_23 (GPIO1_17) | P9.23 (GPIO) |
| JTAG TCK/TMS/TDI/TDO (optional) | P9_12, P9_14, P9_16, P9_27 (GPIO) | same header pins (GPIO) |
| I2C (RTC, cape EEPROM) | P9_19/P9_20 (I2C2) | P9.19/P9.20 **[verify]** (CAN0 by default on AI-64) |

On the AI-64, P9.17/18/21/22 each have a **second SoC ball** on the same header pin
(AA3, Y2, U28, U29). Those balls must be left as inputs in the pinmux.
**[verify]** all AI-64 entries against the AI-64 schematic and pinmux tool. The table above comes
from docs.beagleboard.org (boards/beaglebone/ai-64/04-expansion). On the BBB, SPI0 does not
conflict with HDMI. SPI1 would, because P9_28/29/31 carry HDMI audio.

### 6.1 BeagleBone Black (chosen for the first board)
- AM3358 1 GHz, 512 MB, HDMI via TDA19988 (1280×1024 max, 07 §9), 5 V ≈ 0.5–1 A.
- With the SPI link, **eMMC can stay enabled** (07 §6.1's restriction applied to GPMC only), and the
  old BBB breadboard's experience and parts carry over.
- Software as in 07 §6.2, with `libbus` on top of `spidev` instead of a GPMC mmap:
  `libbus` builds command batches, tracks FIFO credit from the header and parses responses in
  queue order. Interrupts use `IRQn` through a gpio-cdev line event.

### 6.2 BeagleBone AI-64 (later or alternative host)
- TDA4VM: 2× A72, C7x/C66x DSPs, 6 R5F cores (MCU R5FSS0 + 2 MAIN R5F clusters), 4 GB, eMMC on
  dedicated pins, PCIe, USB3.
- **Display:** mini DisplayPort. An eDP panel can be driven with a passive DP → eDP adapter plus
  panel power/backlight control. This fits the CRT replacement better than the BBB's HDMI.
- **R5F cores:** the front-panel link and acquisition sequencing could run on an R5F under RTEMS /
  TI MCU+ SDK, reusing the BeagleY-AI (J722S) R5F work. The R5F would still reach the backplane
  through the same SPI engine.
- **Other link choices** (not recommended for the first board):
  - GPMC0 is mostly present on P8/P9, but **AD15 is missing**, so the AI-64 cannot host the rev C/D
    GPMC board (doc 12). See §6.2.1.
  - PRU_ICSSG: about 60 PRG0/PRG1 GPO/GPI pins on P8/P9. A PRU could replace the bus engine
    completely, with deterministic `_DSACK` wait/timeout at 4–5 ns per instruction. That would
    bring back the wide 5 V wiring of the old breadboard.
- **Downsides:** board size (102 × 80 mm vs. 86 × 54 mm), needs a fan/heatsink, about 3 A at 5 V,
  slower boot, and less community material on GPMC/PRU device-tree setup.

#### 6.2.1 AI-64 as a GPMC host for the doc 12 board (checked 2026-10-27)

Source: the P8/P9 pin-mux tables on the AI-64 expansion page
(docs.beagleboard.io/boards/beaglebone/ai-64/04-expansion.html). They list every mux mode for every header ball,
including the second ball on shared pins. All the GPMC0 functions are mode 8.

| GPMC0 signal | AI-64 header pin (ball) | BBB pin used by doc 12 |
|---|---|---|
| AD0–AD7 | P8.04 (AC29), P9.33 (AC28), P8.26 (AC27), P9.31 (AB26), P9.29 (AB25), P8.11 (AB24), P8.15 (AB29), P8.16 (AB28) | P8_25, 24, 5, 6, 23, 22, 3, 4 |
| AD8–AD14 | P8.42 (AB27), P8.40 (AA24), P8.27 (AA28), P8.28 (Y24), P8.29 (AA25), P8.46 (Y25), P9.40 (AA26) | P8_19, 13, 14, 17, 12, 11, 16 |
| **AD15** | **not on P8/P9** | P8_15 |
| CSn0 / ADVn_ALE / OEn_REn / WEn | P8.21 / P9.23 / P8.38 / P8.24 | P8_26 / P8_7 / P8_8 / P8_10 |
| BE0n_CLE / BE1n / WAIT0 | P8.37 / P9.11 / P9.13 | P8_9 / P9_12 / P9_11 |
| CSn2 / CSn3 (serial window instead of CSn5) | P8.22 / P8.34 | P9_13 (csn5) |
| Address lines | A4–A7, A9, A10, A20–A26; no A1 | P9_23 (A1 = RS) |
| Also present | WAIT1 P8.17, CLKOUT P8.23, DIR P8.18, WPn P8.32 | — |

- **AD15 is not routed.** The header AD balls are the PRG0 PRU outputs: AD13 = PRG0_PRU1_GPO17 and
  AD14 = PRG0_PRU1_GPO18. AD15 is most likely on PRG0_PRU1_GPO19, which goes to neither header. Bit 15 of the 68k
  data bus is needed on every word access, and a BGA ball cannot be wired to by hand.
- **Every bus pin is in a different place** from the BBB, so the doc 12 PCB cannot plug in, even apart from AD15.
  The smaller differences are:
  - CSn2 or CSn3 instead of CSn5;
  - a spare A line instead of A1 for RS;
  - the partner ball of shared pins set to input. For example, P8.37 also carries A22 and P8.38 also carries A21.
- **The only workaround** is an 8-bit GPMC with byte-steering latches on the scope side. That is a redesign, and it
  roughly halves the read rate, to about 1.5 MB/s.
- **Power:** about 3 A at 5 V (see above) is more than the doc 12 board's 2 A feed (F1) from the scope.

**Decision (2026-10-27):** the BBB stays on the backplane, with GPMC and the doc 12 board. A J721E board (AI-64 or
similar) can do the heavy processing over Ethernet:

- The 16-bit read rate on the bus is about 2.9 MB/s (≈ 23 Mbit/s; doc 12 §6). Realistic 100 Mbit TCP on the BBB
  gives 9–11 MB/s, so Ethernet is not the bottleneck.
- The BBB acts as a thin data server: it sets up acquisitions, reads acquisition memory with EDMA from GPMC, and
  streams raw blocks with their settings and timestamps.
- The BBB's USB client port, used as a USB network link at 20–30 MB/s, is the fallback if more bandwidth is ever
  needed.
- The PocketBeagle 2 (AM6232/AM6254) and the Variscite DART i.MX 8M modules were also checked and ruled out:
  - the PocketBeagle 2 brings out no GPMC AD lines (they are boot-mode straps only);
  - the i.MX 8M family has no external parallel bus (no EIM/WEIM).

### 6.3 Bench host
An FT2232H (MPSSE SPI, 30 MHz) or FT4222H module on a PC can drive the same header for
engine bring-up and for running the Track-B emulator against real hardware (08).

### 6.4 Other bridges checked (2026-10-27)

**Plan:** make the rev C BBB board (doc 12) work first. The options below are for a later revision only.

#### 6.4.1 FTDI FT601 (USB 3.0 to 32-bit FIFO): not without an FPGA
- On its FIFO side the FT601 is a **slave**. It has 32-bit data with byte enables, FIFO-status flags and read/write
  strobes, and it outputs its own 66/100 MHz clock. It never produces addresses or bus cycles.
- A bridge would need clocked logic on our side to read command words, decode address/R/W/size (an address plus
  write data does not fit one 32-bit word), run the async 68k cycle, wait for `_DSACK` and push back the read data.
  That is the §5 bus engine with a USB 3 front end, which is impractical in 74-series logic at 66–100 MHz.
- It has only 2 GPIOs, so the panel link, I2C, `_ITMB`/`_INT4`, reset and the control bits need a second chip.
  Every single register access becomes a USB round trip (about 125 µs), so command batching would be mandatory.
- Its 400 MB/s burst rate is useless here, because the backplane is the limit.
- Stock 2026-10-27: Digi-Key MX 0 (260 expected 2027-03-16, $8.75); JLCPCB/LCSC C1550513, 945.
- The FT2232H "MCU host bus emulation" mode is a bus master without an FPGA, but it is only 8 bits wide and needs
  one USB command per access. It would manage a few hundred kB/s at best [estimate, not checked].
- **Verdict:** only worth it with a small FPGA (iCE40/MachXO2) as the bus engine, which would end the
  no-CPLD/FPGA decision.

#### 6.4.2 STM32N6 FMC: workable in non-multiplexed mode
Source: RM0486 Rev 4 §27.8 and the STM32N657 datasheet (ST).

| Doc 12 need | STM32N6 FMC (NOR/PSRAM/SRAM controller) |
|---|---|
| 16-bit data, BE0/BE1 | 16-bit SRAM mode, NBL0/NBL1 |
| Bus window + serial window chip selects | NE1–NE4, each a 64 MB region with its own timing |
| `_DSACK` wait | NWAIT with ASYNCWAIT: the data phase "is extended until WAIT becomes inactive", with no limit |
| Strobes | NOE/NWE; separate read and write timings |
| Timing grid | fmc_ker_ck up to 200 MHz (5 ns); ADDSET 0–15, DATAST 1–256, BUSTURN 0–15 |

- **Muxed mode cannot wait:** RM0486 Table 178 says "The ASYNCWAIT feature is not supported in muxed mode." The FMC
  must therefore run **non-multiplexed**:
  - FMC_A0–A16 give the 128 KB word window directly, so U1/U2 ('573) and the ALE logic go away;
  - the upper-address page register stays;
  - about 40 MCU pins: A0–A16, D0–D15, NE1, NE2, NOE, NWE, NBL0/1 and NWAIT.
- **Wait timing:**
  - NWAIT must be seen 4 fmc_ker_ck before the data phase ends: DATAST ≥ 4 × T + the wait-assertion delay.
    About 10 clocks (50 ns) covers our glue.
  - Datasheet: tsu(NWAIT_NE) = 5 × T + 15 ns, which is 40 ns at 200 MHz.
  - After WAIT is released, 4 clocks (read) or 3–4 clocks (write) are added.
- **No timeout in the FMC.** A stuck NWAIT stalls the access, so the board's timeout (U12) stays essential.
- **Unchanged from rev C/D:** the 68k side as a whole — the 16 MHz sequencer, `_BWT` (U24), `_DSACK`, BA0F, the
  timeout and the level shifters.
- **Speed:** the board's 16 MHz sequencer and the slave's `_DSACK` dominate the cycle. Dropping the AD-mux address
  phase and the GPMC wait sampling might take a read from 680 ns to about 500–550 ns (≈ 3.5–4 MB/s)
  [estimate; `sim.py` needs an FMC master model to confirm].
- **Gains:** a deterministic real-time MCU with no eMMC/HDMI pin conflicts, Gigabit Ethernet or USB HS to the J721E,
  and DMA from the FMC. Zephyr and the toolchains are already on the author's machine.
- **Costs:**
  - no Linux, so the host side becomes Zephyr or bare-metal firmware;
  - a custom N6 board (power, external flash, PSRAM/DDR);
  - the address-path changes above.
- **Verdict:** this is the FPGA-free successor to the BBB if one is ever needed. It is not a speed upgrade.

## 7. BBB host board, 100 × 100 mm

Superseded by the actual design in [11_bbb_board.md](11_bbb_board.md). Differences: two SN74LVC1T45
(SDRA, LINE) and one for `_FIN` instead of an 8T245, all of BA26..31 wired, and the RTC is a DS3231SN. The
original starting assumptions are kept below.

### 7.1 Contents
- DIN 41612 type C, **3 × 32 male, rows a/b/c** (96 pins), mating J6500. The body is about 95 mm
  long, so it just fits along one 100 mm edge. Right-angle vs. straight depends on how the board
  sits in the slot **[verify]** mechanically against the original 9601 board and card guides.
- 6 × SN74LVC16T245 (TSSOP-48), 22–33 Ω series arrays, pull-ups on OE (backplane quiet until BPEN).
- LCMXO2-4000HC-TQFP144, 64 MHz oscillator, JTAG header. The HC variant needs only 3.3 V
  (internal core regulator).
- BBB connection: 2 × 2×23 headers in the BBB cape footprint. The board acts as a cape and the BBB
  mounts underneath or on top **[decide]**. Only about 10 of the 92 header pins are used.
- 5 V from J6500 pins A5/B5/C5 → BBB `VDD_5V` (P9_5/6) via an ideal-diode or fuse. 3.3 V LDO/buck
  for the engine and translators (VCCA). VCCB = 5 V from the backplane.
- RTC with coin cell on I2C2: DS3231SN, whose temperature-compensated 32.768 kHz output (open drain,
  needs a pull-up) runs from power-up without software setup. MCP7940N would need software to
  enable it. Output → HCT buffer → **CK32K**, which reproduces the 9374 scheme (RTC CLKOUT → CK32K,
  09 §5 #11). The DS3231 has no user RAM, so serial-number / ScopeID data go in a 24C32 EEPROM.
  Cape ID EEPROM (24C256) on I2C2.
- Front-panel J2 (2×10) driven from the engine's local serial port through 74HCT buffers
  (07 §7.1 levels) and CK4M from the engine.
- Test points or a 2×20 header for a logic analyzer on the key backplane strobes.

### 7.2 What disappears compared with 07
- GPMC wiring, eMMC disable, lane swap (§3.1).
- **STM32:** its jobs move into the engine (front-panel link, CK4M), the RTC chip (RTC, CK32K, NV
  storage) and the BBB (watchdog via the AM335x internal WDT).
  **[decide]** whether to keep a footprint for a small MCU as a backup for the front-panel link.

### 7.3 Open decisions for the board
1. Mechanical: how the 100 × 100 board and the BBB fit the 9601 slot and reach J6500; cable vs.
   direct mating.
2. BBB above or below the board, and access to HDMI/Ethernet/USB/µSD from the rear panel.
3. Whether to wire all of BA26..31 (I/O budget, §5).
4. Phase-0 capture first, or build the board with forced PP / programmable `_BWT` / serial timing
   and measure on it (all are programmable in the engine, §3.5).
