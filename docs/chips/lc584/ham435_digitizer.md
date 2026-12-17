# HAM435 (MSH437 + MAD422) digitizer trims — DI gain, DI offset, DI delay

Status: register reference, 2026-11-16; measured on the instrument 2026-12-13 (§2.3, §3.1). Firmware 9.3.0. Tags:
**[read]**, **[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]**.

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

### 2.3 On the instrument [measured 2026-12-13]

- Before the first write the four ADCs of a channel sit at four different levels (channel A: 9, −24, −4, −17
  counts). With all eight fields at 0x200 they come together: 1.1, 0.9, 1.5, 0.4. The other channels are within
  ±3 counts too.
- **Offset** (ADC a of channel A, raw record):

  | Code | 0x000 | 0x080 | 0x100 | 0x180 | 0x200 | 0x280 | 0x300 | 0x380 | 0x3FF |
  |---|---|---|---|---|---|---|---|---|---|
  | Level, counts | −31.3 | −23.8 | −15.8 | −7.5 | 0.4 | 8.4 | 16.3 | 23.9 | 31.6 |

  - 0.0615 counts per step, linear. 0x100 is 16 counts from the middle, as the nominal curve says (4096 adc16).
  - The raw record goes down for a code below 0x200. The nominal curve gives +4096 there, so it states the
    correction, not the raw effect [inferred].
- **Gain** (the same ADC, on a level of −15.8 counts): ×0.84 at 0x000, ×0.91 at 0x100, ×1.11 at 0x300, ×1.21 at
  0x3FF. That fits the nominal curve as 1/gain.
- **Field to sample:** in an `lc584 acq` record the fields a, b, c, d move sample 3, 0, 1, 2 of every four. So
  the ADCs sample in the order a, b, c, d, and the record starts on ADC b.
- **Frame to record:** frame k (`_TRAD_A` + k) moves record channel k + 1 and no other.
- With the calibration square wave and all fields at 0x200, the four ADCs of a channel agree within 1 to 3.5
  counts on a swing of 100 to 120 (docs/12 §11.4). The calibration has that much to trim.
- **Trims found for record 3 at 100 MS/s** [measured 2026-12-14], on a step of 157 counts from the CAL BNC
  (docs/12 §11.14): gain a, b, c, d = 0x1E3, 0x22D, 0x1F6, 0x1FF; offset = 0x1FA, 0x208, 0x203, 0x1F9.
  - Before, with all fields at 0x200: the four steps 2.4 % apart, the middles of the step 0.99 counts apart.
    After: 0.03 % and 0.04 counts.
  - Three passes with the slopes above. A second run gave the same codes within one step.
- **Trims found for record 2 at 100 MS/s** [measured 2026-12-14], on a step of 152 counts (docs/12 §11.15):
  gain a, b, c, d = 0x1FC, 0x222, 0x1FB, 0x1EC; offset = 0x211, 0x1EC, 0x201, 0x201.
  - Before, with all fields at 0x200: the four steps 1.8 % apart, the middles of the step 2.41 counts apart.
    After: 0.02 % and 0.16 counts.
  - On the steps of 156 to 163 counts of the volt settings the four are 0.08 to 0.13 % apart: ADCs a and c
    about 0.05 % over the mean, b and d as much under it. Record 3 has 0.02 to 0.04 % there. The cause is
    the size of the step (below) [inferred].
- **Trims found for record 4 at 100 MS/s** [measured 2026-12-14], on a step of 166 counts (docs/12 §11.16):
  gain a, b, c, d = 0x1F7, 0x205, 0x1F5, 0x214; offset = 0x203, 0x210, 0x209, 0x1E4.
  - Before, with all fields at 0x200: the four steps 1.1 % apart, the middles of the step 2.68 counts apart.
    After: 0.02 % and 0.05 counts.
  - On the steps of about 160 counts of the volt settings the four are 0.11 to 0.12 % apart.
