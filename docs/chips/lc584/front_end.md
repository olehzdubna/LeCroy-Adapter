# Front end — HFE444 / HFE428 hybrid (MFE437), strobes `_TRFE_A.._D`

Status: register reference, 2026-11-16; 24-bit frame measured on the instrument 2026-12-13 (§3.4). Firmware 9.3.0.
Tags: **[read]**, **[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]**.

## 1. The parts

- **HFE444** "HYBRID DSO FRONT END 1GHZ", 4 per board [manual: parts list]. Amplitude normalisation, fine
  gain, 25/200 MHz BWL [manual §4.2.2].
- The 9615-3 front-end sheets draw the hybrid as **HFE428** (A1007), first device of the serial chain
  [schematic, docs/05 §2.2]. The manual uses both names.
- **MFE437**: listed in docs/00 as part of the front end. No register, pin or text of it was found in the
  manual text, the parts list or the firmware [open]. It is probably the monolithic die inside the hybrid,
  like MSH437 inside HAM435 [inferred]. Nothing in software addresses it separately.
- Discrete parts per channel: relays RL1000..RL1006, 74HC594 ×2 (A1010, A1011), ULN2003 drivers, MAX549
  overload DAC (A1009, max549.md) [schematic].
- 93xx counterparts: HFE419 (9374), MFE409 (9304/9314) — `93xx_counterparts.md`.

## 2. Addresses and board types

| Item | Value | Tag |
|---|---|---|
| Strobe | `_TRFE_A.._D` = 0x3441_0000 + ch·0x1000 (getter `hw_ser_TRFE_ch` bff80) | [read][schematic] |
| Decode | 74HCT138 A6503, A = BA12..14, E1 = `_STRA`, /E2 = BA15, E3 = BA16 | [schematic] |
| Access | write only, flags 0x3A (data on +0x100, strobe +0x200, end 0x3440_F000) | [read] |

The firmware builds a different front-end object per board type (`Channel_ctor` 0x97fac) [read]:

| Board type (EEPROM) | Object | Frame | Range table |
|---|---|---|---|
| 1 = 9614-3, 3 = 9616-3 | `FUN_00095450` → `FeChannelOld_ctor` 94b34 | **24 bit** (`FeChainOld_write24` 94c5c) | 0x95964, 1 table (`94920`) |
| 2 = 9615-3 | `FeChannel9615_ctor` 9693c → `9648c` | **40 bit** (`FeChain_write40` 96604) | 0x97C1C (50 Ω) / 0x97BF4 (1 MΩ) (`9682c`) |

**The user's LC584 has a 9614-3 board** [measured: docs/02 §3]. So it uses the **24-bit** frame (§3).
The S9615-3 schematic we have matches the 40-bit frame (§4). The 9614-3 schematic is not available [open].

Note: the function at 0x94920 is named `FeRangeTable9615_ctor` in the decompile, and docs/03 §3.5 says table
0x95964 is the 9615 one. The code says the opposite: `989dc` uses `9682c` for type 2 and 0x94920 / 0x95964
for every other type [read].

## 3. 24-bit frame (9614-3 / 9616-3) [read: 94b34, 94c5c, 94e70, 94cd8, 94fa0, 95288]

Two register objects per channel:

| Object | Name | Width | Class |
|---|---|---|---|
| `94e70` | `FE ctrl<ch>` | 20 | write reg, vtable 0x959ec; hw write → 94c5c |
| `94cd8` | `TFE output<ch>` | 4 | write reg, vtable 0x959a4; hw write → 94c5c |

Frame: `word = (ctrl_left >> 4) | out_left`, top 24 bits shifted MSB first = **[out3..0][ctrl19..0]**.
The request (or manual-override) values are sent, not the "loaded" copy [read].

### 3.1 Bit map

Frame bit = position in the 24-bit word (23 = first bit sent). Names in the last column come from the 9374
HFE419 register, which has the same layout (docs/09 §3.3) [inferred]; the code columns are [read].

