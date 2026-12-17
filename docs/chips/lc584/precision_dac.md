# Precision DACs — MP7610 octal 14-bit, strobes `_TRDAC_AB` / `_TRDAC_CD` / `_TRDAC_E`

Status: register reference, 2026-11-16; measured on the instrument 2026-12-13 (§6). Firmware 9.3.0. Tags:
**[read]**, **[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]**.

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

## 6. On the instrument [measured 2026-12-13]

- **The BA11..10 split is real.** With the whole address latched, DAC C/D (0x3441_B400) moves its own two
  records and the DDS (0x3441_BC00) takes its word. An address with BA11..10 = 0 selects DAC A/B [schematic], so
  software that latches BA16..12 only can't reach the other three.
- The 24-bit frame works with the six top bits at 0.
- Channel use, with the front ends in 4-channel mode (hsy425_inputsel.md §2.4):

  | DAC | Address | Moves record |
  |---|---|---|
  | A/B | 2 (FE offset A) | channel 1 |
  | A/B | 6 (FE offset B) | channel 3 |
  | C/D | 2 (FE offset C) | channel 2 |
  | C/D | 6 (FE offset D) | channel 4 |

  The record numbers are those of our software. Front end B has the channel 2 BNC (front_end.md §3.4).

- **FE offset:** −0.0228 ADC counts per step with the front end in its normal position (×1, ÷1), and +0.0227 in
  the calibration position. 0x1FFF is the middle. With the front-end word at 0 the DAC has no effect.
- **FE gain** (address 1 of A/B, front end A; the level is the DC step of the calibration signal):

  | Code | 0x0000 | 0x1000 | 0x1800 | 0x2000 |
  |---|---|---|---|---|
  | Step, ADC counts | 34 | 45 | 75 | 128 |

  A higher code gives more gain. The idle level moves with it: −3, −6, −15, −27 counts.
- **FE gain with a signal on the channel 1 BNC** (about 3 V square wave, ÷100, ×1; front_end.md §3.4):

  | Code | 0x0800 | 0x1000 | 0x1800 | 0x2000 |
  |---|---|---|---|---|
  | Step, ADC counts | 8.23 | 10.79 | 18.31 | 29.67 |
  | Against 0x1000 | 0.76 | 1 | 1.70 | 2.75 |

  - The ratios match the table above (0.76 at code 0x0000 there, 1.67, 2.84). So the gain DAC acts on the BNC
    signal and on the calibration signal alike.
  - At 0x1000 and ÷1 the sensitivity is about 2.8 mV per count, if the source gives 3.0 V. With the CAL signal
    as the reference it is 3.0 to 3.3 mV, different for each channel (front_end.md §3.4).
- **FE offset at ÷10:** −0.0228 counts per step, the same as at ÷1.
- **FE offset and FE gain in volts** (front end B, the channel 2 BNC, with the CAL signal; docs/12 §11.14)
  [measured 2026-12-14]:
  - Offset: −61.9 µV per step at the input of the hybrid, the same at every gain code and gain step. So
    ±0.507 V over the 14 bits. The counts per step follow the gain.
  - Gain at ×1, in divisions per volt at the input of the hybrid (32 counts are one division), and the offset
    code that puts 0 V on 0 counts:

    | Code | 0x0000 | 0x1000 | 0x1400 | 0x1800 | 0x1C00 | 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3FFF |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Div/V | 8.15 | 9.82 | 13.80 | 17.68 | 25.10 | 32.26 | 44.69 | 59.53 | 80.22 | 107.97 | 117.39 |
    | Zero code | 9126 | 9086 | 8993 | 8917 | 8878 | 8832 | 8811 | 8789 | 8774 | 8761 | 8754 |

  - The gain is flat below 0x0C00 and above 0x3400. Between 0x1000 and 0x3000 one code is 0.03 % of gain.
  - The curve of the original firmware (docs/03 §1.1) is 9 to 14 % higher from 0x2000 to 0x2C00, and within
    5.5 % elsewhere.
- **The same for front end C, the channel 3 BNC** (docs/12 §11.15) [measured 2026-12-14]:
  - Offset: −61.8 µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is 1.9 plain steps:** −1.87 counts against −0.98, at 16,000 counts per
    volt. So the top bit weighs about 0.9 step (56 µV) too much.
    - The 14 other steps from 0x1FF8 to 0x2007 are alike within the noise (sd 0.16 counts).
    - The zero of this channel lies at that carry (zero codes below). The other carries and the other
      channels are not measured [open].
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

    | Code | 0x0000 | 0x1000 | 0x1400 | 0x1800 | 0x1C00 | 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3FFF |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Div/V | 8.68 | 9.51 | 13.05 | 17.28 | 24.28 | 32.31 | 44.70 | 60.83 | 83.60 | 111.35 | 119.33 |
    | Zero code | 8188 | 8196 | 8205 | 8154 | 8143 | 8114 | 8118 | 8112 | 8119 | 8122 | 8123 |

  - Against front end B the gain is 6.4 % higher at 0x0000, 5.4 % lower at 0x1400 and 1.7 % higher at 0x3FFF.
    So each channel needs its own curve.
