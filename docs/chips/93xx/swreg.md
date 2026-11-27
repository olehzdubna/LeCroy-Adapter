# `_SWREG` (0x0320_0006) and ADC-BUF (0x0320_0007)

Status: register reference, 2026-11-16; 9374 parts (§1.4, §1.6, §2.1) 2026-11-19. View: 6.7.0 and the BBB adapter
on the user's 9304; for the 9374, 8.2.2 and the user's 9374L (docs/19).
Tags: **[measured]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Function addresses are 6.7.0 ROM
offsets, except 8.2.2's `FUN_1xxxxxxx`.

Two 8-bit write registers next to the MST412. Not LeCroy chips, but they control the MTB411's interrupt, the
buzzer and the CAL BNC, so they are listed here.

## 1. `_SWREG`, 0x0320_0006 — time-base mode register

- **9304: A439 74HCT273 (Timebase 3/5, 8-53): D0..7 = DD8..15, CLK = `_SWREG` from RESINE, CLR = `_RESET`.**
  Q0 = RMIE, Q1 = SEXTCK, Q2 → A426 NOR → BZ400 buzzer, Q3 = EXTCTH1, Q4 = EXTCTH2, Q5..Q7 → A438 74HCT251
  S0..S2; A438 Y → R613 → CKPCAL (probe calibrator BNC) [schematic].
- The 9304 manual (4-8) names the same register: "time base mode control register with roll mode interrupt enable
  (RMIE), external clock control (SEXTCK, EXTCTH1 and EXTCTH2), buzzer (BUZZ) and calibration front panel output
  signal selection (PCSn)" [schematic: manual text].
- **Reset value 0x00** (CLR = `_RESET`): RMIE off, buzzer off, CAL source 0 [schematic], [inferred].
- 9374: A708 74HCT273 clocked by `_SWREG`, data DD8..15 [schematic 9374]. CAL mux codes there: §1.4.
- 6.7.0 names it **"PROBE-CAL"** in the "Hardware Set" screen (`37bcc`); shadow at **0x0041_8B41**; pointer
  `0x0041_8B42` = 0x0320_0006 (`3a8a8`) [read].
- Write-only on the 9304: reads of 0x0320_0000..07 are not acknowledged [read `mock9304.c`, "BBB 2026-11-14"].
  On classes 8–10 6.7.0 reads 0x0320_0006 as the TDC fine count (below).

### 1.1 Bits

| Bit | Name | Function | Tag |
|---|---|---|---|
| 0 | RMIE | 0 holds the roll flip-flop A431 cleared; 1 releases it. With RMIE = 1, `_ITMB` goes low as soon as the MTB411 is armed. | [schematic 8-50], [measured 2026-11-15] |
| 1 | SEXTCK | external sample clock (main clock from the EXT trigger BNC) | [schematic]; 6.7.0 sets it from the clock-source table (§1.2) [read] |
| 2 | BUZZER | 1 = buzzer on | [measured 2026-11-14] |
| 3 | EXTCTH1 | external clock threshold | [schematic]; set from the table [read] |
| 4 | EXTCTH2 | external clock threshold | [schematic]; set from the table [read] |
| 7..5 | PCS2..0 | CAL BNC source, A438 74HCT251 → CKPCAL | [schematic], codes §1.3 |

### 1.2 Clock-source bits [read `29578`]

- `29578` (time-base set-up, not class 6, not class 7 with flag 4): shadow = ROM 0xEEA98[`0x0041_89C6`] \| (shadow
  & 0xE4).
- ROM 0xEEA98 = `00 1a 12 02`, so source 0 (internal) clears bits 0, 1, 3, 4; sources 1–3 set bits 1/3/4 as
  `1a`, `12`, `02` [read]. Which source is which (ECL, TTL, …) [open].
- Bit 1 is also set by `3972c` and cleared by `39a0a` (classes with `_TRIB`) [read].

### 1.3 CAL BNC source, bits 7..5 [read `45558`, `45772`, `a90f6`]

| Code | Byte | 6.7.0 use | Tag |
|---|---|---|---|
| 0 | `0x00`–`0x1F` | "CAL signal", Square: frequency from MTB411 DV (+0x2C) | [read] |
| 1 | `0x20` | "CAL signal", "Pulse(25 ns)" (NVRAM 0x0100_6262 ≠ 0) | [read] |
| 2 | `0x40` | "Trigger Out" | [read] |
| 3 | `0x60` | "Off", and the idle level of "Pass/Fail" | [read]; GND [schematic: A438 I3 = GND] |
| 4 | `0x80` | Pass/Fail pulse (`45772`: code 4, wait, back to code 3) | [read]; VCC [schematic: A438 I4 = VCC] |
| 6 | `0xC0` | "Trigger Rdy" | [read] |
| 7 | `0xE0` | forced by the calibration set-ups (`a90f6`, `bdc6c`) when the code is 2 or ≥ 5 | [read]; GND [schematic: A438 I7 = GND] |