| Frame bit | Field | Set from (FE state, `94fa0`) | Values | 9374 name [inferred] |
|---|---|---|---|---|
| 23 | out3 | never set | 0 | – |
| 22 | out2 | routing mode bit 1 (`956a0` → `94df0`) | | ENC (S/H 2 output) |
| 21 | out1 | trigger pick-off (`95604` → `94ddc`, vt slot of 9615 `96e8c`) | 1 = channel used as trigger source | ENB (comparator output) |
| 20 | out0 | routing mode bit 0 (`956a0` → `94dc8`) | | ENA (S/H 1 output) |
| 19:18 | ctrl19:18 | gain step +0x1C, table 0x95A48 | x1 = 00, x2 = 01, x5 = 10 | G1 G0 |
| 17:16 | ctrl17:16 | BWL +0x1A, table 0x95A38 | full = 00, 200 MHz = 01, 25 MHz = 10 | BWL1 BWL0 |
| 15 | ctrl15 | not set | 0 | RSH |
| 14:13 | ctrl14:13 | 50 Ω attenuator index +0x18, table 0x95A4E | ÷1 = 10, ÷10 = 01, 1 MΩ mode (index 4) = 11, index 2/3 = 00 | :1LZ :10LZ |
| 12:11 | ctrl12:11 | 1 MΩ attenuator index +0x19, table 0x95A5A | ÷1 = 10, ÷10 = 11, ÷100 = 01 | :100HZ :10HZ |
| 10 | ctrl10 | coupling +0x1B, table 0x95A42 | GND = 1, AC = 0, DC = 1 | DC |
| 9 | ctrl9 | (+8 == 0) | 1 in 1 MΩ mode | HZ |
| 8 | ctrl8 | impedance +0, table 0x95A3E | 1 in 50 Ω mode | LZ |
| 7:3 | ctrl7:3 | not set | 0 | – |
| 2 | ctrl2 | transient bit in the relay sequence (§3.2) | | – [open] |
| 1 | ctrl1 | (+4 != 0) = 1 MΩ amplifier clamped (50 Ω or GND) | | VOFF3? [open] |
| 0 | ctrl0 | offset range +0x29, table 0x95A34 | 1 = `_Offset_Div` (low range) | :1VOFF [inferred] |

FE state fields (`FeState_selectRange` 98c24, `FeState_clamp1M` 98d00, `FeState_normal` 98e24) [read]:
+0 impedance (0 = 50 Ω), +4 clamp, +8 = 1 in 50 Ω, +0x18 50 Ω attenuator index (4 in 1 MΩ mode),
+0x19 1 MΩ attenuator index, +0x1A BWL, +0x1B coupling (0 GND, 1 AC, 2 DC), +0x1C gain step, +0x29 offset range.

Routing mode → out0/out2 [read: `956a0`]: 0 → none, 1 → out0, 2 → out2, 3 → both.

### 3.2 Relay sequencing (pre-write hook `95288`) [read]

- Clamp turning on (ctrl1 0 → 1):
  1. write the new word with ctrl2 = ctrl1 = 0;
  2. wait 5000 (0x160 units, µs);
  3. write with ctrl2 = 1; wait 1;
  4. commit the final word with ctrl1 = 1.
- Clamp turning off (ctrl1 1 → 0):
  1. write the old word with ctrl2 = 1, ctrl1 = 0, ctrl12:11 = 01; wait 1000;
  2. write again with ctrl2 = 0; wait 1000;
  3. commit the final word with ctrl2 = 0.
- Settle times (`9512c`): any change of ctrl14:13, 12:11, 10, 9, 8 adds `DAT_00308eb4`; a change of
  ctrl10 adds `DAT_00308eb8` (and `…ebc` on DC → AC) [read].

### 3.3 9614 range table 0x95964 (V/div at the BNC) [read]

| V/div below | Gain step | Offset range | Attenuator index |
|---|---|---|---|
| 5 mV | x5 | low | 0 (÷1) |
| 10 mV | x2 | high | 0 |
| 100 mV | x1 | high | 0 |
| 0.999 V | x1 | high | 1 (÷10) |
| 10 V | x1 | high | 2 (÷100, 1 MΩ only) |

Nominal attenuator factors 0x9598C: 1, 10, 100; replaced by EEPROM values "50Ω/10", "1MΩ/10", "1MΩ/100"
(record "9614-3 A..D", pcd8584_eeprom.md) [read].

### 3.4 On the instrument [measured 2026-12-13]

Words used (out0 on frames 0 and 2, out2 on frames 1 and 3, as the 4-channel routing of hsy425_inputsel.md):

