# 15 — 93xx CPU2 firmware V6.7.0 (68020 EPROMs): analysis

Source: the CPU2 EPROM dumps in `archive/93xx/update/` (1H/1L NM27C040, 2H/2L M27C2001), from the user's archive.
Analysed on 2026-10-28.

Work files are in `extracted/93xx670/`:

| File | Contents |
|---|---|
| `bank1.bin`, `bank2.bin` | the interleaved EPROM pairs; H = even byte (D15..8) |
| `app_decompiled.c` | Ghidra decompile |
| `func_index.tsv` | function index: callers, callees, I/O, strings |
| `io_refs.txt` | every direct I/O reference |
| `strings.txt` | all strings |

The Ghidra project is `ghidra93xx670/`. It was set up by `tools/Setup93xx670.java`: 68000:BE:32:MC68020, bank 1 at 0,
bank 2 at 0x0010_0000, PSRAM at 0x0040_0000, and 0x0060_0000–0x03FF_FFFF as volatile I/O.

Confidence markers as in doc 09: **[read]** = taken directly from code or data; **[inferred]** = derived.
**Coverage caveat:** Ghidra built functions over about 66 % of the 0x0–0xCB800 code area. Some code (e.g. the serial
engine tail at 0x8_5700) was not turned into functions. Its I/O is therefore missing from `io_refs.txt`, but it is
present in the raw image.

## 1. Image layout
- **Bank 1 (1H/1L, 1 MB) at 0x0000_0000:** all code (to about 0xCB800), then strings and tables.
  - Vectors: SSP = 0x0040_5400, reset PC = 0x14C.
  - Bus error (vector 2) = 0x30DA.
- **Bank 2 (2H/2L) at 0x0010_0000 [read]:** the code references it directly, e.g. the memory-size table
  `&DAT_0010015c` and the version block at 0x0010_0ABC. Only the first 28 KB are used.
  - Contents: constant tables and the version string "6.7.0 Monday, February 26, 1996 4:52 PM build 7".
  - It is ROM data, not a RAM-initialiser image.
- `LeCroy_93xx670.bin` (2 MB) on the archive is bank 1 plus FF padding: **bank 2 is missing from it.**
- **One image for both CPU cards [read]:** reset probes the CPU and sets the cache control register (CACR), and the
  hard-option names include `CPU3`, `CPUP` and `I2C`. This fits `93xx_sw_hist.pdf`: up to 7.2.x, one release served
  both CPU2 and CPU3.

## 2. CPU-card address map seen by the firmware
These ranges are on the CPU card, so a replacement board must provide or emulate them itself. They never reach the
main board.

| Address | Device | Evidence |
|---|---|---|
| 0x0000_0000–0x000F_FFFF | EPROM bank 1 | vectors |
| 0x0010_0000–0x0017_FFFF | EPROM bank 2 | table refs |
| 0x0040_0000–0x005F_FFFF | PSRAM, 1 or 2 MB; sized at boot with a 0x0010_0000 step | 0x3918 |
| 0x0080_0000 (+0x122) | memory card (PCMCIA), "Memory card contains Loader" | [read] |
| 0x0100_6000–0x0100_7FFF | battery-backed NVRAM (panels, settings); about 470 field accesses | [inferred] |
| 0x0110_0000/01 | card control/status: bit 6 tested at reset, 0x40 written; battery, memory-card and front-panel paths | [read] |
| 0x0120_0000/02/04/0C | video DAC (Bt475, RS = BA1..3) | [inferred] |
| 0x0130_0080–86 | RS-232 (`io_rs232_*`) | [read] |
| 0x0130_00C0–C6 | GPIB (`IO_Gpib_init`) | [read] |
| 0x0130_0140 | Centronics printer ("Printer: not powered…") | [read] |
| 0x0130_01C0–C7, 0x0130_0200/0240 | other small-peripheral (J5) options | [read] |
| 0x0130_0800–07 | hard disk ("HardDisk Drive spinning up") | [read] |
| **0x0140_xxxx–0x0141_xxxx** | **dual serial controller** (§4) | [read] |
| 0x0150_0000–0F | MDS410 display processor ("MDS410 stuck", bitmap, sync) | [read] |
| 0x0160_0000–0E | MNX401 min/max/histogram (`CW_MinMax_MDS`) | [read] |