- **Trims found for record 1 at 100 MS/s** [measured 2026-12-14], on a step of 160 counts (docs/12 §11.17):
  gain a, b, c, d = 0x1FF, 0x203, 0x204, 0x1FC; offset = 0x20D, 0x1FF, 0x200, 0x1F5.
  - Before, with all fields at 0x200: the four steps 0.3 % apart, the middles of the step 1.55 counts apart.
    After: 0.03 % and 0.03 counts.
  - In the volt settings from 5 mV to 200 mV/div the four are 0.02 to 0.03 % apart: the steps there have
    the size that the trims were found on (below).
- **The trims make the four ADCs equal only on the size of step that they were found on** [measured
  2026-12-14 on record 4] (`adcstep.py`, docs/12 §11.16). Each ADC against the mean of the four, in %, with
  steps of 136 to 184 counts round the middle of the scale (÷1, ×1, gain 0x1000):

  | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
  |---|---|---|---|---|---|---|---|---|
  | ADC a | −0.25 | −0.25 | −0.16 | −0.06 | 0.00 | +0.02 | +0.02 | −0.02 |
  | b | +0.04 | +0.10 | +0.10 | +0.05 | −0.01 | −0.02 | −0.06 | −0.07 |
  | c | +0.22 | +0.17 | +0.09 | +0.02 | 0.00 | −0.01 | 0.00 | +0.04 |
  | d | −0.01 | −0.01 | −0.02 | −0.01 | 0.00 | +0.01 | +0.04 | +0.06 |
  | Spread | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |
  | Spread at 100 mV/div | 0.47 | 0.42 | 0.25 | 0.10 | 0.02 | 0.06 | 0.10 | 0.12 |

  - The last row is the same test through ÷10 with gain 0x2D9C. All figures agree within 0.01 %. So the
    size of the step in counts sets the difference, not the gain.
  - So each ADC has its own curve over the scale. ADC a reads 0.34 counts short on a step between levels
    of ±68, and right on ±83. A third of a count is what the non-linearity of an 8-bit converter may be.
    Gain and offset trims cannot take it out [inferred].
  - Records 2 and 3 fit. Record 2 was trimmed on 152 counts and has 0.1 % on the steps of the settings.
    Record 3 was trimmed on 157 counts and has 0.02 to 0.04 % [inferred; they were not put through this
    test].
  - **Record 1, with trims found on a step of 160 counts, has its least spread at 160 counts** [measured
    2026-12-14] (docs/12 §11.17). The same test, the spread of the four ADCs in %:

    | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
    |---|---|---|---|---|---|---|---|---|
    | Record 1, trims found on 160 | 0.27 | 0.17 | 0.10 | 0.03 | 0.06 | 0.08 | 0.22 | 0.43 |
    | Record 4, trims found on 166 | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |

    - So the place of the least follows the step of the trims. Trims found on 160 counts bring the four
      together in the volt settings, where the calibration reads steps of 155 to 165 counts.
    - Away from that step the curves show on record 1 as well: on a step of 184 counts ADC d reads 0.49
      counts less than the mean of the four.
    - `fecal.py --trim160` sets that step. On record 1 the plain run would have taken 160.65 counts, so
      the option changed little there.
  - Records 2, 3 and 4 with trims found on 160 counts are [open]. Each needs the CAL cable on its BNC.
- **The ADCs have a pattern that repeats every 8 counts** [measured 2026-12-14]. A step of 160 to 200 counts
  reads up to ±0.1 % differently when its two ends move by a few counts. Places 8 counts apart read alike.
  - Each of the four ADCs has its own pattern: ADC d of record 3 moves from +0.15 to −0.19 %.
  - The mean over four places 2 counts apart is within 0.01 % of the mean over 16 places.
  - Along the range a step of 20 counts changes by −2.3 to +1.6 % (0.4 counts) with its place.
- **At 2 GS/s an alternating offset comes on top** (all fields still 0x200, docs/12 §11.11): 1.1 to 1.5 counts,
  plus on samples 0 and 2 of every four in records 1 and 3, minus in records 2 and 4. The four ADCs of record 1
  are then 3.7 counts apart, against 1.0 to 1.5 up to 1 GS/s. So the offset fields need their own values at
  this rate. The cause is [open].