| Word | Fields | State |
|---|---|---|
| 0x000000 | – | after `_RESET`: outputs off; the offset DAC doesn't reach the record |
| 0x107600 / 0x407600 | ctrl14:13 = 11, 12:11 = 10, DC, ctrl9 | normal: 1 MΩ path, DC, ÷1, ×1, full bandwidth |
| 0x107402 / 0x407402 | the same with ctrl9 off and ctrl1 on | calibration position: amplifier clamped |

- Frame k reaches record channel 1, 3, 2, 4 for k = 0, 1, 2, 3 (hsy425_inputsel.md §2.4). That is the
  four-channel routing; with other path words a frame fills two or four records (hsy425_inputsel.md §2.5).
- Both outputs on (routing mode 3) lower the level by 0.3 %.
- **Relay order:** both sequences of §3.2 were run on all four front ends, with waits of 5 ms and 1 ms or longer.
  The levels came back to the same values each time.
- **Offset DAC:** −0.0228 counts per step in the normal position, +0.0227 in the calibration position. The sign
  changes with the position.
- **Gain DAC:** a higher code gives more gain (precision_dac.md §6).
- **Calibration square wave** (ad9850.md, calosc_beep.md), seen on frame 0 at 1 MHz:

  | Change from the normal word | Signal in the record |
  |---|---|
  | none | 105 counts at the rising edge |
  | 1 MΩ attenuator ÷10 or ÷100 (ctrl12:11) | the same |
  | AC (ctrl10 = 0) | the same |
  | ctrl14:13 = 10 | the same |
  | ctrl14:13 = 01 or 00 | 115 counts |
  | ctrl9 = 0 | 112 counts |
  | calibration position 0x107402 | 112 counts |
  | calibration position, 200 MHz or 25 MHz limit (ctrl17:16) | the same; rounder edges at 25 MHz |
  | outputs off (out0 = 0) | none |

  - So the signal doesn't pass the input attenuator or the coupling relay. It enters inside the front end, and
    the hybrid's output switch is behind that point. The exact point is [open].
  - No word made it disappear with the outputs on.
- **Signal on the channel 1 BNC:** a square wave of about 3 V and 1 kHz from a generator. Gain DAC 0x1000, offset
  DAC 0x1FFF, 100 MS/s. Levels of record channel 1 in ADC counts:

  | Word, frame 0 | Setting | Low | High | Step |
  |---|---|---|---|---|
  | 0x107600 | ÷1, DC | −6 | over range (+127) | – |
  | 0x107E00 | ÷10, DC | −5.81 | 101.69 | 107.50 |
  | 0x106E00 | ÷100, DC | −5.72 | 5.08 | 10.80 |
  | 0x146E00 | ÷100, ×2 | −11.75 | 10.59 | 22.35 |
  | 0x186E00 | ÷100, ×5 | −38.85 | 17.47 | 56.32 |
  | 0x107A00 | ÷10, AC | −59.62 | 48.29 | 107.91 |
  | 0x107402 | calibration position | – | – | none (mean −8.3) |

  - **The channel 1 BNC is on frame 0, and the normal word connects it.** Records 2 to 4 don't change.
  - Attenuator: ÷10 to ÷100 is a factor of 9.95. So ctrl12:11 = 10, 11, 01 are ÷1, ÷10, ÷100, as read.
  - Gain steps: ×2 gives 2.07 and ×5 gives 5.21. The idle level moves with the step: −5.7, −11.8, −38.9 counts.
    - These ratios are from a step of 11 counts, so they are good to a few percent. Channel 2 gives 1.984 and
      5.125 with steps of 160 counts (below).
  - Sensitivity at ÷1, ×1 with gain DAC 0x1000: about 2.8 mV per count, if the source gives 3.0 V. The CAL
    signal gives a better scale (below).
  - AC coupling (ctrl10 = 0) centres the square wave on the idle level: mean −5.74.
  - Offset DAC 0x2833 at ÷10 moves it by −47.8 counts: −0.0228 counts per step, the same as at ÷1. So the offset
    is added behind the attenuator.
  - Calibration position: the signal is gone from the record. The normal word brings it back.
  - A record of 100,000 samples shows a low time of 500.73 µs and a high time of 49.92 % of the record.
  - The 200 MHz and 25 MHz limits show no difference here: the edges of this source take several µs. Not a test
    of the limit.