## 3. Main-board address map (CPU2 firmware view)
Everything at 0x0200_0000–0x03FF_FFFF is the main board, the same window as the 9374 (doc 09 §2.2).

| Address | Use | Evidence |
|---|---|---|
| **0x0200_0000 / 0x0240_0000 / 0x0280_0000 / 0x02C0_0000** | channel 1–4 **buffer memory** (+0x10 = data start) | FUN_3aa4a, FUN_be266 [read] |
| **0x0310_0000 / 0x0314_0000 / 0x0318_0000 / 0x031C_0000** | channel 1–4 **acquisition control** | FUN_3aa4a [read] |
| 0x0340_0000 / 0x0350_0000 / 0x0360_0000 / 0x0370_0000 | alternative buffer bases, used when a channel descriptor flag (+0xC) = 1 | FUN_be266 [read] |
| 0x0300_0000–001E | precision DAC (gain/offset/threshold/VCAL; 9304 manual 4-6/4-7) | manual; firmware literal 0x0300_0000 |
| 0x0320_0006 | time-to-digital fine count (low nibble); read only for model classes 8–10 | FUN_2b028 [read] |
| 0x02D0_0000 | probe register: 0x55AA written, low byte read back (§5) | FUN_331c [read] |
| 0x0308_0000 (+offset from 0xFB1F0) | 8-bit option device: +2 ← 0x80 / 0xA0, +0 ← 0x55 / 0x18 read back; result sets hard-option bits 0x2010 | FUN_7ebd6 [read] |

Compared with 8.2.2 (9374, doc 09): the same buffer base and stride (0x40_0000 per channel), the same 0x0310_0000
block and the same DAC. **The software layer for the 9314, 9304 and 9374 can share one main-board map.** Only the
per-class branches below differ.

## 4. Serial bus
- **Bit-banged protocol, as on the 9374 and LC584 [read]:**
  - device base + 0x200 = select;
  - + 0x100 = data, sent MSB first, one bit per write;
  - read: bit 7 of + 0x100;
  - 0x0140_F000 = deselect all.
  - The RTC init at 0x3A62 writes 0x0140_C200, then 3×8 bits to 0x0140_C100, then 0x0140_F000.
- **Device table at 0x0010_573C, 28 entries [read].** Drivers call `FUN_7d558(index, rd/wr, reg, buf, len)`, which
  takes the address from a RAM copy at 0x0040_AD7E.
  - The copy mechanism was not traced. That the RAM copy holds this table is **[inferred]**: same size, and its
    neighbours match.

| Index | Address | Index | Address | Index | Address | Index | Address |
|---|---|---|---|---|---|---|---|
| 0 | 0x0140_F000 (deselect) | 7 | 0x0141_3000 (FE ch4) | 14 | 0x0141_6000 | 21 | 0x0141_A000 |
| 1 | 0x0140_C000 (RTC) | 8 | 0x0141_4000 (trigger) | 15 | 0x0141_1000 | 22 | 0x0141_8000 |
| 2 | 0x0140_D000 | 9 | 0x0141_7000 | 16 | 0x0141_2000 | 23 | 0x0141_B000 |
| 3 | 0x0140_E000 (front panel) | 10 | 0x0141_5000 (TV trig) | 17 | 0x0141_5000 | 24 | 0x0141_6000 |
| 4 | 0x0141_0000 (FE ch1) | **11** | **0x0140_4000 (status)** | 18 | 0x0141_7000 | **25** | 0x0140_3000 |
| 5 | 0x0141_1000 (FE ch2) | 12 | 0x0140_5000 (ovl sum) | 19 | 0x0140_2000 | 26 | 0x0140_B000 |
| 6 | 0x0141_2000 (FE ch3) | 13 | 0x0140_6000 | 20 | 0x0141_9000 | **27** | 0x0140_1000 |

The device names follow the 9304 manual (4-5…4-7) and doc 09 §3.