- Our software: `lc584_di_trim()`, `lc584_di_delay()` in `sw/model/lc584.c`; `lc584_init()` writes 0x200 and 90.
  Shell: `lc584 trim`, `lc584 delay`.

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
- All 16 were written with 90 [measured 2026-12-13]. At 100 MS/s nothing shows in the records.
- **At 2 GS/s the sampling times of the four ADCs show** (calibration square wave, docs/12 §11.11): samples 0
  and 2 of every four (ADCs b, d) are 10 to 40 ps late, samples 1 and 3 (ADCs c, a) as much early, in all four
  records. That is well inside the range of the curve below [measured, a rough first-order fit].
- The DACs were moved later the same day: the frame and the sub-addresses are right, see §3.1 [measured].
- Nominal curve: codes 0, 30, 60, 90, 114, 137, 160, 190, 222, 255 → −150 … +300 ps; one curve set per
  interleave mode "no", "2c", "4c" [read: docs/03 §1.1].

### 3.1 On the instrument [measured 2026-12-13, docs/12 §11.12]

- Measured at N = 1 with ENPP 1 (each digitizer at 2 GS/s): the phase of a 30.65 MHz line, for each ADC alone.
- **Map:** channel A, B, C, D of the table is digitizer 1, 2, 3, 4, with the records 1, 2, 3, 4 (`lc584 delay`
  channel 1 to 4). Sub-address a, b, c, d (`lc584 delay` ADC 0 to 3) is sample 3, 0, 1, 2 of every four in the
  record. These are the ADCs of the gain and offset fields a, b, c, d (§2.3).
- **One DAC moves one ADC:** +158 to +169 ps for code 90 → 160, all other ADCs within 6 ps. A larger code
  samples later.
- **Curve**, mean of the 16 DACs, ps against code 90:

  | Code | 0 | 30 | 60 | 90 | 114 | 137 | 160 | 190 | 222 | 255 |
  |---|---|---|---|---|---|---|---|---|---|---|
  | Measured | −112 | −101 | −66 | 0 | +56 | +111 | +164 | +222 | +274 | +305 |
  | Nominal | −150 | −100 | −50 | 0 | +41 | +83.5 | +125 | +180 | +240 | +300 |

  - The 16 DACs agree within 8 to 14 ps at every code. The slope is 2.2 to 2.4 ps per code from 60 to 160.
- **Codes for 8 GS/s** (N = 1, ENPP 1; records 1 to 4 at 0, −250, +125, −125 ps). ADC 0 to 3 of channel 1 to
  4, decimal: 62 49 61 45 | 77 56 74 49 | 104 85 103 87 | 126 101 122 102. The 16 ADCs are then within 3 ps
  of their targets (1.3 ps rms). With all codes at 90 they are 55 ps rms off.
- **Codes for 4 GS/s** (N = 1, ENPP 2; targets 0, −500, +250, −250 ps): 93 75 92 74 | 103 78 104 75 |
  103 81 105 85 | 93 80 91 81. Within 4 ps (1.3 to 1.7 ps rms); 26 ps rms with all at 90.
- The sets were found with front end A and the internal square wave. The 8 GS/s set holds within 4 ps with
  front end B and within 10 ps with front end D, and for a signal through the channel 2 BNC.
- They are in a host script only; `lc584 init` writes 90 to all 16.

## 4. Tester alias (4963-32 only)

- When Ser_SDRPS bit 5 says "4963-32 tester", `Tester4963_ctor` 0x8a144 adds "4963 HAD/HAM" registers at
  0x3440_8000, 8800, 8C00, 9000, 9400, 9C00, A000 [read].
- These overlap the `_TRAD_A.._C` strobes. A6524 does not decode BA10/BA11, so on a normal board 0x3440_8800
  would alias `_TRAD_A` [inferred]. A replacement must never create them on a scope.

## 5. Open questions

- Physical location of the 10-bit gain/offset trims, and why the order is a, d, b, c [open].
- The curve of each ADC over the scale (§2.3): record 1 has trims found on a step of 160 counts. The same
  for records 2 to 4, and a table for each ADC for signals of other sizes, are [open].
- Which digitizers the firmware delays for 8 GS/s, and its delay targets for each interleave mode [open]. The
  map of the DACs to the ADCs is measured (§3.1).
- The "DI cal signal" DAC (precision DAC E, address 2) — whether it feeds these ADCs [open].
