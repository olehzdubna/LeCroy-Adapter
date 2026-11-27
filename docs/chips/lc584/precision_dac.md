# Precision DACs — MP7610 octal 14-bit, strobes `_TRDAC_AB` / `_TRDAC_CD` / `_TRDAC_E`

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**.

## 1. The parts

- **Three octal 14-bit serial DACs**, part "SMMP7610" (A700 for channels A/B on sheet "FE control A&B")
  [schematic]. The parts list has "DAC, OCTAL 14-BIT, SER ACCESS" ×3 [manual].
- Pins on A700: SDI = SDWA, CLK = `_SCKA_DAC`, `_LD` = `_TRDAC_AB`, `_RST` = `_RESET`, VREF = VREFDAC, supplies
  ±12VFE; SDO (pin 22) not used [schematic].
- Outputs of A700 [schematic]:

  | MP7610 out | Net |
  |---|---|
  | VO0 | IVGAIN_A |
  | VO1 | OF_A |
  | VO2 | VTH1_A |
  | VO3 | VTH2_A |
  | VO4 | IVGAIN_B |
  | VO5 | OF_B |
  | VO6 | VTH1_B |
  | VO7 | VTH2_B |

  All eight also go to test header TP602 through 10 kΩ [schematic].
- **Contradiction:** the theory chapter says "one precision DAC with an associated circular memory refreshes a
  multiple sample-and-hold system" [manual §4.2.2]. That is the 9374 design (MCL404 + SMDAC703, docs/09 §3.3).
  The 9615-3 schematic and parts list show three MP7610s instead. The firmware matches the MP7610 view: one
  24-bit frame per DAC channel, no refresh traffic [read]. Treat the "circular memory" text as stale.

## 2. Addresses (bit-serial)

| Device | Base | Strobe | Getter | Tag |
|---|---|---|---|---|
| DAC A/B | 0x3441_B000 | `_TRDAC_AB` | `c0078(0/1)` | [read][schematic] |
| DAC C/D | 0x3441_B400 | `_TRDAC_CD` | `c0078(2/3)` | [read][schematic] |
| DAC E | 0x3441_B800 | `_TRDAC_E` | `c0078(4)`, `c00e8` | [read][schematic] |

Decode: 74HCT138 A6524 Y7 (0x3441_B000) → 74HCT139 A6530 on BA10/BA11 → four strobes (the fourth,
0x3441_BC00, is `_TRCAL`, see ad9850.md) [schematic].

## 3. Frame [read: `CalDac14_hw_write` 0xaccac]

24 bits, MSB first, `ser_shift(base, write, flags 0x3A, &w, 24)`:

| Frame bits | Content |
|---|---|
| 23..18 | don't care (stale stack bits) |
| 17..14 | DAC address 1..8 (object +0x4C) |
| 13..0 | code (14 bit) |

- Flags 0x3A: lock, 24 data bits on `+0x100`, strobe `+0x200` (= `_LD`), end-of-frame access 0x3440_F000,
  unlock [read].
- Firmware address n drives output VO(n−1) [inferred from the net names vs the descriptor table].
- Write-on-change (shadow class); after a write, a settle time is registered and the acquisition waits for
  it (`TrDac_noteSettle` acd38 → `cad64`) [read].

## 4. Channel map — descriptor table 0x308B50 (0x1C bytes each) [read]

| DAC | addr 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| A/B 0x3441_B000 | FE gain A | FE offset A | TC trig level A | TC vali level A | FE gain B | FE offset B | TC trig level B | TC vali level B |
| C/D 0x3441_B400 | FE gain C | FE offset C | TC trig level C | TC vali level C | FE gain D | FE offset D | TC trig level D | TC vali level D |
| E 0x3441_B800 | CAL out ampl | DI cal signal | TC trig level E | TC vali level E | mst429 delay 0 | mst429 delay 1 | mst429 delay 2 | mst429 delay 3 |

| Channel group | Built by | Settle units | Nominal range (code 0 → 0x3FFF) | Tag |
|---|---|---|---|---|
| FE gain | `9230c` (desc), `CalDac14_ctor_from_desc` acb30 in `9693c` / `95450` | 0x32 (50) | +4 V → −4 V | [read] |
| FE offset | `92388` | 200 | +8 V → −8 V | [read] |
| TC trig / vali level | `92404` / `92480`, in `b6958` | 10 | +4 → −4 | [read] |
| CAL out ampl | `924fc`, `CalOut_ctor` 8fc58 | – | +4 → −4 | [read] |
| DI cal signal | `925e0` / `92824` | – | +4 → −4 | [read] |
| mst429 delay 0..3 | `92564`, used by `MST429_ctor` ad8e0 | 0x32 | +4 → −4 | [read] |

- Nominal conversion (display only): V = Vmax + code·(Vmin − Vmax)/16383 (`Dac_codeToVolts` ba604) [read].
- Real codes come from calibrated curves (docs/03 §1–§6) [read].

## 5. Code conventions

| Control | Code rule | Tag |
|---|---|---|
| FE gain | from the 17-point gain curve; DAC code = 0x3FFF − table code (8.4 … 118 div/V nominal) | [read] |
| FE offset | 5-point curve: code 0 = most positive (+1.3 V nominal at the HFE input × k) | [read] |
| Trigger level | nominal code = 8192 + 1000·level_div; unused comparator = 0x3FFF | [read] |
| CAL out ampl | curve "CAL BNC (volt)": 0 → −1 V, 0x2000 → 0, 0x3FFF → +1 V nominal | [read] |
| mst429 delay | Kst model from EEPROM records "9614-3 STd1..4" | [read] |
| DI cal signal | only the DAC object is built; no user traced | [read] / [open] |

## 6. Defaults

- No explicit power-on value is written by the constructors [read]. Each channel is written on its first
  commit.
- The MP7610 `_RST` pin is on `_RESET` [schematic]; the reset output level is [open].

## 7. Open questions

- MP7610 address coding (does address n really select VO(n−1)? does address 0 or 9..15 do anything?) [open].
- Role of "DI cal signal" [open].
- Whether the 6 don't-care bits must be 0 for the MP7610 [open]. A replacement should send 0.