## 5. How the firmware identifies the main board: bus-error probing
`FUN_3152` is a probe [read]:
1. It sets a flag at 0x0040_617E, reads the byte at the address, and returns the flag.
2. If no `_DSACK` arrives, the CPU card's INTIME raises `_BERR`. The bus-error handler (0x30DA) sees the flag,
   clears it, clears the rerun bit in the stack frame, and does `rte`.

So **an unanswered address is a normal, expected event**, and the model test is built on it (`FUN_331c`) [read]:

| Step | Result | Main-board class (`0x0040_BC42`) |
|---|---|---|
| 0x02C0_0000 silent | no acquisition board; hard-option bit 0x4000 | — |
| 0x0310_0000 silent | | 6 = 9320 |
| 0x0370_0000 silent, 0x02D0_0000 low byte reads back 0 | | **0 = 9310 family (9310/9314/9304)** |
| 0x0370_0000 silent, low byte ≠ 0 | | 7 = 9360 |
| 0x0370_0000 answers | serial device 27 (0x0140_1000) bit 7, then device 25 | 8 = 9350, 9 = 9370, 10 = 9380 |

The class indexes the name table at 0xE8F70: 9310_, 9310M, 9310L, 9314_, 9314M, 9314L, 9320_, 9360_, 9350_, 9370_,
9380_. `FUN_360e` then edits the name string at 0x0040_BC52 [read]:
- **'0' in place of '1'** ("930x") when the status register (device 11, 0x0140_4000) gives `& 0xF0 == 0xC0`. With
  hard option 0x2000, a two-byte read is used instead and must give 0xFF.
- The **last digit** is the channel count: '4' or '2' (`0x0040_BC44`).
- The suffix is **M**, **L**, **S**, **A** or **T** by memory class (`0x0040_42A6`). The memory size per class comes from
  the 0x0010_015C table (0x800 … 0xA0_0000 points), found by probing buffer memory (`FUN_3a584`).
- A string compare against "9304_" exists (FUN at 0x21AB6).

So a **9304 is a "9310-family" main board** (class 0) with 4 channels and the 0xC0 status pattern, and a 9314 is the
same class without it **[inferred]**. This matches the hardware finding (doc 14): the 9304 and 9314 share the
PERSIL/CORNAC main-board design.

## 6. What this means for the BBB board and software
- **No hardware change.** The 9314/9304 main-board window is 0x0200_0000–0x03FF_FFFF, as rev C already assumes. The
  CPU-local ranges (§2) never reach J1.
- **Bus-error probing must work.** The rev C U12/U13 timeout and BERR latch (doc 12 §3) let the BBB driver
  reproduce `FUN_3152`. A silent address must end the cycle, set BERR, and return "absent" without a kernel abort.
  Probing 0x02C0_0000, 0x0310_0000, 0x0370_0000 and 0x02D0_0000 at start-up identifies the main board the same way
  the original does.
- **Per-model driver:** one 93xx map, with class-dependent branches:
  - 0x0320_0006 is used only for classes 8–10;
  - the 0x0340–0x0370 buffers only when the descriptor flag is set;
  - the 9320's own paths are separate.
- **NVRAM:** the settings and calibration live in the CPU card's NVRAM (0x0100_6000…), not on the main board. To
  keep a 9304/9314's calibration, read it out of the original CPU card first (see the backup advice in doc 14 §1).

## 7. Not done yet
- The register layout inside the 0x0310_0000 channel-control block (trigger/acquisition start, status, pointers).
  This is the next step for an acquisition driver. Start from the users of `0x0041_8606` / `0x0041_89A6`.
- The 0x0308_0000 option device and the 0x02D0_0000 register meaning.
- ~~The FNT93 27C256 front-panel dumps.~~ Done in doc 16: FNT93 is the display font ROM. The panel protocol, its
  maps and its timing are there too, together with what a 9304 should answer to the first BBB tests.
- A second Ghidra pass that seeds more functions: most functions start with `movem.l` and the code calls through
  `bsr.l`, so seed from `bsr.l` targets, not `link`.