- **Not tried:** ctrl0 and ctrl15. ctrl8 (50 Ω) with the overload watch: docs/12 §11.41.
- **Signal on the channel 2 BNC:** the CAL BNC through a cable, a 1 kHz square wave from 0 V up (calosc_beep.md
  §5).
  - **The channel 2 BNC is on frame 1, and the normal word 0x407600 connects it.** The signal is in record
    channel 3 and in no other record.
  - At ÷10 (0x407E00) and amplitude code 0x3FFF: low 17.7, high 49.7, step 32.0 counts. At ÷1 the square wave
    of code 0x3000 is over range.
  - So the frames follow the BNC numbers for channels 1 and 2, and the record numbers 2 and 3 of our software
    are swapped against the BNCs (hsy425_inputsel.md §2.4).
  - With calibrator bit 4 set a BNC signal shrinks in its record (calosc_beep.md §5) [open].
- **The channel 3 BNC is on frame 2.** The same CAL signal on it is in record channel 2 only: step 30.7 counts
  at ÷10 (0x107E00) (docs/12 §11.7).
- **The channel 4 BNC is on frame 3.** The CAL signal on it is in record channel 4 only: step 33.65 counts at
  ÷10 (0x407E00) (docs/12 §11.8).
- **Volt scale at ÷10, ×1, gain DAC 0x1000.** The CAL signal is 1.00 V by the user's second scope. It gives
  31.92, 30.68 and 33.65 counts on the BNCs of channels 2, 3 and 4: 31.3, 32.6 and 29.7 mV per count.
  - The gains of these three differ by up to 10 %. Channel 1 gives 36.9 counts there by its gain curve
    (below): 27.1 mV per count, 10 to 20 % more gain than the others. All four channels have measured
    gain codes (below).
  - So the generator on channel 1 (107.5 counts, above) gave about 2.9 V [inferred].
  - At ÷1 one count is then about 3.0 to 3.3 mV [inferred].
- **Gain calibration of channel 2 with the CAL signal [measured 2026-12-14]** (docs/12 §11.14). Steps between
  the two steady levels of the CAL BNC, most of them 160 counts high; 32 counts are one division.
  - Attenuators: ÷10 = 9.853 and ÷100 = 97.05 (÷100 against ÷10: 9.850). Each is good to about 0.03 %.
  - Gain steps: ×2 = 1.984 and ×5 = 5.125 of ×1, the same at every gain code.
  - Gain DAC at ×1: 8.15 divisions per volt at 0x0000 to 117.4 at 0x3FFF, at the input of the hybrid. It acts
    between 0x0C00 and 0x3400 (precision_dac.md §6).
  - Offset DAC: −61.9 µV per step at the input of the hybrid, so ±0.507 V. That is the nominal low range
    (0.511 V), with ctrl0 = 0 in our words. §3.1 reads ctrl0 = 1 as the low range; the sense of the bit is
    [open].
  - The amplifier has 33 mV of its own offset. So the offset code for 0 V on 0 counts is 8754 to 9126, not
    0x1FFF.
  - **Gain codes for 32 counts per division**, with the paths of §3.3:

    | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
    |---|---|---|---|---|---|---|
    | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
    | Gain code | 0x2E50 | 0x2ECD | 0x2EAA | 0x254E | 0x1984 | 0x2E72 |

    | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
    |---|---|---|---|---|---|---|
    | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
    | Gain code | 0x251F | 0x195A | 0x2E3D | 0x24F0 | 0x192E | 0x0FDE |

  - Each code was tuned on a step of about 160 counts, read at four places. A second pass through every usable
    attenuator position and CAL level agrees within 0.1 % (rms 0.04 %, 20 readings).
  - **The ÷10 path has a tail:** a step is 0.5 % short from 5 to 20 µs after the edge, 0.1 % short up to 50 µs
    and right after that. Through ÷1 there is none. So the compensation of the ÷10 divider is a little off
    [inferred].
  - Noise at the highest gain (×5, gain DAC 0x3000): 4.4 counts rms at ÷1 with the CAL cable on (0.25 mV),
    with lines at 12, 20, 24, 28 and 40 MHz from the cable. At ÷10 it is 3.1 counts: about 0.17 mV at the
    input of the hybrid, the amplifier alone.
  - The gain is 0.4 % high 5 minutes after power-on and settles in about 22 minutes.