- CAL BNC mode in NVRAM 0x0100_6260: 0 CAL signal, 1 Off, 2 Pass/Fail, 3 Trigger Out, 4 Trigger Rdy (strings at
  0x0D9D68) [read].
- **Normal value 0x60** (code 3, GND) [measured 2026-11-14: `FUN_000454c8` keeps 0x60 and toggles bit 2].

### 1.4 CAL BNC on the 9374 [read 8.2.2, measured 2026-11-18] (docs/19 §2.20)

8.2.2 `FUN_1003e0a4` sets the CAL BNC; it needs hard option 0x1B CLBZ. The mode goes to the 74HCT251 mux through
bits 7..5 (`FUN_1003e7f4`):

| Bits 7..5 | Byte | 8.2.2 mode | Measured on ch2 |
|---|---|---|---|
| 000 (I0) | `0x00` | CAL signal, Square | square 0..1.08 V; period 1000.5 µs at 1 kHz, 99.9 µs at 10 kHz |
| 001 (I1) | `0x20` | CAL signal, Pulse (25 ns) | 7 samples wide at 4 ns (docs/19 §2.24) |
| 011 (I3) | `0x60` | modes 1 and 2 | flat (our normal value) |
| 010 (I2) | `0x40` | mode 3 | flat |
| 110 (I6) | `0xC0` | mode 4 | intermittent |
| 100 (I4) | `0x80` | mode 5 | **DC level**: reads the same as the square's top |

- The 8.2.2 menu: CAL signal, Pass/Fail, Trigger Out, Trigger Rdy, DC Level; shapes Square / Pulse (25 ns). Which
  mode number is which menu item is not traced [open]. Codes 2 and 6 are presumably Trigger Out and Trigger Rdy, as
  in §1.3 [inferred].
- **Frequency:** MTB411 +0x2C (DV), from the table at 0x10162770 (`FUN_1003e7d8`): 500 Hz 0x3E, 1 kHz 0x3A,
  2 kHz 0x38, 5 kHz 0x2E, 10 kHz 0x2A, 20 kHz 0x28, 50 kHz 0x1E, 100 kHz 0x1A, 200 kHz 0x18, 500 kHz 0x0E, 1 MHz
  0x0A, 2 MHz 0x08 [read]. Our MTB411 held 0x40 before, which is not in the table.
- **Level:** DAC 0x0300_0056 = (1 − V) · 32767 (`FUN_1003e792`), then 84 µs; "into 1 MΩ", default 1 V square
  [read]. Measured: the 0.5 V setting gives 0.558 V. The DC level against a meter [user]: 1 V / 0.2 V / 0 V read
  0.993 / 0.197 / 0.0025 V.
- The 63 µs square on ch2/ch3 at 0x60 was `_TRCAL`, not the CAL BNC (docs/19 §2.13).

### 1.5 6.7.0 writes [read]

| Function | What |
|---|---|
| `c0478` → `454c8` | beep: shadow \| 0x04, `FUN_3070(100000)`, shadow & ~0x04 (power-on beep 100 ms, error beep 400 ms) |
| `45558` | CAL output: bits 7..5 by mode, MTB +0x2C, CAL amplitude DAC 0x0300_0056 ← (1 − a) × 32767, `FUN_3070(0x54)`, then the shadow (with RMIE pulsed in roll mode) |
| `45772` | Pass/Fail pulse: code 4, wait, code 3 |
| `29eae` | end of every apply: the shadow; RMIE then cleared in the shadow when interleave > 1 |
| `29cf4` | roll set-up: shadow \| 1 when interleave ≥ 2 |
| `2a65a` | roll ISR (interleave > 1): writes shadow & ~1, later shadow \| 1 (re-arms A431) |
| `a90f6`, `bdc6c`, `b8d5c`, `a4412` | calibration: bits 0/1 (or 0, or 3) cleared, CAL source made safe |

### 1.6 Read on classes 8–10

- `2b028` reads 0x0320_0006 & 0x0F and adds it to RT × 16 [read]. On the 9374 this is the 4-bit TDC counter
  DRT0..3 read back through a 74HC367 on DD8..11 [schematic 9374].
