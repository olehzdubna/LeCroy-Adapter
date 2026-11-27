# HAM435 (MSH437 + MAD422) digitizer trims — DI gain, DI offset, DI delay

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**.

## 1. The parts

- **HAM435** "2GS/S ACQ. MODULE", 4 per board (one per channel) [manual: parts list].
  - **MSH437**: monolithic sample-and-hold, the track & hold before the ADC [manual §4.2.6].
  - **MAD422**: ADC, max clock 500 MS/s, 8 bit [manual §4.2.6].
- The firmware sees **4 ADCs per channel, "a".."d"** (16 in total), each with a gain trim, an offset trim
  and a clock-delay trim (`Digitizer_ctor` 0x92ffc, `DigitizerAdc_ctor` ×4) [read].
- Where the 10-bit gain/offset trims physically sit (inside HAM435 or discrete) is [open]. The 8-bit delays
  are two **DAC8800** octal 8-bit DACs ("IC OCTL 8-BIT CMOS D/A CONV DAC8800" ×2 [manual: parts list])
  [inferred: two devices, 8 sub-addresses each, matches the firmware].
- None of these registers is read back [read].
- 93xx counterparts: HSH423/TDA8718 + MDX416 (9374), HSH410/SP975088 + MDX407 (9304/9314); 9374 ADC trims
  are 74HC594 + DAC8800 on `_TRAD_AB` (docs/09 §3.6).

## 2. DI gain / DI offset — `_TRAD_A.._D` 0x3440_8000 + ch·0x1000

| Item | Value | Tag |
|---|---|---|
| Strobe | `_TRAD_A` 0x3440_8000, `_TRAD_B` 0x3440_9000, `_TRAD_C` 0x3440_A000, `_TRAD_D` 0x3440_B000 (getter `hw_ser_TRAD_ch` bffd0) | [read][schematic] |
| Decode | 74HCT138 A6524: A0 = BA12, A1 = BA13, A2 = BA16, E1 = `_STRA`, /E2 = BA14, E3 = BA15 | [schematic] |
| Objects | `DiGainOffset_ctor` 0x9bea4: 8 × 10-bit write regs (`9bd70`, vtable 0x9c1d0) | [read] |
| Frame | `DiGainOffset_write80` 0x9c078: 80 bits, flags 0x3A | [read] |
| Values sent | request / manual value (`MC_REG_effective_to_loaded`), not the loaded copy | [read] |

### 2.1 Frame order [read: `9bea4`, suffix strings 0x9c228 = "a","d","b","c"]

The 80 bits are two 40-bit groups of four 10-bit fields, each field MSB first, packed without gaps:

| Field # | First 40 bits | Field # | Second 40 bits |
|---|---|---|---|
| 0 | DI gain <ch>.a | 4 | DI gain <ch>.b |
| 1 | DI offset <ch>.a | 5 | DI offset <ch>.b |
| 2 | DI gain <ch>.d | 6 | DI gain <ch>.c |
| 3 | DI offset <ch>.d | 7 | DI offset <ch>.c |

docs/03 §3.1 gives the order a, b, c, d. The code builds the names from the suffix list
{"a", "d", "b", "c"}, so the order is **a, d, b, c** [read] (scratch/regs/partA_notes.txt agrees).

### 2.2 Codes [read: docs/03 §1.1]

| Register | Width | Nominal curve | Effect |
|---|---|---|---|
| DI gain | 10 bit | 0x100 → 1.1111, 0x300 → 0.90909 | 1/gain |
| DI offset | 10 bit | 0x100 → +4096, 0x300 → −4096 | adc16 (8192 = 1 div) |

- Mid-scale 0x200 is nominally gain 1.0 and offset 0 [inferred from the 2-point curves].
- Codes come from the CalDiG / CalDiO work points (docs/03 §3.1). No power-on default is written by the
  constructor [read]; the first write happens at the first calibration commit.

## 3. DI delay — `_TRAD_AB` 0x3441_9000, `_TRAD_CD` 0x3441_A000

| Item | Value | Tag |
|---|---|---|
| Strobes | `_TRAD_AB` 0x3441_9000 (ch A, B), `_TRAD_CD` 0x3441_A000 (ch C, D) (getter `hw_ser_TRAD_pair` c0024) | [read][schematic] |
| Objects | `DiDelay_ctor` 0x9af28: per channel two pairs of `SerDac8x8_ctor` f9b64 regs "DI delay <ch>.<a..d>" | [read] |
| Frame | 16 bits = [sub-address byte][value byte], MSB first, flags 0x3A (`f9c44`) | [read] |

Sub-address table 0x9b214 [read]:

| Channel | Device | a | b | c | d |
|---|---|---|---|---|---|
| A (0) | 0x3441_9000 | 0 | 1 | 2 | 3 |
| B (1) | 0x3441_9000 | 4 | 5 | 6 | 7 |
| C (2) | 0x3441_A000 | 0 | 1 | 2 | 3 |
| D (3) | 0x3441_A000 | 4 | 5 | 6 | 7 |

- A DAC8800 takes 3 address + 8 data bits; with 16 bits shifted, the first 5 fall out [inferred].
- Nominal curve: codes 0, 30, 60, 90, 114, 137, 160, 190, 222, 255 → −150 … +300 ps; one curve set per
  interleave mode "no", "2c", "4c" [read: docs/03 §1.1].

## 4. Tester alias (4963-32 only)

- When Ser_SDRPS bit 5 says "4963-32 tester", `Tester4963_ctor` 0x8a144 adds "4963 HAD/HAM" registers at
  0x3440_8000, 8800, 8C00, 9000, 9400, 9C00, A000 [read].
- These overlap the `_TRAD_A.._C` strobes. A6524 does not decode BA10/BA11, so on a normal board 0x3440_8800
  would alias `_TRAD_A` [inferred]. A replacement must never create them on a scope.

## 5. Open questions

- Physical location of the 10-bit gain/offset trims, and why the order is a, d, b, c [open].
- Which DAC8800 output drives which ADC clock delay [open].
- The "DI cal signal" DAC (precision DAC E, address 2) — whether it feeds these ADCs [open].