- **Gain calibration of channel 3 with the CAL signal [measured 2026-12-14]** (docs/12 §11.15). The same
  method.
  - Attenuators: ÷10 = 9.848 and ÷100 = 97.17 (÷100 against ÷10: 9.867). Against channel 2: −0.05 % and
    +0.12 %.
  - Gain steps: ×2 = 2.039 and ×5 = 5.291 of ×1. That is 2.8 and 3.2 % more than on channel 2.
  - Gain DAC at ×1: 8.68 divisions per volt at 0x0000 to 119.3 at 0x3FFF. Against channel 2 the curve runs
    from −5.4 % (0x1400) to +6.6 % (0x0400).
  - Offset DAC: −61.8 µV per step. The amplifier has −5 mV of its own offset. So the offset code for 0 V on 0
    counts is 8112 to 8205, next to 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is 1.9 plain steps (precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

    | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
    |---|---|---|---|---|---|---|
    | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
    | Gain code | 0x2D66 | 0x2DDC | 0x2E1C | 0x253F | 0x19F1 | 0x2DE8 |

    | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
    |---|---|---|---|---|---|---|
    | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
    | Gain code | 0x2511 | 0x19C4 | 0x2DB8 | 0x24EA | 0x199B | 0x1078 |

  - The second pass agrees within 0.12 % (rms 0.06 %, 20 readings). The codes of 2 mV and 1 V/div are about 3
    codes off (0.1 %). They were not tuned again.
  - The codes differ from those of channel 2 by −241 to +154. One code is 0.03 %, so that is up to 7 % in
    gain.
  - **This ÷10 path has no tail.** ÷1 and ÷10 both show a small excess instead: 0.15 to 0.28 % from 5 to 20 µs
    after the edge.
  - Noise at 2 mV/div (×5, gain DAC 0x2D66): 4.6 counts rms at ÷1 with the CAL cable on (0.29 mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is 3.0 counts (0.19 mV).
  - The ÷1 and ÷10 readings of one gain code agree within 0.01 % on average here. On channel 2 the ÷1 reading
    is 0.05 % under the other, on channel 4 0.05 % over it (below).
- **Gain calibration of channel 4 with the CAL signal [measured 2026-12-14]** (docs/12 §11.16). The same
  method.
  - Attenuators: ÷10 = 9.852 and ÷100 = 97.07 (÷100 against ÷10: 9.853). Both lie between those of
    channels 2 and 3.
  - Gain steps: ×2 = 2.025 and ×5 = 5.262 of ×1, between those of the other two as well.
  - Gain DAC at ×1: 8.88 divisions per volt at 0x0000 to 119.2 at 0x3FFF. That is +1.5 to +8.9 % against
    channel 2 and −0.1 to +10.4 % against channel 3.
  - Offset DAC: −62.4 µV per step. The amplifier has −39.5 mV of its own offset. So the offset code for 0 V
    on 0 counts is 7543 to 7594, about 623 steps under 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is a plain step here (0.93 of one, precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

    | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
    |---|---|---|---|---|---|---|
    | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
    | Gain code | 0x2D23 | 0x2DA8 | 0x2DD1 | 0x24A3 | 0x18DC | 0x2D9C |

    | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
    |---|---|---|---|---|---|---|
    | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
    | Gain code | 0x2475 | 0x18AE | 0x2D6A | 0x2447 | 0x187F | 0x0EF0 |

  - The second pass agrees within 0.14 % (rms 0.04 %, 20 readings).
  - The code of 2 mV/div is right through ÷10 and 0.12 % low through ÷100 (12 readings each). One reading
    scatters by 0.07 % at that gain. The code was not tuned again.
  - The codes are 168 to 301 under those of channel 2 and 52 to 392 under those of channel 3.
  - This ÷10 path has no tail either. ÷1 and ÷10 show a small excess: 0.13 and 0.22 % from 5 to 20 µs
    after the edge.
  - Noise at 2 mV/div (×5, gain DAC 0x2D23): 4.8 counts rms at ÷1 with the CAL cable on (0.30 mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is 3.0 counts (0.19 mV). At 5 mV/div (×2): 2.2 and 1.6
    counts.
  - **÷1 against ÷10 at one gain code:** here the ÷1 reading is +0.05 % from the ÷10 reading, on channel 3
    +0.01 % and on channel 2 −0.05 %. The mean of the three is 0.00 %, so the CAL levels are not the cause.
    - It is the ÷10 factor of an input or the curve of its ADCs (ham435_digitizer.md §2.3) [inferred].
    - So the ÷10 factors are good to about 0.05 %, and the ÷100 factors to about 0.1 %.
- **Gain calibration of channel 1 with the CAL signal [measured 2026-12-14]** (docs/12 §11.17). The same
  method, with the ADC trims found on a step of 160 counts (ham435_digitizer.md §2.3).
  - Attenuators: ÷10 = 9.860 and ÷100 = 97.18 (÷100 against ÷10: 9.857). Both are the largest of the
    four inputs. The four lie within 0.12 % (÷10) and 0.14 % (÷100).
  - Gain steps: ×2 = 2.016 and ×5 = 5.114 of ×1.
  - Gain DAC at ×1: 8.49 divisions per volt at 0x0000 to 117.8 at 0x3FFF. Against the other three it
    runs from −15.9 % (0x2C00, channel 4) to +19.7 % (0x1000, channel 3). So two hybrids differ by up to
    20 % at one gain code. From 0x3800 up the four agree within 2 %.
  - Offset DAC: −62.5 µV per step. The amplifier has −24.0 mV of its own offset. So the offset code for 0 V
    on 0 counts is 7803 to 8034, 157 to 388 steps under 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is 1.48 plain steps here (precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

    | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
    |---|---|---|---|---|---|---|
    | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
    | Gain code | 0x2FD4 | 0x300A | 0x3023 | 0x25C8 | 0x18B2 | 0x2FEC |

    | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
    |---|---|---|---|---|---|---|
    | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
    | Gain code | 0x2595 | 0x1884 | 0x2FB4 | 0x2563 | 0x1853 | 0x0DDE |

  - The second pass agrees within 0.09 % (rms 0.04 %, 20 readings).
  - The code of 2 mV/div reads −0.04 % through ÷10 and −0.06 % through ÷100 (12 readings each). So the
    two paths agree here; channel 4 has 0.12 % between them. One reading scatters by 0.06 % at that gain.
  - Against the codes of the other channels these are 388 to 689 higher at 2 mV/div and 274 to 666
    lower at 10 V/div: the gain curves cross.
  - **This ÷10 path has a tail, as that of channel 2:** the step is 0.70 % short from 5 to 20 µs after the
    edge and 0.14 % short up to 50 µs. Through ÷1 there is no tail and no excess.
    - So channels 1 and 2 have the tail through ÷10, and channels 3 and 4 the small excess in both
      positions.
  - Noise at 2 mV/div (×5, gain DAC 0x2FD4): 4.2 counts rms at ÷1 with the CAL cable on (0.26 mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is 2.8 counts (0.18 mV). At 5 mV/div (×2): 2.1 and 1.4
    counts.
  - **÷1 against ÷10 at one gain code:** 0.00 % here. With channel 2 (−0.05 %), channel 3 (+0.01 %) and
    channel 4 (+0.05 %) the mean of the four is 0.00 %.
- **All four channels have gain codes now**, for 100 MS/s on four channels, DC 1 MΩ. A table of them in the
  firmware is [open].
- **Noise:** about 1 count rms in every record, at ÷1 and at ÷10, with or without a signal. A 32 kHz ripple of
  about 2 mV peak to peak shows at ÷1 on the channel that has the CAL cable. It is ground noise that follows
  the cable (docs/12 §11.7, §11.8).
- Our software: `lc584_fe_set()` in `sw/model/lc584.c` runs the relay order; ctrl8 only with ctrl1 on, ctrl9 off, and while the
  overload watch runs; `LFE_NORMAL(k)`,
  `LFE_CAL(k)` in `sw/model/model.h`; shell `lc584 fe`.

## 4. 40-bit frame (9615-3) [read: `9648c`, `96604`; schematic sheets 20–22; docs/05 §2.2]

Three register objects per channel: `TFE overload<ch>` (20 bit, `95c04`), `FE ctrl<ch>` (16 bit, `95fac`),
`FE output<ch>` (4 bit, `96354`). Each change resends the whole frame.

| Byte sent | Content | Device |
|---|---|---|
| B0 | ovl[15:8] | MAX549 control byte |
| B1 | ovl[7:0] | MAX549 data byte |
| B2 | rev(ctl[3:0] << 4 \| ovl[19:16]) | A1011 74HC594 |
| B3 | rev(ctl[11:4]) | A1010 74HC594 → ULN2003 relays |
| B4 | rev(ctl[15:12] << 4 \| out[3:0]) | A1007 HFE428 |

`rev()` reverses the bit order of a byte (`bitrev8` 1f39c4). Chain: SDWA → HFE428 → A1010 → A1011 → MAX549;
all latched by `_TRFE_x` [schematic].

### 4.1 FE ctrl (16 bit) and FE output (4 bit)

| Bit | Device pin / net | Firmware use (`970ec`) | Tag |
|---|---|---|---|
| ctl15:14 | HFE428 BWL | full = 00, 200 MHz = 10b, 20/25/30 MHz = 01b (`Fe9615_setBwl` 95e24, table 0x308EC0) | [read] |
| ctl13:12 | HFE428 gain step | x1 = 00, x2 = 10b, x5 = 01b (`Fe9615_setGainStep` 95e48) | [read] |
| ctl11 | A1010 QA `NOT_IN_REL_1M` | 1 in 50 Ω | [read][schematic] |
| ctl10 | A1010 QB `IN_REL_50` | 1 in 50 Ω | [read][schematic] |
| ctl9 | A1010 QC `ATT_50` | 50 Ω: ÷10; 1 MΩ: always 1 | [read][schematic] |
| ctl8 | A1010 QD `OUT_REL_50` | 50 Ω: 1 unless disconnect; 1 MΩ: 0 | [read][schematic] |
| ctl7 | A1010 QE `NOT_CLAMP_1M` | 0 = HiZ amp clamped | [read][schematic] |
| ctl6 | A1010 QF `NOT_AC_1M` | 0 = AC | [read][schematic] |
| ctl5 | A1010 QG `NOT_ATT_1M` | 0 = ÷20 in | [read][schematic] |
| ctl4 | A1010 QH `_Offset_Div` | 1 = low offset range (`Fe9615_setOffsetDiv` 95f98) | [read][schematic] |
| ctl3 | A1011 QA `_LoZn_HiZp` | 1 = HiZ path drives the HFE | [read][schematic] |
| ctl2..0 | A1011 QB..QD | always 0 | [read]; function [open] |
| out3, out1 | HFE428 output routing to the HSY switchyard | mode bit 0 → out3, bit 1 → out1 (`96f28`) | [read] |
| out2 | HFE428 trigger pick-off | 1 = trigger source (`96e8c`) | [read] |
| out0 | – | 0 | [open] |

The overload field (ovl19..0) is in max549.md.

Settling on the 9615 path: `97448` sets the offset-DAC settle delay to |Δcode|·factor, factor 1 / 100 / 200
for clamped / DC / AC [read: docs/05 §2.8]. A relay-ordering sequence like §3.2 was not traced for this
path [open].

## 5. Analog controls of the channel

- FE gain and FE offset are precision-DAC channels (precision_dac.md), not part of these frames [read].
- Write order per channel (9615, `97048`): settle adjust → gain DAC → offset DAC → FE ctrl → FE output →
  TFE overload [read].

## 6. Overload status

- `_OVFE_A..E` (50 Ω thermal trip) are latched on the board and summed into OVFEOR (0x3440_0000) and the
  '165 word SDROV (strap_status_165.md) [schematic][read].
- The 30 ms poll `probe_wd_poll` d6b60 switches an overloaded channel to DC 1 MΩ (`Overload_channel_trip`
  d6cdc) [read].

## 7. Open questions

- 9614-3 schematic: confirm the 24-bit bit map and the meaning of ctrl1/ctrl2 [open].
- Where the calibration signal enters, and why the offset DAC's sign changes in the calibration position [open].
- Gain calibration: all four channels are measured (§3.4, docs/12 §11.14 to §11.17). A table in the
  firmware, and the other rates and modes, are [open].
- The sense of ctrl0 (offset range) on the instrument [open].
- The EEPROM attenuator factors against the measured 9.860 and 97.18 (channel 1), 9.853 and 97.05
  (channel 2), 9.848 and 97.17 (channel 3) and 9.852 and 97.07 (channel 4) [open].
- The compensation of the ÷10 dividers of channels 1 and 2: tails of 0.7 % and 0.5 % over 50 µs (§3.4)
  [open].
- The excess in the first 20 µs after an edge, at ÷1 and ÷10: 0.15 to 0.28 % on channel 3, 0.13 to 0.22 % on
  channel 4 (§3.4) [open].
- The bandwidth limits with a fast edge [open].
- MFE437 identity [open].
- UI coupling enum → HA index (D50/GND/D1M/A1M, docs/05 Q3) [open].