- Not on class 0 [read].
- **Measured on the 9374 (2026-11-19):** reads `fX`, X = DRT 0..15, latched per acquisition (the same on repeated
  reads, also after the stop). DRT counts 2 ns base periods: −0.500 samples per count at 4 ns per sample, with
  RT × 16 (docs/19 §2.26). `m937x_acq_info()` reads it with `bus_read8(M93_SWREG)`.

### 1.7 What our firmware does

- `M93_SWREG`, `SWREG_NORMAL` 0x60, `SWREG_BUZZER` 0x04, `SWREG_RMIE` 0x01 (`sw/model/model.h`).
- `m93xx_init()` and `init9374` write 0x60; `beep [ms|on|off]` toggles bit 2; `m93xx_acq_arm()` clears RMIE so that
  `_ITMB` is the MTB411's own end-of-acquisition [read].
- 937x: `m937x_acq_info()` reads DRT here (§1.6).
- Bits 1, 3, 4 and the CAL source are never changed (external clock and CAL output not implemented). No command
  sets the CAL source, frequency or level yet (§1.4).

## 2. ADC-BUF, 0x0320_0007 (9374: `_SVCON`)

- 6.7.0 name "ADC-BUF control" (`37bcc`); shadow **0x0041_899B**; pointer `0x0041_899E` = 0x0320_0007, or RAM
  0x0041_8B4A on class 6 (no hardware) [read `3a8a8`].
- Writers [read]:
  - `2a3a4(&byte)`: from the apply `29eae` on classes 8–10, and from `a90f6` when `0x0044_20BA` > 0;
  - `b861a`: 0x60 (ROM 0xFFA78) during a calibration acquisition, then the shadow;
  - `3adae` sets shadow bits 6..5 to `11` when the class descriptor flag +0x0B is set.
- `0x0044_20BA` > 0 on class 0 when the memory class is above 0x0B (`3aa4a`). The user's 9304 sizes to 65,536
  points = memory class 0x0C, so 6.7.0 would write ADC-BUF there [read], [inferred].
- Hardware behind 0x0320_0007 on the 9304: RESINE (A0..A2 = BA0..BA2) has no output named for it; it may not
  exist on this board [open]. Bit meanings on the 9304 [open].
- Our firmware: not written on class 0.

### 2.1 9374: `_SVCON`, A44 (docs/19 §2.2, §2.4)

- **0x0320_0007 is the `_SVCON` register** [measured 2026-11-18]: A44 74HCT273 (uP control 4/5, 7-52), data
  DD8..15, cleared by `_RESET` [schematic]. Its select comes from A36 74F139 on uP control 3/5 (7-51). docs/09
  calls it "view control".
- On the 9374 MDINC and MDCPL are register bits. On the 9304, RESINE made them from the address [schematic].
- 8.2.2 shadow `DAT_10178b5c`. It writes the top byte of the state word `DAT_1018ed28` in the apply
  (`FUN_1000c448`) whenever `_DAT_1018ab90` is set (classes 8, 9, 10, 12) [read].

| Bit | Name | Function | Tag |
|---|---|---|---|
| 0 | MDINC | to CHEMIN-A, the buffer/ADC-memory access GAL | [schematic] |
| 1 | MDCPL | to CHEMIN-A | [schematic] |
| 4..2 | TYP0..2 | 1 normally; 2..6 when channels are combined (`FUN_1000e8e0`, `_DAT_1018ea88` = 2/4) | [read]; TYP 2..5 interleave other channels' data into a window [measured] docs/19 §2.24 |
| 5 | EN_AC | set together with EN_BD at init (`\| 0x60000000`) | [schematic], [read] |
| 6 | EN_BD | see EN_AC | [schematic], [read] |
| 7 | EN_PP | meaning [open] | [schematic] |

**Measured values** (2026-11-18):

| Value | Effect | Ref |
|---|---|---|
| 0x00 (reset) | the windows show a scrambled static view (8000 at +0..0F; 2500/3200 on ch1/3, ab00/da00 on ch2/4). CPU writes land one 16-byte row late: the state for the sizing | docs/19 §2.1, §2.3, §2.5 |
| 0x01..0x03 | 10 written words read back as the 8-byte row with the last two wrapped in; with 0x01 only the odd word positions keep the written data. Lane mapping [open] | docs/19 §2.4 |
| **0x64** (TYP 1, EN_AC, EN_BD) | **the data of an acquisition stays readable** and stable on repeated reads: one sample per word, in time order, the same values `acq` prints | docs/19 §2.4, §2.10 |

- Our firmware: `M93_SVCON`, `SVCON_NORMAL` 0x64 (`sw/model/model.h`). `m93xx_identify()` writes 0x64 on classes
  8–10. `m93xx_mem_size_9370()` writes 0 for the test and 0x64 after it. TYP 2..6 (combined channels) not used.