- **The same for front end D, the channel 4 BNC** (docs/12 §11.16) [measured 2026-12-14]:
  - Offset: −62.4 µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is a plain step here:** −0.106 counts against −0.114 (sd 0.012), at
    1,746 counts per volt. That is 0.93 of a plain step.
    - Read through ÷10 at ×5 with gain 0x1000, 32 passes. The zero of this channel lies about 623 steps under
      0x1FFF (zero codes below), so the gain of 2 mV/div puts these codes off the scale.
    - So the heavy top bit of front end C belongs to that one DAC, not to the type.
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

    | Code | 0x0000 | 0x1000 | 0x1400 | 0x1800 | 0x1C00 | 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3FFF |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Div/V | 8.88 | 10.38 | 14.41 | 18.72 | 26.38 | 34.09 | 47.36 | 62.73 | 86.62 | 112.29 | 119.16 |
    | Zero code | 7575 | 7594 | 7583 | 7553 | 7578 | 7568 | 7557 | 7543 | 7557 | 7564 | 7566 |

  - Against front end B the gain is +8.9 % at 0x0000, +4.4 % at 0x1400 and +1.5 % at 0x3FFF. Against front
    end C it is +2.3 %, +10.4 % and −0.1 %.
- **The same for front end A, the channel 1 BNC** (docs/12 §11.17) [measured 2026-12-14]:
  - Offset: −62.5 µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is 1.48 plain steps here:** −0.285 counts against −0.192 (sd 0.018),
    at 3,112 counts per volt.
    - Read through ÷10 at ×5 with gain 0x1800, 32 passes.
    - So three DACs of the type have three weights of that bit: 1.9 (front end C), 1.48 (A) and 0.93 (D)
      plain steps. Here the excess is 30 µV at the input of the hybrid.
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

    | Code | 0x0000 | 0x1000 | 0x1400 | 0x1800 | 0x1C00 | 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3FFF |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Div/V | 8.49 | 11.38 | 15.09 | 19.00 | 26.05 | 32.66 | 43.56 | 57.36 | 72.89 | 99.34 | 117.76 |
    | Zero code | 8033 | 7951 | 7842 | 7815 | 7820 | 7803 | 7818 | 7823 | 7825 | 7830 | 7827 |

  - Against front end B the gain is +4.1 % at 0x0000, +9.4 % at 0x1400 and +0.3 % at 0x3FFF. Against front
    end C it is −2.2 %, +15.7 % and −1.3 %, against front end D −4.4 %, +4.7 % and −1.2 %.
  - The largest differences between two front ends are here: +19.7 % against C at 0x1000 and −15.9 % against
    D at 0x2C00.
- **DAC E address 1 sets the high level of the CAL BNC.** Seen with a cable from the CAL BNC to the channel 2
  BNC, front end at ÷10, gain DAC 0x1000; level above the low level of the BNC:

  | Code | 0x0000 to 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3800 | 0x3FFF |
  |---|---|---|---|---|---|---|---|
  | ADC counts | 0 | 3.80 | 7.88 | 11.81 | 15.98 | 23.75 | 31.92 |

  - 0.0039 counts per step above 0x2000. The same in the "vcc level" mode and as the top of the square wave
    (calosc_beep.md §5).
  - 0x3FFF is about 0.89 V into 1 MΩ, with the sensitivity found on channel 1 (27.9 mV per count at ÷10, if
    that source gives 3.0 V). The nominal value is +1 V (§5).
  - **The user's second scope gives 1.00 V at 0x3FFF.** So the DAC follows the nominal curve above 0x2000:
    0.122 mV per step. The 0.89 V came from a scale that was 12 % off (docs/12 §11.8).
  - Codes below 0x2000 give 0 V, not the negative level of the nominal curve.
  - **Levels against the 1.000 V of 0x3FFF** (ratios of steps, docs/12 §11.14) [measured 2026-12-14]:

    | Code | 0x2052 | 0x20CD | 0x2199 | 0x2333 | 0x2800 | 0x2FFF |
    |---|---|---|---|---|---|---|
    | Level, mV | 10.130 | 25.098 | 49.965 | 100.206 | 250.55 | 500.86 |
    | Against the line, % | +0.93 | +0.18 | +0.02 | +0.20 | +0.20 | +0.18 |

    - The line runs from zero at code 8191.8 to 1.000 V at 0x3FFF: 0.12208 mV per code.
    - So the slope is 0.2 % over that line below 0.5 V, and under it by as much from 0.5 V to 1 V. The step
      into 0x3000 is normal, so it is not the weight of bit 12. The cause is [open].
    - Bit 9 weighs about 1.3 codes too much.
    - After a change of the code the level creeps: the step is 0.1 % off after 1 s, 0.05 % after 2 s and
      settled after 4 s.
    - The low level of the BNC is 0.36 mV lower while the code is above 0x2000.
  - After `_RESET` the BNC is at 0 V. Our software doesn't write this DAC in `lc584_init()`.
  - So the frames to DAC E arrive. The internal calibration signal doesn't change with this DAC.
- **DAC E address 2** ("DI cal signal") at 0x0000, 0x2000 and 0x3FFF changes no record, with calibrator bit 4
  clear [open].
- Our software: `lc584_dac()`, `LC584_SER_DAC(k)`, `LDAC_GAIN(k)`, `LDAC_OFFSET(k)`; `lc584_init()` writes gain
  0x1000 and offset 0x1FFF. Shell: `lc584 gain`, `lc584 offset`, `lc584 dac`.

## 7. Defaults

- No explicit power-on value is written by the constructors [read]. Each channel is written on its first
  commit.
- The MP7610 `_RST` pin is on `_RESET` [schematic]; the reset output level is [open].

## 8. Open questions

- MP7610 address coding (does address n really select VO(n−1)? does address 0 or 9..15 do anything?) [open].
  Addresses 1, 2, 5 and 6 act as the table of §4 says [measured].
- Role of "DI cal signal" [open].
- Why the CAL level (DAC E address 1) bends by 0.2 % between 0.5 V and 1 V (§6) [open].
- The FE offset DACs: the step into 0x2000 is 1.9 plain steps on front end C, 1.48 on A and 0.93 on D
  (§6). The other carries, and front end B [open].
- Whether the 6 don't-care bits must be 0 for the MP7610 [open]. A replacement should send 0.
