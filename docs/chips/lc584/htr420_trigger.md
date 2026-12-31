# HTR420 (MTR418) trigger comparators and the TV / EXT register

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**.

## 1. The parts

- **HTR420** trigger discriminator hybrid, one per source A..D plus E (EXT) [manual §4.2.1][schematic sheet 12].
- Pins of A5002 (EXT): IN/_IN, VTH1, VTH2, HYST, VBREF, CAPAC/_CAPAC, OUT1/_OUT1 (TR), OUT2/_OUT2 (VAL),
  LINOUT, TEMP, and a serial port **DIN, SCK, `_LD`, MR_, DOUT** [schematic].
- The control register sits inside the hybrid. The firmware dump calls it "MTR CONTROL REG" (`b630c`) [read].
  **MTR418** (listed in docs/00 and named in docs/03) is therefore most likely the monolithic die inside
  HTR420, as MSH437 is inside HAM435 [inferred]. docs/03 says "MTR418 control register", docs/05 "HTR420":
  both mean this register.
- Thresholds VTH1 (trigger) and VTH2 (validate) come from the precision DAC (precision_dac.md). HYST is a
  trimmer network, not a DAC [schematic].
- 93xx counterpart: MTR408 (8 bits per source, 40-bit chain) — `93xx_counterparts.md`.

## 2. TC ctrl chain — `_TRFE_E` 0x3441_4000

| Item | Value | Tag |
|---|---|---|
| Strobe | `_TRFE_E` = 0x3441_4000 (getter `hw_ser_TRFE_E` bff20) | [read][schematic] |
| Objects | `TrigCtrl_ctor` 0xb67dc: 5 × `TcCtrlField_ctor` b61d4 "TC ctrl A..E", 16 bit each | [read] |
| Frame | `TrigCtrl_shift_out` 0xb689c: 80 bits = ctrl[A], ctrl[B], ctrl[C], ctrl[D], ctrl[E], each MSB first; flags 0x3A | [read] |
| Chain | SDWA → E → (C&D board) → (A&B board), latched by `_TRFE_E` | [schematic, docs/05 §3.1] |

A is sent first, so it ends farthest down the chain [inferred].

### 2.1 Control word (16 bit) — dump `b630c` "MTR CONTROL REG" [read]

| Bits | Name | Values | Set by |
|---|---|---|---|
| 15..11 | – | 0 | – |
| 10 | `_LINON` | linear output on (feeds the TV trigger) | `c2100` → `b6f48` |
| 9 | `_O2ON` | validate output on; always 1 | `b6fb4` |
| 8 | `_O1ON` | trigger output on; always 1 | `b6f6c` |
| 7:6 | `_WINDHF` | 0 normal, 1 HF, 2 window, 3 illegal | table 0xB74D8 {0, 2, 1} by window type |
| 5 | `_O2NEG` | invert validate output | slope code ∈ {0, 3} |
| 4 | `_O1NEG` | invert trigger output | slope code ∈ {0, 3} |
| 3:0 | `_HADB` coupling | 0 LF rej, 1 AC, 2 DC, 4/5/6 = same + 25 MHz BWL, 8 HF rej, 9 "vlfr" | table 0xB74DB {DC→2, AC→1, LFREJ→0, HFREJ→8} |

- Window mode, both outputs inverted, VTH1 the lower and VTH2 the upper level: OUT1 has an edge when the signal leaves the range between them
  either way, if it was in it for 0.45 ns or longer; the hysteresis of both comparators is the same as for an edge [measured 2026-12-30,
  docs/12 §11.49].
- Per-source set-up: `b6a40` from `c26b0` [read].
- Flush: `b6ed0` writes the chain and both threshold DACs per source (`c25e8`) [read].
- Bit 2 (trigger BWL) is never set by the normal path [read]; the calibration flag `TcThrCalUseBWL` may [open].
- Typical edge-trigger word: 0x0300 | slope bits | coupling [read].
- Defaults: no explicit power-on value; written on the first trigger apply [read].

### 2.2 Threshold DACs (for reference)

| Source | Trigger level (VTH1) | Validate level (VTH2) |
|---|---|---|
| A / B | 0x3441_B000 addr 3 / 7 | 0x3441_B000 addr 4 / 8 |
| C / D | 0x3441_B400 addr 3 / 7 | 0x3441_B400 addr 4 / 8 |
| E | 0x3441_B800 addr 3 | 0x3441_B800 addr 4 |

Nominal code = 8192 + 1000·level_div; unused = 0x3FFF [read: docs/05 §3.4].

## 3. TV / EXT register — `_TRTV_E` 0x3441_5000

| Item | Value | Tag |
|---|---|---|
| Strobe | `_TRTV_E` = 0x3441_5000 (getter `hw_ser_TRTV_E` bff2c) | [read][schematic] |
| Object | `TvExtReg_ctor` 0xc8240, 8-bit write reg "trig TV Ext" (vtable 0xc8488) | [read] |
| Hardware | 74HC594 A5017, shifted MSB first, bit 7 → QH [schematic, docs/05 §3.5] |
| Frame | 8 bits, flags 0x3A (generic `f9b18`); flush `c844c` | [read] |

| Bit | 594 out | Net | Firmware | Tag |
|---|---|---|---|---|
| 7 | QH | `_TVINV` (TV polarity) | = (param_4 == 0), `TvExtReg_setTv` c83d8 | [read][schematic] |
| 6 | QG | n.c.? | 0 | [read]; [open] |
| 5 | QF | `DIVDIS` (EXT divider disable) | 1 unless Ext5 (÷5), `TvExtReg_setExt` c8374 | [read][schematic] |
| 4 | QE | `T50EN` (EXT 50 Ω) | 1 = 50 Ω, c8374 | [read][schematic] |
| 3 | QD | `SETHDTV` | cleared by c83d8 | [read][schematic] |
| 2 | QC | `SET875` | cleared by c83d8 | [read][schematic] |
| 1:0 | QB/QA | `MB/MA` (74HCT153 select TV1/TV2) | param_3 & 3 if a TV source is used, else 0 (the mains LINE on both) | [read][schematic] |

- Constructor request value: bit 5 = 1, bit 4 = 0, then `setTv(0, 2, 0)` → bit 7 = 1, bits 3:2 = 0,
  bits 1:0 = 2 → **0xA2** [read]. It is not written until the first trigger apply.
- TV line counting is done by the MST429 in mode VITV (mst429.md) [read].
- EXT's threshold lines, its divider and its path come from the EEPROM record "9614-3 E": docs/12 §11.50 [read].

## 4. Open questions

- Trigger-BWL selection (`_HADB` bit 2) [open].
- QG of A5017 [open].
- Whether the 9614-3 board uses the same HTR420 chain (no schematic) [open]; the firmware does not branch on
  board type here [read].
