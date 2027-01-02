# Gain calibration of the four inputs, 13 and 14 December 2026

One section for each input, in the order of the runs: 2, 3, 4, 1. Scripts, logs and results: `tools/lc584_proto/`; what goes on the scope is
`cal584.bin` from `tools/lc584_proto/calibration/`. The zeros are found by the scope itself since 30 December 2026 (§11.42, `docs/lc584/inputs.md`).

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.14 Gain calibration with the CAL signal: the channel 2 input (2026-12-13/14)

- **Set-up:** the second BBB (192.168.1.43), firmware 1213-1523, no new build. Host scripts send the shell
  commands `lc584 fe`, `gain`, `offset`, `trim`, `dac`, `calosc` and `acq`.
  - The CAL BNC is cabled to the channel 2 BNC: front end 1, record channel 3 (§11.8). Four channels, 100 MS/s,
    records of 100,000 samples (1 ms). The CRT is off (§11.7).
  - Reference: the CAL level at code 0x3FFF of DAC E address 1 is 1.000 V within 0.2 % (§11.8). Every volt
    figure below is a ratio to it.
  - Scale: 32 ADC counts are one division, so a setting of v volts per division wants 32 / v counts per volt.
  - After a power-up: `ad init`, `ad reset 0`, `id`, `lc584 init`; then the front-end words 0x107E00, 0x407E00,
    0x107600, 0x407600, `lc584 calosc 0`, `wb 2343002c 3a` (DV = 1 kHz), `lc584 dac 2 2 2000` and
    `lc584 dac 2 1 3fff`.
  - **Warm-up:** the gain of the channel is 0.40 % high 5 minutes after power-on and 0.17 % high after 11
    minutes. After about 22 minutes it moves less than 0.005 % per minute. All figures are from a warm
    instrument.
- **Method:**
  - The signal is the pair of steady levels of the CAL BNC: latch 0x60 (ground) and 0x80 (the level of DAC E
    address 1). One record at each level; the step between the two means is the reading.
  - Before a step the offset DAC puts the ground level at minus half the step. So the step lies in the middle
    of the ADC range. Most steps are 160 counts high (5 divisions).
  - **A step is read at four places 2 counts apart** (ground level 3 and 1 counts under and over that place)
    and the four are averaged. The reason is the pattern of the ADCs (below).
  - **After a change of the amplitude DAC the script waits 4 s.** The reason is the creep of the level (below).
  - **Ratio of two steps by tiles:** the offset DAC puts the small step n times end to end over the span of
    the big one. The big step is read before and after. The ratio is n plus the sum of the gaps between the
    tiles, divided by the mean small step.
    - Both steps use the same part of the ADC range, so the curve of the ADCs drops out. The size of the offset
      steps does not count either: every level is measured.
    - Each ratio is run from four starting places 2 counts apart.
  - "Hybrid sensitivity" below is counts per volt at the input of the hybrid: the value at the BNC times the
    attenuator factor.
- **How good a reading is [measured]:**
  - The same step read again at once: within 0.01 counts.
  - **The ADCs have a pattern that repeats every 8 counts.** A step of 160 to 200 counts changes by up to
    ±0.1 % when its two ends move by a few counts (scans in steps of 1 count over 16 counts, gain codes 0x251F
    and 0x28A8). Places 8 counts apart read alike.
    - The four ADCs of the record move differently with the place: ADC d from +0.15 to −0.19 %.
    - Four places 2 counts apart give the mean of all 16 places within 0.01 %.
    - A test with places 8 counts apart showed nothing: it met the same phase of the pattern each time.
  - Along the range a step of 20 counts changes by −2.3 to +1.6 % (0.4 counts) with its place. The tiles
    take that out.
  - Noise in a record at the highest gain (×5, gain 0x3000, 17,600 counts/V), ground level on the BNC: 4.4
    counts rms at ÷1 (0.25 mV), with single peaks up to 42 counts, and 3.1 counts rms at ÷10.
    - At ÷1 there are lines at 12.000 MHz (0.11 mV amplitude), 24, 20, 40 and 28 MHz. At ÷10 they are gone.
      So they come in on the cable, as the rare peaks do. The amplifier alone has about 0.17 mV rms.
    - At ×1 and gain 0x1000 the record has 0.97 counts rms: the floor of the digitizer.
- **The CAL source: DAC E address 1 and the DV output [measured]:**
  - Zero: steps at codes 0x2010 to 0x2100 lie on a line that crosses zero at code 8191.8. With 1.000 V at
    0x3FFF one code is 0.12208 mV. Codes up to 0x2000 give the ground level.
  - The ground level itself is 0.36 mV lower while the code is above 0x2000.
  - **Levels**, each as a ratio to a larger one (tiles, 4 starting places, 2 readings each, gain 0x28A8):

    | Code | Level, mV | Against the line, % | Measured as | Single runs |
    |---|---|---|---|---|
    | 0x3FFF | 1000.00 | (reference) | | |
    | 0x2FFF | 500.86 | +0.18 | 0x3FFF / 1.9966, 2 tiles through ÷10 | 1.9961 to 1.9968 (8) |
    | 0x2800 | 250.55 | +0.20 | 0x3FFF / 3.9912, 4 tiles through ÷10 | 3.9904 to 3.9920 (8) |
    | 0x2333 | 100.206 | +0.20 | 0x3FFF / 9.9794, 10 tiles through ÷10 | 9.9768 to 9.9834 (8) |
    | 0x2199 | 49.965 | +0.02 | 0x2333 / 2.0055, 2 tiles through ÷1 | 2.0053 to 2.0058 (8) |
    | 0x20CD | 25.098 | +0.18 | 0x2333 / 3.9926, 4 tiles through ÷1 | 3.9912 to 3.9940 (8) |
    | 0x2052 | 10.130 | +0.93 | 0x2333 / 9.8925, 10 tiles through ÷1 | 9.8901 to 9.8960 (8) |

    - "Against the line": the line from zero at code 8191.8 to 1.000 V at 0x3FFF.
    - So the levels from 25 mV to 0.5 V are 0.2 % above that line, and the 10 mV level 0.9 % (0.76 code). The
      scripts use the measured levels, not the line.
    - 0x2199 is on the line. Bit 9 of the DAC weighs about 1.3 codes too much: the steps of one code into
      0x2200, 0x2600, 0x2A00 and 0x2E00 measure 2.2 to 2.35 codes, the other carries 0.4 to 1.5.
    - The step into 0x3000 is 1.2 ± 0.4 codes. So the bend between 0.5 V and 1 V is not the weight of bit 12.
      Its cause is [open].
  - **The level creeps after a change of the code:**

    | Change, after 20 s at the first code | 1 s | 2 s | 4 s |
    |---|---|---|---|
    | 0x3FFF to 0x2333: step against the settled one, % | +0.10 | +0.05 | +0.005 |
    | 0x2333 to 0x3FFF | −0.065 | −0.04 | −0.015 |

    - A change of the attenuator relay alone leaves nothing (within ±0.02 %).
    - Without the wait the second big step of a level run read 0.045 to 0.05 % under the first. With 4 s the
      two ratios of a run agree within 0.03 %, with no order.
  - **The square wave against the steady levels:** the plateaus of the 1 kHz square wave, from 50 µs after an
    edge, give the steady step within 0.1 % (+0.03 to +0.07 % through ÷10, +0.02 to +0.10 % through ÷1). So
    the steady levels stand for the square wave.
- **The four ADCs of the digitizer (record 3)**, ÷1, ×1, gain 0x1000, a step of 157 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 158.68 | 154.85 | 157.73 | 157.24 | 3.83 (2.4 %) |
  | Gain code found | 0x1E3 | 0x22D | 0x1F6 | 0x1FF | |
  | Offset code found | 0x1FA | 0x208 | 0x203 | 0x1F9 | |
  | Step with these codes | 157.14 | 157.10 | 157.13 | 157.10 | 0.04 (0.03 %) |

  - The middle of the step: 0.99 counts apart before, 0.04 after.
  - Three passes with the measured trim slopes (ham435_digitizer.md §2.3). The mean gain and the mean level of
    the four stay as they were.
  - A run with single-place readings gave the same codes within one step (gain b 0x22E, offset c 0x204).
  - With these codes the four ADCs agree within 0.02 to 0.04 % in the settings from 5 mV to 200 mV/div. The
    codes are for 100 MS/s (§11.11).
- **Attenuators [measured]:** one CAL level through both positions at one gain code, 10 tiles.

  | Run | ÷10 | ÷100 against ÷10 | ÷100 |
  |---|---|---|---|
  | 2026-12-13: 8 and 6 runs, single-place readings, no wait | 9.8511 | 9.8484 | 97.02 |
  | 2026-12-14 morning: 6 and 6 runs, the same way | 9.8555 | 9.8482 | 97.06 |
  | 2026-12-14: 8 and 8 runs, four starting places, 4 s wait | **9.8530** | **9.8499** | **97.05** |

  - The last run has two set-ups for each ratio: gain 0x1017 with level 0x3333 and gain 0x27F2 with 0x2333
    for ÷10; gain 0x27C4 with 0x3FFF at ×1 and gain 0x18D3 with 0x3333 at ×5 for ÷100 against ÷10.
  - Its 8 runs lie within 9.845 to 9.858 for ÷10 and within 9.841 to 9.858 for the second ratio.
    There is no order by place or set-up (sd 0.05 %). So each mean is good to about 0.02 %, and ÷100 to
    0.03 %, if that scatter is noise. On channel 4 it is not: the ÷10 runs come back one by one, and the factors
    are good to about 0.05 % and 0.1 % (§11.16).
  - **Check without tiles:** the step of 0x2333 through ÷1 over the step of 0x3FFF through ÷10, at one gain
    code, each averaged over 16 places: 0.98690 at gain 0x251F and 0.98722 at 0x28A8. With the level ratio
    9.9794 of the table above that is ÷10 = 9.850, −0.03 % from the tile figure.
    - With single-place readings and no wait the same check stood 0.08 to 0.11 % off.
  - Both factors are under the nominal 10 and 100, by 1.5 % and 2.9 %. The instrument keeps its own factors for
    each channel in the EEPROM (front_end.md §3.3). They were not read [open].
  - **The ÷10 path has a slow tail.** On the square wave through ÷10 the step is 0.5 % short from 5 to 20 µs
    after the edges and 0.1 % short from 20 to 50 µs. From 50 µs on it is within 0.07 % of the steady step.
    Through ÷1 there is no tail (within 0.1 % from 5 µs on). So it is the frequency compensation of the ÷10
    divider of this channel [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Nominal ×1 | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|
  | 0x0000 | 8.15 | 8.4 | 16.18 | 41.80 | ÷1 | 9126 |
  | 0x0400 | 8.15 | 8.45 | 16.18 | 41.82 | ÷1 | 9125 |
  | 0x0800 | 8.16 | 8.55 | 16.21 | 41.88 | ÷1 | 9127 |
  | 0x0C00 | 8.33 | 8.8 | 16.53 | 42.70 | ÷1 | 9119 |
  | 0x1000 | 9.82 | 10 | 19.52 | 50.34 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 9086 |
  | 0x1400 | 13.80 | 13.33 | 27.34 | 70.65 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8993 |
  | 0x1800 | 17.68 | 18.45 | 35.12 | 90.78 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8917 |
  | 0x1C00 | 25.10 | 25.53 | 49.66 | 128.56 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8878 |
  | 0x2000 | 32.26 | 35.33 | 64.08 | 165.69 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8832 |
  | 0x2400 | 44.69 | 48.89 | 88.85 | 229.50 | ÷10 | 8811 |
  | 0x2800 | 59.53 | 67.66 | 118.15 | 305.40 | ÷10 | 8789 |
  | 0x2C00 | 80.22 | 93.64 | 159.24 | 410.75 | ÷10 | 8774 |
  | 0x3000 | 107.97 | 110 | 213.91 | 551.30 | ÷10 | 8761 |
  | 0x3400 | 116.47 | 117 | 230.91 | 596.80 | ÷10 | 8756 |
  | 0x3800 | 117.30 | 117.5 | 232.59 | 599.50 | ÷10 | 8755 |
  | 0x3C00 | 117.39 | 117.8 | 232.46 | 601.26 | ÷10 | 8755 |
  | 0x3FFF | 117.39 | 118 | 232.53 | 601.64 | ÷10 | 8754 |

  - ×1 runs from 261 to 3757 counts per volt, a factor of 14.4. The DAC acts between 0x0C00 and 0x3400; outside
    that the gain is flat.
  - The nominal curve is the one in the original firmware (docs/03 §1.1; its points are one code lower). The
    hybrid is within 5.5 % of it up to 0x1C00 and within 2 % from 0x3000 up. From 0x2000 to 0x2C00 it is 9 to
    14 % under it.
  - **×2 = 1.984** (1.979 to 1.988) and **×5 = 5.125** (5.106 to 5.136), the same at all 17 codes. The 2.07
    and 5.21 of §11.5 are from a step of 11 counts on channel 1; a step that small is good to a few percent.
  - The levels of this table have codes between the measured ones and are taken from the line. So the table
    is good to about 0.3 %. The eight top points of ×1, taken through ÷1 as well, agree within 0.35 %.
  - Between two points one gain code is 0.03 % (0.016 % under 0x1000). The curve is not a straight line in the
    logarithm there: a code taken that way is up to 3 % off. The codes of the next table were tuned by
    measurement.
- **The offset DAC [measured]:** −61.9 µV per step at the input of the hybrid, the same at every gain code
  (−62.4 to −61.7) and gain step (×2 −61.8, ×5 −61.4). So ±0.507 V in all, times the attenuator factor at
  the BNC.
  - The firmware's nominal ranges are ±1.3 V and ±0.511 V (1.3 V × 0.392857, the low range; docs/03 §1.1).
    The measured range is the low one. But our words have ctrl0 = 0, and the bit map reads ctrl0 = 1 as the
    low range (front_end.md §3.1). ctrl0 = 1 was not tried, so the sense of the bit is [open].
  - "Zero-offset code" is the offset code that puts 0 V at the BNC on 0 counts. It moves with the gain code,
    from 9126 to 8754 at ×1 and from 8922 to 8734 at ×5.
  - With the offset DAC at 0x1FFF the level is 7.1 counts + 32.6 mV × the hybrid sensitivity (within 1 count
    over the ×1 curve). So the amplifier has 33 mV of its own offset, and the digitizer 7 counts.
- **A gain code for each setting [measured]:**

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2E50 | −0.03 | ÷100, 164.8 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2ECD | 0.00 | ÷10, 162.8 at 0x2800 | 160.6 at 0x20CD | −0.02 | 8752 | −0.3925 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2EAA | +0.02 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | −0.01 | 8764 | −0.1985 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x254E | +0.01 | ÷10, 162.4 at 0x3FFF | 160.2 at 0x2333 | −0.05 | 8805 | −0.0991 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x1984 | +0.02 | ÷1, 160.4 at 0x2800 | 160.4 at 0x2800 | +0.02 | 8902 | −0.0395 |
  | 100 mV | ÷10, ×1 | 3153.0 | 0x2E72 | −0.01 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | 0.00 | 8758 | −0.1946 |
  | 200 mV | ÷10, ×1 | 1576.5 | 0x251F | 0.00 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | 0.00 | 8799 | −0.0976 |
  | 500 mV | ÷10, ×1 | 630.6 | 0x195A | +0.03 | ÷1, 158.0 at 0x2800 | 64.1 at 0x3FFF | +0.15 | 8911 | −0.0395 |
  | 1 V | ÷100, ×1 | 3105.6 | 0x2E3D | +0.02 | ÷10, 157.9 at 0x2FFF | 32.1 at 0x3FFF | +0.36 | 8759 | −0.1934 |
  | 2 V | ÷100, ×1 | 1552.8 | 0x24F0 | −0.03 | ÷10, 157.6 at 0x3FFF | 16.1 at 0x3FFF | +0.45 | 8802 | −0.0971 |
  | 5 V | ÷100, ×1 | 621.1 | 0x192E | +0.02 | ÷1, 155.6 at 0x2800 | 6.4 at 0x3FFF | +0.25 | 8910 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.6 | 0x0FDE | −0.02 | ÷1, 155.5 at 0x2FFF | 3.2 at 0x3FFF | +0.04 | 9105 | −0.0193 |

  - "Path": attenuator and gain step of the firmware's range table (front_end.md §3.3).
  - "Wanted": the hybrid sensitivity, 32 / (V/div) times the attenuator factor, in counts per volt.
  - "Tuned through": the attenuator position and CAL level used for the tuning, and the step they give. The
    gain code was changed until the step, averaged over the four places, was right. "Reached" is the error of
    the code that was kept. The tuning took 2 to 6 codes.
  - "Check in the setting": a step with the attenuator and gain step of the setting itself.
    - 5 mV to 200 mV/div: within 0.05 %.
    - From 500 mV/div up the largest level gives 64 counts or less. The errors are 0.12 counts at most.
    - 2 mV/div: the 10 mV level would give 162 counts there, but the record touches the end of the scale
      (noise peaks). This code rests on the ÷10 and ÷100 factors (closure test below).
  - "Zero": the zero-offset code. "Per step": counts per step of the offset DAC.
  - The table of the morning (single-place readings) differs by 0 to 7 gain codes, 0.15 % at most.
- **Closure test [measured]:** every gain code of the table, measured again through each attenuator position
  and CAL level that gives 100 to 200 counts. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2E50 | – | 0x2333: 162.65, −0.04 | 0x3FFF: 164.70, −0.10 |
  | 5 mV | 0x2ECD | 0x20CD: 160.55, −0.05 | 0x2800: 162.73, −0.01 | – |
  | 10 mV | 0x2EAA | 0x2199: 159.84, −0.03 | 0x2FFF: 162.72, +0.03 | – |
  | 20 mV | 0x254E | 0x2333: 160.25, −0.05 | 0x3FFF: 162.36, −0.01 | – |
  | 50 mV | 0x1984 | 0x2800: 160.38, +0.02 | – | – |
  | 100 mV | 0x2E72 | 0x2199: 157.41, −0.08 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x251F | 0x2333: 157.89, −0.05 | 0x3FFF: 160.01, +0.01 | – |
  | 500 mV | 0x195A | 0x2800: 158.02, +0.02 | – | – |
  | 1 V | 0x2E3D | 0x2199: 155.10, −0.05 | 0x2FFF: 157.89, +0.02 | – |
  | 2 V | 0x24F0 | 0x2333: 155.50, −0.07 | 0x3FFF: 157.57, −0.02 | – |
  | 5 V | 0x192E | 0x2800: 155.65, +0.02 | – | – |
  | 10 V | 0x0FDE | 0x2FFF: 155.52, −0.02 | – | – |

  - All 20 readings: −0.10 to +0.03 %, mean −0.02 %, rms 0.04 %.
  - Mean by level: 0x20CD −0.05, 0x2199 −0.05, 0x2333 −0.05, 0x2800 +0.01, 0x2FFF 0.00, 0x3FFF −0.03.
  - Mean by attenuator: ÷1 −0.03 (11), ÷10 −0.01 (8), ÷100 −0.10 (1).
  - The levels up to 0x2333 through ÷1 read 0.04 to 0.07 % under the larger levels through ÷10 at the same
    gain code. The check without tiles above shows the same gap (0.03 %). The two tile ratios in it are each
    good to about 0.02 %, so the gap is at the edge of their errors. Channel 3 does not show it, and channel 4
    has it with the other sign (+0.05 %). So it belongs to the input: to its ÷10 factor (9.848, not 9.853) or
    to the curve of its ADCs (§11.15, §11.16) [inferred].
  - 50 mV, 500 mV and 5 V/div were tuned with the reading that the test repeats. So their lines show only how
    well a reading repeats: 0.02 %.
  - With single-place readings and no wait the same test gave −0.16 to +0.06 %, rms 0.09 %.
- **How exact [inferred]:**
  - Against the CAL level of 1.000 V: about 0.1 % for every setting. The closure test shows that for 2 mV to
    2 V/div; 5 and 10 V/div rest on the same factors.
  - The CAL level itself is known to 0.2 % (§11.8). So about 0.3 % in volts. Not checked against a calibrated
    instrument yet.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    ÷10 tail above is not corrected.
- **State left:** channel 2 at 200 mV/div: front end 1 = 0x407E00, gain 0x251F, offset 0x2593 (0 V at −2.5
  divisions). Record 3 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 3 reads −84
  to 84. Front ends 0, 2, 3 are untouched (0x107E00, 0x107600, 0x407600).
  - `lc584 init` puts the trims back to 0x200, the gain to 0x1000 and the offset to 0x1FFF.
- **Software:** host scripts in `tools/lc584_proto/gaincal/`. The firmware has no table of codes and no
  calibration command yet.
  - `gcal.py`: steps, centring, place averaging, tiles. `daccal.py <frame> <gain>`: the CAL levels
    (`caldac.json`). `fecal.py <frame>`: the whole run for one input (`cal_frame<k>.json`), 26 minutes.
    `closure.py <frame>`: the closure test. `sqcheck.py`: square wave against steady levels. `warm.py`: waits
    for the warm-up.
  - Tests: `phase.py` (scan by place), `relax.py` (creep), `dnl.py` (DAC carries), `span.py`, `gdep.py`.
- **Open:**
  - Done since: the other three inputs (channel 3: §11.15, channel 4: §11.16, channel 1: §11.17).
  - Which part of the CAL level bends by 0.2 % between 0.5 V and 1 V. A DC reading of the BNC at 0x3FFF and
    0x2333 on a second instrument would tell, and would check the 1.000 V.
  - The EEPROM factors for ÷10 and ÷100, as a check of 9.853 and 97.05.
  - The compensation of the ÷10 and ÷100 dividers (the 50 µs tail), per channel.
  - The settings from 500 mV/div up have a check with a small step only: the CAL BNC gives 1 V at most.
  - The calibration in the firmware (a new build). Trims and codes at the other sample rates and in the two-
    and one-channel modes. Drift with temperature. The 50 Ω path (not used: it needs the overload watch).
  - The source of the 12 MHz lines on the cable.

## 11.15 Gain calibration with the CAL signal: the channel 3 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 3 BNC: front end 2, record channel 2
  (§11.7).
  - The same firmware (1213-1523), scripts and method: steps between the two steady levels of the CAL BNC,
    each read at four places 2 counts apart, 4 s wait after a change of the amplitude DAC, ratios by tiles.
  - The CAL levels are the table of §11.14. They belong to the source, so they were not measured again.
  - The instrument had been on for 2.4 hours. The run (`fecal.py 2`) took 26 minutes and had no errors.
- **The result against channel 2 [measured]:**

  | | Channel 3 input | Channel 2 input (§11.14) | Difference |
  |---|---|---|---|
  | ÷10 | 9.8477 | 9.8530 | −0.05 % |
  | ÷100 against ÷10 | 9.8673 | 9.8499 | +0.18 % |
  | ÷100 | 97.17 | 97.05 | +0.12 % |
  | Gain step ×2 | 2.039 | 1.984 | +2.8 % |
  | Gain step ×5 | 5.291 | 5.125 | +3.2 % |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.68 to 119.33 | 8.15 to 117.39 | −5.4 to +6.6 % by code |
  | Offset DAC, µV per step at the hybrid input | −61.8 | −61.9 | |
  | Offset of the amplifier, mV | −5.1 | +32.6 | |
  | Offset code for 0 V on 0 counts, ×1 | 8112 to 8205 | 8754 to 9127 | |

  - The two hybrids differ by a few percent in every figure, and the attenuators by 0.05 to 0.2 %. So each
    input needs its own factors and its own gain codes.
- **The four ADCs of the digitizer (record 2)**, ÷1, ×1, gain 0x1000, a step of 152 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 152.21 | 150.23 | 152.23 | 152.96 | 2.73 (1.8 %) |
  | Gain code found | 0x1FC | 0x222 | 0x1FB | 0x1EC | |
  | Offset code found | 0x211 | 0x1EC | 0x201 | 0x201 | |
  | Step with these codes | 151.89 | 151.93 | 151.92 | 151.90 | 0.03 (0.02 %) |

  - The middle of the step: 2.41 counts apart before, 0.16 after. Three passes, as for record 3.
  - In the settings from 5 mV to 200 mV/div the four agree within 0.08 to 0.13 % (record 3: 0.02 to 0.04 %).
    ADCs a and c read about 0.05 % over the mean there and b and d about 0.05 % under it, the same in all six
    settings. That is 0.08 counts on a step of 160, or 1.5 codes of the gain trim.
    - The trim step is 152 counts high and the steps of the settings 156 to 163. A difference of 0.08 counts
      between the curves of the ADCs over those 4 counts at each end would explain it. Tested on record 4:
      there the four ADCs differ with the size of the step in just this way (§11.16) [measured there].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **9.8477** | 9.8398 to 9.8592 | 0.066 % |
  | ÷100 against ÷10 | **9.8673** | 9.8551 to 9.8759 | 0.069 % |

  - ÷100 = **97.17**. Each mean is good to about 0.025 %, ÷100 to 0.035 %, if the scatter is noise. By §11.16
    it is not: about 0.05 % and 0.1 %.
  - Two set-ups for each ratio, 4 runs each: gain 0x1081 with level 0x3333 (9.8452) and gain 0x27AE with
    0x2333 (9.8501) for ÷10; gain 0x2782 with 0x3FFF at ×1 (9.8707) and gain 0x191C with 0x3333 at ×5
    (9.8638) for ÷100 against ÷10. The set-ups differ by 0.05 and 0.07 %, inside the scatter.
  - The closure test below agrees with the ÷10 figure within 0.01 %.
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against channel 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|
  | 0x0000 | 8.68 | +6.4 | 17.73 | 45.96 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8188 |
  | 0x0400 | 8.69 | +6.6 | 17.73 | 45.96 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8188 |
  | 0x0800 | 8.69 | +6.4 | 17.74 | 45.99 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8191 |
  | 0x0C00 | 8.75 | +5.0 | 17.82 | 46.32 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8190 |
  | 0x1000 | 9.51 | −3.2 | 19.36 | 50.16 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8196 |
  | 0x1400 | 13.05 | −5.4 | 26.62 | 69.03 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8205 |
  | 0x1800 | 17.28 | −2.2 | 35.30 | 91.67 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8154 |
  | 0x1C00 | 24.28 | −3.3 | 49.32 | 128.30 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8143 |
  | 0x2000 | 32.31 | +0.1 | 65.96 | 171.55 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8114 |
  | 0x2400 | 44.70 | 0.0 | 91.27 | 237.01 | ÷10 | 8118 |
  | 0x2800 | 60.83 | +2.2 | 124.09 | 321.94 | ÷10 | 8112 |
  | 0x2C00 | 83.60 | +4.2 | 170.53 | 442.01 | ÷10 | 8119 |
  | 0x3000 | 111.35 | +3.1 | 226.93 | 587.03 | ÷10 | 8122 |
  | 0x3400 | 118.64 | +1.9 | 241.95 | 628.32 | ÷10 | 8122 |
  | 0x3800 | 119.23 | +1.6 | 243.10 | 629.79 | ÷10 | 8123 |
  | 0x3C00 | 119.32 | +1.6 | 243.22 | 631.26 | ÷10 | 8122 |
  | 0x3FFF | 119.33 | +1.7 | 243.16 | 631.22 | ÷10 | 8123 |

  - ×1 runs from 278 to 3819 counts per volt, a factor of 13.7 (channel 2: 14.4). The DAC acts between 0x0C00
    and 0x3400 here too.
  - **×2 = 2.039** (2.031 to 2.043) and **×5 = 5.291** (5.272 to 5.309), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within 0.4 %.
  - "Against channel 2": the ×1 curve of this hybrid over that of §11.14. It runs from −5.4 % (code
    0x1400) to +6.6 % (code 0x0400). So one curve with a factor for each channel would not do.
- **The offset DAC [measured]:** −61.8 µV per step at the input of the hybrid (−62.1 to −61.5 over the gain codes;
  ×2 −61.6, ×5 −61.6). That is the figure of channel 2 within 0.2 %.
  - With the offset DAC at 0x1FFF the level is 1.3 counts − 5.1 mV × the hybrid sensitivity (within 1.2
    counts over the ×1 curve). So this amplifier has −5.1 mV of its own offset, against +32.6 mV on channel
    2, and the digitizer 1 count.
  - So the zero-offset code stays near 0x1FFF: 8112 to 8205 at ×1 and 8106 to 8183 at ×5.
  - **The step from 0x1FFF to 0x2000 is 1.9 plain steps.** Read at the gain of 2 mV/div through ÷10, ground
    level on the BNC, 16 codes round the carry, 6 passes up and down (`ocarry.py`): −1.87 counts, against
    −0.98 for the mean of the 14 other steps (sd 0.16). So the top bit weighs about 0.9 step
    (56 µV) too much. The zero of this channel lies at that carry.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2D66 | −0.02 | ÷100, 164.6 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2DDC | +0.02 | ÷10, 162.9 at 0x2800 | 160.7 at 0x20CD | +0.04 | 8127 | −0.3947 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2E1C | −0.02 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | −0.01 | 8122 | −0.1979 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x253F | −0.02 | ÷10, 162.4 at 0x3FFF | 160.3 at 0x2333 | 0.00 | 8118 | −0.0986 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x19F1 | −0.03 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | −0.03 | 8149 | −0.0394 |
  | 100 mV | ÷10, ×1 | 3151.2 | 0x2DE8 | 0.00 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | +0.02 | 8118 | −0.1946 |
  | 200 mV | ÷10, ×1 | 1575.6 | 0x2511 | −0.02 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | −0.01 | 8113 | −0.0971 |
  | 500 mV | ÷10, ×1 | 630.2 | 0x19C4 | +0.01 | ÷1, 157.9 at 0x2800 | 64.0 at 0x3FFF | +0.07 | 8161 | −0.0394 |
  | 1 V | ÷100, ×1 | 3109.4 | 0x2DB8 | −0.05 | ÷10, 158.1 at 0x2FFF | 32.2 at 0x3FFF | +0.78 | 8119 | −0.1931 |
  | 2 V | ÷100, ×1 | 1554.7 | 0x24EA | 0.00 | ÷10, 157.9 at 0x3FFF | 16.0 at 0x3FFF | +0.30 | 8121 | −0.0963 |
  | 5 V | ÷100, ×1 | 621.9 | 0x199B | +0.01 | ÷1, 155.8 at 0x2800 | 6.4 at 0x3FFF | −0.02 | 8157 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.9 | 0x1078 | +0.02 | ÷1, 155.8 at 0x2FFF | 3.2 at 0x3FFF | −0.47 | 8223 | −0.0193 |

  - "Check in the setting": 5 mV to 200 mV/div within 0.04 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.25 counts at most.
  - 2 mV/div has no check in the setting, as on channel 2 (noise, below).
  - Against channel 2 the codes differ by −241 to +154. One code is about 0.03 % of gain, so the two inputs
    are up to 7 % apart at one code.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2D66 | – | 0x2333: 163.00, +0.11 | 0x3FFF: 164.80, +0.09 |
  | 5 mV | 0x2DDC | 0x20CD: 160.69, +0.04 | 0x2800: 162.84, 0.00 | – |
  | 10 mV | 0x2E1C | 0x2199: 159.81, −0.05 | 0x2FFF: 162.68, −0.05 | – |
  | 20 mV | 0x253F | 0x2333: 160.28, −0.03 | 0x3FFF: 162.38, −0.06 | – |
  | 50 mV | 0x19F1 | 0x2800: 160.28, −0.05 | – | – |
  | 100 mV | 0x2DE8 | 0x2199: 157.42, −0.02 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x2511 | 0x2333: 157.83, −0.03 | 0x3FFF: 159.93, −0.04 | – |
  | 500 mV | 0x19C4 | 0x2800: 157.90, −0.01 | – | – |
  | 1 V | 0x2DB8 | 0x2199: 155.17, −0.12 | 0x2FFF: 158.00, −0.09 | – |
  | 2 V | 0x24EA | 0x2333: 155.75, −0.02 | 0x3FFF: 157.81, −0.04 | – |
  | 5 V | 0x199B | 0x2800: 155.82, 0.00 | – | – |
  | 10 V | 0x1078 | 0x2FFF: 155.75, +0.01 | – | – |

  - All 20 readings: −0.12 to +0.11 %, mean −0.02 %, rms 0.06 % (channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: 0x20CD +0.04, 0x2199 −0.06, 0x2333 +0.01, 0x2800 −0.01, 0x2FFF −0.04, 0x3FFF −0.01.
  - Mean by attenuator: ÷1 −0.03 (11), ÷10 −0.02 (8), ÷100 +0.09 (1).
  - The code of 1 V/div reads 0.09 and 0.12 % low and the code of 2 mV/div 0.09 and 0.11 % high: about 3 gain
    codes each. They were not tuned again. The other ten settings are within 0.06 %.
  - **÷1 against ÷10 at one gain code:** 7 settings have both readings. Here the ÷1 reading is +0.01 % from the
    ÷10 reading on average (−0.03 to +0.03). On channel 2 it is −0.05 % on average, and under it in all seven.
    - The CAL levels are the same table in both tests, and the hybrid sees the same step in both readings. So
      the gap of channel 2 is not in the levels. It is in the ÷10 factor of channel 2: the closure readings
      there want 9.848, the tiles gave 9.8530 and the check without tiles 9.850 [inferred].
    - So that factor is good to 0.05 %, not 0.02 %. The codes of channel 2 that were tuned through another
      attenuator position carry it. That is inside the 0.1 % stated in §11.14.
    - Channel 4 has the gap with the other sign (+0.05 %). So the curve of the ADCs of an input can be the
      cause as well as its ÷10 factor (§11.16).
- **2 mV/div through ÷1 cannot be read with the 10 mV level [measured]:** the record touches the end of the
  scale, as on channel 2.
  - Ground level on the BNC, ÷1, ×5, gain 0x2D66 (16,000 counts per volt): 4.6 counts rms (0.29 mV). Single
    peaks reach −42 to +77 counts from the mean in a record of 20,000 samples.
    - Lines at 12.000 MHz and 40.0 MHz of 2.2 counts each (0.14 mV), at 20 and 24 MHz of 1.0 and at 8 MHz of
      0.7.
  - Through ÷10: 3.0 counts rms, peaks of 13 counts, and the lines are gone (40 MHz: 0.4 counts). So the
    lines and the peaks come in on the cable, as in §11.14.
  - The step of 162 counts and these peaks do not fit into the 254 counts of the scale.
  - **The first closure run stopped at this combination.** A record that touches the end of the scale counts
    as off, and the mean of a record moves by a count or two from one record to the next there. So the
    centring routine got readings that contradicted each other, and gave up.
    - Now it forgets what it had and reads again, up to three times. The closure test notes a combination
      that it cannot centre and goes on to the next one.
  - The offset DAC is in order in this setting (`oscan.py`, `orelax.py`, `odrive.py`):
    - The level follows the code by −1.0 count per step.
    - After a jump of the code the first record, 0.12 s later, has the final level within 1 count. That holds
      for jumps from far off the scale at either end too.
    - After 0.4 s of the 1 V square wave in this setting (60 times the scale) the ground level is 3 counts low
      at 0.12 s and within 1 count after 0.6 s.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | +0.15 | +0.08 | +0.09 | +0.06 | +0.04 | +0.04 | +0.06 | +0.03 |
  | 20 mV/div: ÷1, level 0x2333 | +0.28 | +0.14 | +0.11 | +0.08 | +0.05 | +0.05 | +0.03 | +0.03 |

  - Mean over the plateau from 5 µs on: +0.06 % and +0.06 %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has no slow tail.** Channel 2 is 0.5 % short from 5 to 20 µs after the edge (§11.14).
  - Both positions show a small excess right after the edge instead: +0.15 and +0.28 % from 5 to 20 µs.
    Channel 2 through ÷1 has +0.03 % there with the same source. So the excess is in this channel [inferred].
- **How exact [inferred]:** as in §11.14. About 0.1 % against the CAL level of 1.000 V (0.12 % at 2 mV and
  1 V/div), and about 0.3 % in volts.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 3 at 200 mV/div: front end 2 = 0x107E00, gain 0x2511, offset 0x22F1 (0 V at −2.5
  divisions). Record 2 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 2 reads −85
  to 83.
  - Channel 2 is as §11.14 left it (front end 1 = 0x407E00, gain 0x251F, offset 0x2593, its trims). Its BNC
    is open now. Front ends 0 and 3 are untouched (0x107E00, 0x407600).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame2.json`, `closure_frame2.json`,
  `sqcheck_frame2*.json`, `ocarry_frame2.json` and the logs of the runs.
  - Changed: `Cal.centre()` in `gcal.py` and the loop of `closure.py`, as said above.
  - New tests: `oscan.py` (level and noise against the offset code at 2 mV/div), `orelax.py` (level after a
    jump of the offset DAC), `odrive.py` (level after an overdrive), `ocarry.py` (steps of the offset DAC
    round 0x2000).
- **Open:**
  - Done since: the channel 4 input (§11.16) and the channel 1 input (§11.17).
  - The carry of the offset DAC on channel 2 (channel 4: a plain step, §11.16; channel 1: 1.48 steps,
    §11.17), and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step). By
    §11.16 it is the size of the step. Record 1, with trims found on 160 counts, has 0.02 to 0.03 % there
    (§11.17). Such trims for this record are [open].
  - The excess of 0.15 to 0.28 % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.848 and
    97.17), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.

## 11.16 Gain calibration with the CAL signal: the channel 4 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 4 BNC: front end 3, record channel 4
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for channels 2 and 3 (§11.14, §11.15).
  - The instrument had been on for 3.5 hours.
  - The run has two parts. The first (`fecal.py 3`) stopped after 19 minutes in its last stage, at the check
    of 2 mV/div (below). The second (`fecal.py 3 --reuse --curves`, 22 minutes, no errors) took the trims and
    the gain curves of the first, measured the attenuators again and found the codes.
- **The result against the other two inputs [measured]:**

  | | Channel 4 input | Channel 3 input (§11.15) | Channel 2 input (§11.14) |
  |---|---|---|---|
  | ÷10 | 9.8519 | 9.8477 | 9.8530 |
  | ÷100 against ÷10 | 9.8526 | 9.8673 | 9.8499 |
  | ÷100 | 97.07 | 97.17 | 97.05 |
  | Gain step ×2 | 2.025 | 2.039 | 1.984 |
  | Gain step ×5 | 5.262 | 5.291 | 5.125 |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.88 to 119.16 | 8.68 to 119.33 | 8.15 to 117.39 |
  | Offset DAC, µV per step at the hybrid input | −62.4 | −61.8 | −61.9 |
  | Offset of the amplifier, mV | −39.5 | −5.1 | +32.6 |
  | Offset code for 0 V on 0 counts, ×1 | 7543 to 7594 | 8112 to 8205 | 8754 to 9127 |

  - The three ÷10 factors lie within 0.05 % and the three ÷100 factors within 0.12 %.
  - The hybrids differ by up to 10 % at one gain code (20 % with channel 1, §11.17), and their offsets
    span 72 mV. So each input needs its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 4)**, ÷1, ×1, gain 0x1000, a step of 166 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 166.60 | 165.75 | 166.68 | 164.93 | 1.76 (1.1 %) |
  | Gain code found | 0x1F7 | 0x205 | 0x1F5 | 0x214 | |
  | Offset code found | 0x203 | 0x210 | 0x209 | 0x1E4 | |
  | Step with these codes | 166.02 | 165.99 | 166.02 | 166.00 | 0.03 (0.02 %) |

  - The middle of the step: 2.68 counts apart before, 0.05 after. Three passes, as for the other records.
  - In the settings from 10 mV to 200 mV/div the four are 0.11 to 0.12 % apart, as on record 2. ADC a reads
    0.06 % under the mean there, b 0.05 % and c 0.02 % over it, d −0.01 %: the same in all five settings.
- **The four ADCs against the size of the step [measured]** (`adcstep.py`). The same reading with steps of
  136 to 184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the
  four, in %:

  | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
  |---|---|---|---|---|---|---|---|---|
  | ADC a | −0.25 | −0.25 | −0.16 | −0.06 | 0.00 | +0.02 | +0.02 | −0.02 |
  | b | +0.04 | +0.10 | +0.10 | +0.05 | −0.01 | −0.02 | −0.06 | −0.07 |
  | c | +0.22 | +0.17 | +0.09 | +0.02 | 0.00 | −0.01 | 0.00 | +0.04 |
  | d | −0.01 | −0.01 | −0.02 | −0.01 | 0.00 | +0.01 | +0.04 | +0.06 |
  | Spread | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |
  | Spread at 100 mV/div | 0.47 | 0.42 | 0.25 | 0.10 | 0.02 | 0.06 | 0.10 | 0.12 |

  - **The trims make the four ADCs equal on the step that they were found on (166 counts), and only there.**
    At 160 counts, the size of the steps in the settings, they are 0.12 % apart, and at 136 counts 0.47 %.
  - It is not a matter of gain. The last row is the same test in the 100 mV/div setting (÷10, gain 0x2D9C):
    all figures agree within 0.01 %. Steps read two or three times agree within 0.01 %.
  - So each ADC has its own curve over the scale. ADC a reads 0.34 counts less than the mean on a step of
    136 counts (levels of ±68) and the same as the mean at 166 (±83).
    - A third of a count is what the non-linearity of an 8-bit converter may be. Gain and offset trims
      cannot take it out, and nothing is wrong [inferred].
  - This answers the open point of §11.15. Record 2 was trimmed on 152 counts and has 0.1 % at 156 to 163
    counts. Record 3 was trimmed on 157 counts, inside the range of its settings, and has 0.02 to 0.04 %
    there [inferred for records 2 and 3; they were not put through this test].
  - The mean of the four ADCs has a curve of its own as well, which this test cannot show. A tenth of a
    count on a step of 160 is 0.06 %. About that is the floor of every figure of this method [inferred].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured twice (first and second
  part of the run). The second is the one in use.

  | Ratio | Mean | The 8 runs | Scatter (sd) | First measurement | Its scatter |
  |---|---|---|---|---|---|
  | ÷10 against ÷1 | **9.8519** | 9.8448 to 9.8582 | 0.057 % | 9.8531 | 0.055 % |
  | ÷100 against ÷10 | **9.8526** | 9.8443 to 9.8634 | 0.067 % | 9.8537 | 0.070 % |

  - ÷100 = **97.07** (first measurement: 97.09).
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x0EA7 with
    level 0x3333 (9.8510) and gain 0x2730 with 0x2333 (9.8527) for ÷10; gain 0x2701 with 0x3FFF at ×1
    (9.8579) and gain 0x182D with 0x3333 at ×5 (9.8474) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  |---|---|---|---|---|---|---|---|---|
  | ÷10 against ÷1, first | 9.8591 | 9.8525 | 9.8484 | 9.8477 | 9.8460 | 9.8579 | 9.8595 | 9.8540 |
  | ÷10 against ÷1, second | 9.8581 | 9.8534 | 9.8464 | 9.8462 | 9.8448 | 9.8582 | 9.8572 | 9.8506 |
  | ÷100 against ÷10, first | 9.8481 | 9.8634 | 9.8604 | 9.8527 | 9.8457 | 9.8451 | 9.8556 | 9.8586 |
  | ÷100 against ÷10, second | 9.8535 | 9.8594 | 9.8634 | 9.8551 | 9.8443 | 9.8516 | 9.8478 | 9.8460 |

  - **The ÷10 runs come back place by place:** the second measurement repeats the first within 0.035 %
    (sd of the differences 0.014 %), while the 8 places are 0.14 % apart. So that scatter is not noise. It
    belongs to the levels that a run touches: the curve of the ADCs again [inferred].
    - So the mean of 8 runs is not better than about 0.05 %. §11.14 and §11.15 took the scatter for noise and
      stated 0.02 to 0.025 %.
  - The ÷100 against ÷10 runs do not come back so well: differences up to 0.13 % (sd 0.068 %), about as
    much as the runs of one measurement differ. Why they scatter more than the ÷10 runs is [open].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against channel 2, % | Against channel 3, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|---|
  | 0x0000 | 8.88 | +8.9 | +2.3 | 17.98 | 46.65 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7575 |
  | 0x0400 | 8.86 | +8.7 | +2.0 | 17.98 | 46.66 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7578 |
  | 0x0800 | 8.87 | +8.7 | +2.1 | 18.00 | 46.72 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7577 |
  | 0x0C00 | 9.01 | +8.1 | +2.9 | 18.23 | 47.36 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7573 |
  | 0x1000 | 10.38 | +5.7 | +9.2 | 21.01 | 54.56 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7594 |
  | 0x1400 | 14.41 | +4.4 | +10.4 | 29.15 | 75.77 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7583 |
  | 0x1800 | 18.72 | +5.9 | +8.3 | 37.92 | 98.67 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7553 |
  | 0x1C00 | 26.38 | +5.1 | +8.7 | 53.18 | 138.62 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7578 |
  | 0x2000 | 34.09 | +5.7 | +5.5 | 69.03 | 179.89 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7568 |
  | 0x2400 | 47.36 | +6.0 | +5.9 | 96.17 | 250.03 | ÷10 | 7557 |
  | 0x2800 | 62.73 | +5.4 | +3.1 | 127.18 | 330.58 | ÷10 | 7543 |
  | 0x2C00 | 86.62 | +8.0 | +3.6 | 175.35 | 455.16 | ÷10 | 7557 |
  | 0x3000 | 112.29 | +4.0 | +0.8 | 227.31 | 590.46 | ÷10 | 7564 |
  | 0x3400 | 118.70 | +1.9 | +0.1 | 240.15 | 623.10 | ÷10 | 7565 |
  | 0x3800 | 119.17 | +1.6 | −0.1 | 241.22 | 627.40 | ÷10 | 7566 |
  | 0x3C00 | 119.26 | +1.6 | −0.1 | 241.22 | 627.22 | ÷10 | 7566 |
  | 0x3FFF | 119.16 | +1.5 | −0.1 | 241.29 | 626.33 | ÷10 | 7566 |

  - ×1 runs from 284 to 3816 counts per volt, a factor of 13.5 (channel 2: 14.4, channel 3: 13.7). The DAC
    acts between 0x0C00 and 0x3400 here too.
  - **×2 = 2.025** (2.016 to 2.031) and **×5 = 5.262** (5.249 to 5.279), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within 0.32 %.
  - Against channel 2 the ×1 curve runs from +1.5 % (code 0x3FFF) to +8.9 % (0x0000), against channel 3
    from −0.1 % (0x3FFF) to +10.4 % (0x1400). The three hybrids agree within 2 % from 0x3400 up and
    differ most in the middle of the range.
- **The offset DAC [measured]:** −62.4 µV per step at the input of the hybrid (−62.6 to −62.3 over the gain codes;
  ×2 −62.2, ×5 −61.8). Channels 2 and 3 have −61.9 and −61.8.
  - With the offset DAC at 0x1FFF the level is 0.2 counts − 39.5 mV × the hybrid sensitivity (within 2.7
    counts over the ×1 curve). So this amplifier has −39.5 mV of its own offset.
  - So the zero-offset code is far from 0x1FFF here: 7543 to 7594 at ×1 and 7541 to 7606 at ×5, about
    623 steps under it.
  - **The step from 0x1FFF to 0x2000 is a plain step on this channel:** −0.106 counts, against −0.114 for the
    mean of the 14 other steps (sd 0.012). That is 0.93 of a plain step.
    - Read at ÷10, ×5, gain 0x1000 (1,746 counts per volt), ground level on the BNC, 16 codes round the
      carry, 32 passes up and down (`ocarry.py 3 1000 32`).
    - The gain of 2 mV/div cannot be used for it here: with the zero 623 steps away, the codes round 0x2000
      put the level off the scale.
    - So the heavy top bit of §11.15 (1.9 steps) belongs to the offset DAC of channel 3, not to the type.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2D23 | −0.01 | ÷100, 164.8 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2DA8 | 0.00 | ÷10, 162.8 at 0x2800 | – | – | – | – |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2DD1 | 0.00 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | +0.03 | 7563 | −0.1999 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x24A3 | 0.00 | ÷10, 162.4 at 0x3FFF | 160.4 at 0x2333 | +0.04 | 7553 | −0.1000 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x18DC | −0.01 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | −0.01 | 7556 | −0.0399 |
  | 100 mV | ÷10, ×1 | 3152.6 | 0x2D9C | 0.00 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | +0.04 | 7560 | −0.1973 |
  | 200 mV | ÷10, ×1 | 1576.3 | 0x2475 | 0.00 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | +0.02 | 7553 | −0.0989 |
  | 500 mV | ÷10, ×1 | 630.5 | 0x18AE | +0.01 | ÷1, 158.0 at 0x2800 | 63.9 at 0x3FFF | −0.15 | 7563 | −0.0397 |
  | 1 V | ÷100, ×1 | 3106.1 | 0x2D6A | +0.02 | ÷10, 158.0 at 0x2FFF | 32.2 at 0x3FFF | +0.53 | 7559 | −0.1950 |
  | 2 V | ÷100, ×1 | 1553.1 | 0x2447 | 0.00 | ÷10, 157.6 at 0x3FFF | 16.2 at 0x3FFF | +1.05 | 7551 | −0.0972 |
  | 5 V | ÷100, ×1 | 621.2 | 0x187F | 0.00 | ÷1, 155.6 at 0x2800 | 6.5 at 0x3FFF | +1.00 | 7556 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.6 | 0x0EF0 | +0.01 | ÷1, 155.6 at 0x2FFF | 3.2 at 0x3FFF | +0.51 | 7598 | −0.0193 |

  - "Check in the setting": 10 mV to 200 mV/div within 0.04 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.17 counts at most.
  - 2 mV and 5 mV/div got no check in the setting in this run (noise, below). The closure test read 5 mV/div
    in the setting: +0.03 %.
  - The codes are 168 to 301 under those of channel 2 and 52 to 392 under those of channel 3.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2D23 | – | 0x2333: 162.72, −0.01 | 0x3FFF: 164.60, −0.14 |
  | 5 mV | 0x2DA8 | 0x20CD: 160.68, +0.03 | 0x2800: 162.75, −0.01 | – |
  | 10 mV | 0x2DD1 | 0x2199: 159.92, +0.02 | 0x2FFF: 162.67, −0.01 | – |
  | 20 mV | 0x24A3 | 0x2333: 160.39, +0.04 | 0x3FFF: 162.38, −0.01 | – |
  | 50 mV | 0x18DC | 0x2800: 160.33, −0.01 | – | – |
  | 100 mV | 0x2D9C | 0x2199: 157.59, +0.05 | 0x2FFF: 160.24, −0.02 | – |
  | 200 mV | 0x2475 | 0x2333: 158.03, +0.05 | 0x3FFF: 159.99, 0.00 | – |
  | 500 mV | 0x18AE | 0x2800: 157.98, 0.00 | – | – |
  | 1 V | 0x2D6A | 0x2199: 155.31, +0.07 | 0x2FFF: 157.95, +0.03 | – |
  | 2 V | 0x2447 | 0x2333: 155.68, +0.03 | 0x3FFF: 157.62, −0.01 | – |
  | 5 V | 0x187F | 0x2800: 155.64, −0.01 | – | – |
  | 10 V | 0x0EF0 | 0x2FFF: 155.56, −0.01 | – | – |

  - All 20 readings: −0.14 to +0.07 %, mean 0.00 %, rms 0.04 % (channel 3: −0.12 to +0.11 %, rms 0.06 %;
    channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: 0x20CD +0.03, 0x2199 +0.05, 0x2333 +0.03, 0x2800 −0.01, 0x2FFF 0.00, 0x3FFF −0.04.
  - Mean by attenuator: ÷1 +0.02 (11), ÷10 −0.01 (8), ÷100 −0.14 (1).
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the three inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 2 | −0.055 | −0.07 to −0.03 | 9.8530 | 9.8477 |
  | Channel 3 | +0.007 | −0.03 to +0.03 | 9.8477 | 9.8484 |
  | Channel 4 | +0.047 | +0.03 to +0.07 | 9.8519 | 9.8565 |

  - "÷10 by the pairs": the factor that would bring the two readings together.
  - The mean of the three inputs is 0.00 %. So the CAL levels, which all three share, are not the cause.
  - On channels 2 and 4 all seven pairs have one sign, and the two signs are opposite. So the gap belongs to
    the input: to its ÷10 factor by the tiles, or to its ADCs, which read the two steps of a pair at
    different levels.
    - §11.15 put the gap of channel 2 into its ÷10 factor. That stays possible. The curve of the ADCs
      explains a gap of this size as well, and the test above shows that it is there [inferred].
  - So the ÷10 factors are good to about 0.05 %. They and the codes were left as they are.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 3`). The code 0x2D23, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

  | Through | The 12 readings | Mean | sd |
  |---|---|---|---|
  | ÷10, level 0x2333 | −0.09 0.00 +0.09 −0.16, −0.08 +0.07 +0.01 +0.08, −0.02 −0.01 −0.05 −0.04 | −0.02 | 0.07 |
  | ÷100, level 0x3FFF | −0.20 −0.02 −0.13 −0.05, −0.05 −0.18 −0.20 −0.15, −0.09 −0.06 −0.19 −0.11 | −0.12 | 0.07 |

  - There is no trend over the 30 s after a change of the path. So one reading scatters by 0.07 % (sd)
    at this gain: 0.12 counts on a step of 163.
  - The tuning of this code ended on one reading through ÷100, −0.01 %. The closure test read −0.14 %. Both
    are single readings of this scatter.
  - **Between the two paths lie 0.10 %**, more than the scatter leaves (0.03 % for the difference of the
    two means). The code is right through ÷10 and 0.12 % low through ÷100.
    - Channels 2 and 3 have −0.06 and −0.03 % there in the closure test, one reading each.
    - So the ÷100 factor is good to about 0.1 %. The code was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 3`), ground level on the BNC:

  | Gain of | Through | rms, counts | rms at the hybrid, mV | Peaks from the mean, counts | Largest lines, counts |
  |---|---|---|---|---|---|
  | 2 mV/div (×5, 0x2D23) | ÷1 | 4.76 | 0.30 | −110 to +105 | 12.0 MHz 2.4, 40.0 MHz 2.1, 24.0 MHz 1.5, 8.0 MHz 1.2 |
  |  | ÷10 | 3.00 | 0.19 | −14 to +16 | 17 kHz 0.4, 40.0 MHz 0.3 |
  | 5 mV/div (×2, 0x2DA8) | ÷1 | 2.23 | 0.35 | −41 to +46 | 40.0 MHz 1.1, 12.0 MHz 1.0 |
  |  | ÷10 | 1.57 | 0.24 | −7 to +7 | 50.0 MHz 0.2, 25.0 MHz 0.2 |

  - Peaks: the largest single samples in 8 records of 20,000 samples. Lines: the largest in the spectrum of
    one record of 65,536 samples.
  - Through ÷1 the rms and the lines are those of channel 3 (4.6 counts rms at 2 mV/div).
  - The peaks are rare single samples. At 2 mV/div the record of 65,536 samples had −47 to +58 counts and
    the 8 records together −110 to +105 (channel 3: −42 to +77 in one record of 20,000 samples). So no
    difference between the two inputs shows in this.
  - Through ÷10 the lines and the peaks are gone. So they come in on the cable, as on the other inputs.
  - At 5 mV/div the step of 160 counts and peaks of 46 just fill the 254 counts of the scale. So it is a
    matter of chance whether a record touches the end. The check in the calibration run got no reading, the
    closure test got one.
  - **The first run stopped at the check of 2 mV/div.** The centring routine could not hold the level
    (`centre: stuck`), as in the first closure run of §11.15, and the run ended there.
    - Now the routine raises `gcal.Stuck`, and `Cal.stepm` takes that as a reading off the scale. After three
      attempts the setting goes without a check.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | +0.22 | +0.09 | +0.08 | +0.06 | +0.05 | +0.05 | +0.05 | +0.02 |
  | 20 mV/div: ÷1, level 0x2333 | +0.13 | +0.10 | +0.10 | +0.06 | +0.06 | +0.04 | +0.04 | +0.02 |

  - Mean over the plateau from 5 µs on: +0.06 % and +0.05 %. So the steady levels stand for the square wave
    on this input too.
  - This ÷10 path has no slow tail either. Both positions show a small excess right after the edge, as on
    channel 3: +0.22 and +0.13 % from 5 to 20 µs.
- **How exact [inferred]:** about 0.1 % against the CAL level of 1.000 V from 5 mV to 500 mV/div. About
  0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 % in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 4 at 200 mV/div: front end 3 = 0x407E00, gain 0x2475, offset 0x20A8 (0 V at −2.5
  divisions). Record 4 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 4 reads −85
  to 85.
  - Channels 2 and 3 are as §11.14 and §11.15 left them, with their BNCs open. Front end 0 is untouched
    (0x107E00).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame3.json` (first part:
  `cal_frame3_run1.json`), `closure_frame3.json`, `sqcheck_frame3*.json`, `ocarry_frame3.json`,
  `noise_frame3.json`, `adcstep_frame3*.json`, `rep_frame3_0.002.json` and the logs of the runs.
  - Changed: `gcal.py` (`Stuck`; `Cal.stepm` as said above; new `Cal.look` for the noise of a record and
    `Cal.leave` for the state left), `oscan.py` (uses them).
  - New tests: `noise.py <frame>`, `adcstep.py <frame> [V/div]`, `rep.py <frame> [V/div]`.
- **Open:**
  - Done since: the channel 1 input, with the trims found on a step of 160 counts (§11.17). Its four ADCs
    are 0.02 to 0.03 % apart in the settings.
  - The same trims for records 2, 3 and 4, and `adcstep.py` on records 2 and 3 (each needs the cable on its
    BNC again).
  - The 0.10 % between the ÷10 and the ÷100 reading at the gain of 2 mV/div. Channel 1 does not have it
    (§11.17).
  - The carry of the offset DAC at 0x2000 on channel 2 (channel 1: 1.48 steps, §11.17), and the other
    carries.
  - The excess of 0.13 to 0.22 % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.852 and
    97.07), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.

## 11.17 Gain calibration with the CAL signal: the channel 1 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 1 BNC: front end 0, record channel 1
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for the other three inputs (§11.14 to
    §11.16).
  - The instrument had been on for about 5 hours. One run (`fecal.py 0 --trim160`), 25 minutes, no errors and no
    stop.
  - **New: the ADC trims are found on a step of 160 counts** (`--trim160`), the size of the steps in the
    settings. By §11.16 the trims make the four ADCs equal only on the size of step that they are found on.
  - This is the last of the four inputs. All four have gain codes now (table below).
- **The result against the other three inputs [measured]:**

  | | Channel 1 input | Channel 4 (§11.16) | Channel 3 (§11.15) | Channel 2 (§11.14) |
  |---|---|---|---|---|
  | ÷10 | 9.8595 | 9.8519 | 9.8477 | 9.8530 |
  | ÷100 against ÷10 | 9.8567 | 9.8526 | 9.8673 | 9.8499 |
  | ÷100 | 97.18 | 97.07 | 97.17 | 97.05 |
  | Gain step ×2 | 2.016 | 2.025 | 2.039 | 1.984 |
  | Gain step ×5 | 5.114 | 5.262 | 5.291 | 5.125 |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.49 to 117.76 | 8.88 to 119.16 | 8.68 to 119.33 | 8.15 to 117.39 |
  | Offset DAC, µV per step at the hybrid input | −62.5 | −62.4 | −61.8 | −61.9 |
  | Offset of the amplifier, mV | −24.0 | −39.5 | −5.1 | +32.6 |
  | Offset code for 0 V on 0 counts, ×1 | 7803 to 8034 | 7543 to 7594 | 8112 to 8205 | 8754 to 9127 |
  | Offset DAC: the step into 0x2000, in plain steps | 1.48 | 0.93 | 1.9 | – |
  | ADC trims found on a step of, counts | 160 | 166 | 152 | 157 |
  | The four ADCs in the settings to 200 mV/div, % apart | 0.02 to 0.03 | 0.11 to 0.12 | 0.08 to 0.13 | 0.02 to 0.04 |

  - The four ÷10 factors lie within 0.12 % and the four ÷100 factors within 0.14 %. This input has the
    largest of both.
  - Two hybrids differ by up to 20 % at one gain code (below), and the offsets of the four amplifiers span
    72 mV. So each input needs its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 1)**, ÷1, ×1, gain 0x1000, a step of 160 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 160.01 | 159.76 | 159.69 | 160.19 | 0.49 (0.3 %) |
  | Gain code found | 0x1FF | 0x203 | 0x204 | 0x1FC | |
  | Offset code found | 0x20D | 0x1FF | 0x200 | 0x1F5 | |
  | Step with these codes | 159.87 | 159.90 | 159.91 | 159.92 | 0.05 (0.03 %) |

  - The middle of the step: 1.55 counts apart before, 0.03 after. Three passes, as for the other records.
  - The amplitude code 0x2E0B gives the step of 160 counts. The plain run would have used 0x2E1A, a step
    of 160.65 counts: the gain of this hybrid at 0x1000 puts it there. So on this input the option changed
    little. On channels 2, 3 and 4 the plain step was 157, 152 and 166 counts.
  - **In the settings from 5 mV to 200 mV/div the four are 0.02 to 0.03 % apart**, against 0.1 % on records
    2 and 4. No ADC is more than 0.02 % from the mean of the four there.
- **The four ADCs against the size of the step [measured]** (`adcstep.py 0`), as in §11.16: steps of 136 to
  184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the four,
  in %:

  | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
  |---|---|---|---|---|---|---|---|---|
  | ADC a | +0.06 | −0.02 | −0.03 | −0.02 | +0.02 | +0.04 | +0.07 | +0.06 |
  | b | +0.15 | +0.08 | +0.01 | 0.00 | 0.00 | +0.01 | +0.07 | +0.16 |
  | c | −0.09 | −0.09 | −0.03 | +0.01 | +0.01 | 0.00 | 0.00 | +0.04 |
  | d | −0.12 | +0.03 | +0.06 | +0.01 | −0.03 | −0.05 | −0.15 | −0.26 |
  | Spread | 0.27 | 0.17 | 0.10 | 0.03 | 0.06 | 0.08 | 0.22 | 0.43 |
  | Spread at 100 mV/div | 0.26 | 0.16 | 0.09 | 0.02 | 0.06 | 0.09 | 0.23 | 0.43 |
  | Spread on record 4 (§11.16) | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |

  - **The four are closest at 160 counts, the step of the trims:** 0.03 % apart there, 0.27 % at 136 counts
    and 0.43 % at 184. Record 4, trimmed on 166 counts, has its least at 166 (last row). So the place of
    the least follows the step of the trims, as §11.16 inferred.
  - The row "at 100 mV/div" is the same test in that setting (÷10, gain 0x2FEC): all figures agree within
    0.01 %. Steps read two or three times agree within 0.01 %.
  - The curves of the single ADCs show here too: on a step of 184 counts (levels of ±92) ADC d reads 0.49
    counts less than the mean and b 0.30 counts more.
  - So the steps that the calibration reads, 155 to 165 counts, are the same on the four ADCs within
    0.03 %. A signal of another size still meets the curves: up to 0.8 counts between two ADCs on the
    steps tried. A table for each ADC could take that out [open].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured once.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **9.8595** | 9.8529 to 9.8635 | 0.041 % |
  | ÷100 against ÷10 | **9.8567** | 9.8515 to 9.8621 | 0.030 % |

  - ÷100 = **97.18**.
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x0DAD with
    level 0x3333 (9.8598) and gain 0x288D with 0x2333 (9.8593) for ÷10; gain 0x285A with 0x3FFF at ×1
    (9.8579) and gain 0x1802 with 0x3333 at ×5 (9.8555) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  |---|---|---|---|---|---|---|---|---|
  | ÷10 against ÷1 | 9.8619 | 9.8600 | 9.8539 | 9.8633 | 9.8529 | 9.8595 | 9.8614 | 9.8635 |
  | ÷100 against ÷10 | 9.8555 | 9.8571 | 9.8621 | 9.8569 | 9.8586 | 9.8560 | 9.8559 | 9.8515 |

  - By §11.16 the scatter of such runs is not all noise, so the factors are good to about 0.05 % (÷10) and
    0.1 % (÷100), as on the other inputs [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against ch 4, % | ch 3, % | ch 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|---|---|
  | 0x0000 | 8.49 | −4.4 | −2.2 | +4.1 | 17.12 | 43.37 | ÷1 | 8033 |
  | 0x0400 | 8.49 | −4.3 | −2.3 | +4.1 | 17.12 | 43.38 | ÷1 | 8033 |
  | 0x0800 | 8.52 | −3.9 | −1.9 | +4.4 | 17.19 | 43.56 | ÷1 | 8034 |
  | 0x0C00 | 8.95 | −0.7 | +2.3 | +7.4 | 18.04 | 45.74 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8019 |
  | 0x1000 | 11.38 | +9.6 | +19.7 | +15.9 | 22.94 | 58.15 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7951 |
  | 0x1400 | 15.09 | +4.7 | +15.7 | +9.4 | 30.43 | 77.20 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7842 |
  | 0x1800 | 19.00 | +1.5 | +10.0 | +7.5 | 38.30 | 97.26 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7815 |
  | 0x1C00 | 26.05 | −1.3 | +7.3 | +3.8 | 52.38 | 133.23 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7820 |
  | 0x2000 | 32.66 | −4.2 | +1.1 | +1.2 | 65.80 | 167.15 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7803 |
  | 0x2400 | 43.56 | −8.0 | −2.6 | −2.5 | 88.05 | 223.31 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7818 |
  | 0x2800 | 57.36 | −8.6 | −5.7 | −3.6 | 115.74 | 293.60 | ÷10 | 7823 |
  | 0x2C00 | 72.89 | −15.9 | −12.8 | −9.1 | 147.16 | 373.03 | ÷10 | 7825 |
  | 0x3000 | 99.34 | −11.5 | −10.8 | −8.0 | 199.77 | 507.53 | ÷10 | 7830 |
  | 0x3400 | 115.07 | −3.1 | −3.0 | −1.2 | 231.88 | 587.73 | ÷10 | 7827 |
  | 0x3800 | 117.53 | −1.4 | −1.4 | +0.2 | 236.90 | 601.27 | ÷10 | 7826 |
  | 0x3C00 | 117.80 | −1.2 | −1.3 | +0.4 | 237.34 | 601.38 | ÷10 | 7826 |
  | 0x3FFF | 117.76 | −1.2 | −1.3 | +0.3 | 237.30 | 602.34 | ÷10 | 7827 |

  - ×1 runs from 272 to 3770 counts per volt, a factor of 13.9 (channel 2: 14.4, channel 3: 13.7, channel 4:
    13.5). The DAC acts between 0x0C00 and 0x3400 here too.
  - **×2 = 2.016** (2.011 to 2.021) and **×5 = 5.114** (5.105 to 5.127), the same at all 17 codes.
  - The seven top points of ×1, taken through ÷1 as well, agree within 0.45 %. The largest is at 0x3000,
    where the ÷1 reading is a step of 174 counts under 34 counts of noise peak to peak. The others
    agree within 0.21 %. The table has the ÷10 readings.
  - Against channel 4 the ×1 curve runs from −15.9 % (code 0x2C00) to +9.6 % (0x1000), against channel 3
    from −12.8 % (0x2C00) to +19.7 % (0x1000), against channel 2 from −9.1 % (0x2C00) to +15.9 %
    (0x1000).
    - **So two hybrids differ by up to 20 % at one gain code.** §11.16 had 10 % from three inputs.
    - This hybrid is the highest of the four from 0x1000 to 0x1800 and the lowest from 0x2400 to 0x3400. The
      four agree within 2 % from 0x3800 up.
- **The offset DAC [measured]:** −62.5 µV per step at the input of the hybrid (−63.1 to −62.3 over the gain codes;
  ×2 −62.4, ×5 −61.9). Channels 2, 3 and 4 have −61.9, −61.8 and −62.4.
  - With the offset DAC at 0x1FFF the level is 2.2 counts − 24.0 mV × the hybrid sensitivity (within 2.4
    counts over the ×1 curve). So this amplifier has −24.0 mV of its own offset.
  - The zero-offset code is 7803 to 8034 at ×1 and 7757 to 7919 at ×5: 157 to 434 steps under 0x1FFF.
  - **The step from 0x1FFF to 0x2000 is 1.48 plain steps on this channel:** −0.285 counts, against −0.192
    for the mean of the 14 other steps (sd 0.018).
    - Read at ÷10, ×5, gain 0x1800 (3,112 counts per volt), ground level on the BNC, 16 codes round the
      carry, 32 passes up and down (`ocarry.py 0 1800 32`). The levels lie at −82.3 to −85.3 counts
      there.
    - The gain of 2 mV/div cannot be used here either: the zero is about 381 steps away, and a step is 1
      count at that gain.
    - So three offset DACs have three weights of that bit: 1.9 (channel 3), 1.48 (channel 1) and
      0.93 (channel 4) plain steps. Here the excess is 30 µV at the hybrid: 0.5 counts at the gain of
      2 mV/div. Channel 2 is not measured.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2FD4 | −0.05 | ÷100, 164.6 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x300A | +0.01 | ÷10, 162.7 at 0x2800 | 160.7 at 0x20CD | +0.04 | 7828 | −0.4001 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x3023 | −0.07 | ÷10, 162.4 at 0x2FFF | 159.8 at 0x2199 | −0.05 | 7829 | −0.2005 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x25C8 | −0.01 | ÷10, 162.3 at 0x3FFF | 160.3 at 0x2333 | −0.03 | 7825 | −0.1003 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x18B2 | −0.01 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | 0.00 | 7811 | −0.0399 |
  | 100 mV | ÷10, ×1 | 3155.1 | 0x2FEC | −0.03 | ÷10, 160.2 at 0x2FFF | 160.2 at 0x2FFF | −0.02 | 7821 | −0.1979 |
  | 200 mV | ÷10, ×1 | 1577.5 | 0x2595 | −0.01 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | 0.00 | 7816 | −0.0988 |
  | 500 mV | ÷10, ×1 | 631.0 | 0x1884 | +0.01 | ÷1, 158.1 at 0x2800 | 64.1 at 0x3FFF | +0.19 | 7810 | −0.0397 |
  | 1 V | ÷100, ×1 | 3109.8 | 0x2FB4 | −0.01 | ÷10, 158.0 at 0x2FFF | 32.1 at 0x3FFF | +0.44 | 7819 | −0.1949 |
  | 2 V | ÷100, ×1 | 1554.9 | 0x2563 | +0.01 | ÷10, 157.7 at 0x3FFF | 16.1 at 0x3FFF | +0.61 | 7814 | −0.0977 |
  | 5 V | ÷100, ×1 | 622.0 | 0x1853 | −0.02 | ÷1, 155.8 at 0x2800 | 6.5 at 0x3FFF | +0.82 | 7805 | −0.0391 |
  | 10 V | ÷100, ×1 | 311.0 | 0x0DDE | 0.00 | ÷1, 155.8 at 0x2FFF | 3.2 at 0x3FFF | +0.20 | 7989 | −0.0195 |

  - "Check in the setting": 5 mV to 200 mV/div within 0.05 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.14 counts at most.
  - 2 mV/div got no check in the setting: a step of 160 counts and the noise peaks at that gain (below) do
    not fit the scale. The code was tuned through ÷100.
  - 5 mV/div got its check in this run (+0.04 %). On channel 4 it got none.
  - The codes of this input minus those of channel 4: +689 at 2 mV/div to −274 at 10 V/div. Minus those of
    channel 3: +622 to −666. Minus those of channel 2: +388 to −512. The curves cross, so there is no
    single sign.
- **The gain codes of the four inputs [measured]**, for 32 counts per division at 100 MS/s on four channels
  (§11.14 to this section):

  | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
  |---|---|---|---|---|---|---|
  | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
  | Channel 1 | 0x2FD4 | 0x300A | 0x3023 | 0x25C8 | 0x18B2 | 0x2FEC |
  | Channel 2 | 0x2E50 | 0x2ECD | 0x2EAA | 0x254E | 0x1984 | 0x2E72 |
  | Channel 3 | 0x2D66 | 0x2DDC | 0x2E1C | 0x253F | 0x19F1 | 0x2DE8 |
  | Channel 4 | 0x2D23 | 0x2DA8 | 0x2DD1 | 0x24A3 | 0x18DC | 0x2D9C |

  | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
  |---|---|---|---|---|---|---|
  | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
  | Channel 1 | 0x2595 | 0x1884 | 0x2FB4 | 0x2563 | 0x1853 | 0x0DDE |
  | Channel 2 | 0x251F | 0x195A | 0x2E3D | 0x24F0 | 0x192E | 0x0FDE |
  | Channel 3 | 0x2511 | 0x19C4 | 0x2DB8 | 0x24EA | 0x199B | 0x1078 |
  | Channel 4 | 0x2475 | 0x18AE | 0x2D6A | 0x2447 | 0x187F | 0x0EF0 |

- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2FD4 | – | 0x2333: 162.75, +0.09 | 0x3FFF: 164.63, −0.01 |
  | 5 mV | 0x300A | 0x20CD: 160.75, +0.08 | 0x2800: 162.66, +0.01 | – |
  | 10 mV | 0x3023 | 0x2199: 159.81, −0.05 | 0x2FFF: 162.44, −0.07 | – |
  | 20 mV | 0x25C8 | 0x2333: 160.30, −0.02 | 0x3FFF: 162.25, −0.02 | – |
  | 50 mV | 0x18B2 | 0x2800: 160.36, 0.00 | – | – |
  | 100 mV | 0x2FEC | 0x2199: 157.59, −0.03 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x2595 | 0x2333: 158.03, −0.03 | 0x3FFF: 159.98, −0.01 | – |
  | 500 mV | 0x1884 | 0x2800: 158.11, 0.00 | – | – |
  | 1 V | 0x2FB4 | 0x2199: 155.37, −0.01 | 0x2FFF: 157.99, +0.01 | – |
  | 2 V | 0x2563 | 0x2333: 155.79, −0.02 | 0x3FFF: 157.70, 0.00 | – |
  | 5 V | 0x1853 | 0x2800: 155.80, −0.02 | – | – |
  | 10 V | 0x0DDE | 0x2FFF: 155.74, −0.01 | – | – |

  - All 20 readings: −0.07 to +0.09 %, mean −0.01 %, rms 0.04 %.
    - Channel 4: −0.14 to +0.07 %, rms 0.04 %. Channel 3: −0.12 to +0.11 %, rms 0.06 %.
      Channel 2: −0.10 to +0.03 %, rms 0.04 %.
  - Mean by level: 0x20CD +0.08, 0x2199 −0.03, 0x2333 0.00, 0x2800 0.00, 0x2FFF −0.02, 0x3FFF −0.01.
  - Mean by attenuator: ÷1 −0.01 (11), ÷10 0.00 (8), ÷100 −0.01 (1).
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the four inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 1 | +0.003 | −0.02 to +0.07 | 9.8595 | 9.8598 |
  | Channel 2 | −0.055 | −0.07 to −0.03 | 9.8530 | 9.8477 |
  | Channel 3 | +0.007 | −0.03 to +0.03 | 9.8477 | 9.8484 |
  | Channel 4 | +0.047 | +0.03 to +0.07 | 9.8519 | 9.8565 |

  - This input has no gap, like channel 3.
  - The mean of the four inputs is 0.00 %. So the CAL levels are not the cause of the gaps of channels 2
    and 4, as §11.16 said from three inputs.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 0`). The code 0x2FD4, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

  | Through | The 12 readings | Mean | sd |
  |---|---|---|---|
  | ÷10, level 0x2333 | −0.09 −0.04 −0.05 +0.05, −0.02 −0.14 −0.10 +0.08, −0.02 +0.01 −0.04 −0.08 | −0.04 | 0.06 |
  | ÷100, level 0x3FFF | −0.07 −0.04 −0.05 −0.09, −0.07 +0.03 −0.11 −0.16, +0.01 −0.09 −0.04 −0.05 | −0.06 | 0.05 |

  - There is no trend over the 31 s after a change of the path. One reading scatters by 0.06 % (sd) at
    this gain: 0.10 counts on a step of 163.
  - **The two paths agree here:** 0.02 % between the two means, where the scatter leaves 0.02 %. So this
    input does not have the 0.10 % of channel 4 between the ÷10 and the ÷100 reading.
  - The mean of the 24 readings is −0.05 %. The tuning ended on one reading of −0.05 % through ÷100. So the
    code is one or two steps of the gain DAC low (a step is 0.03 % there). It was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 0`), ground level on the BNC:

  | Gain of | Through | rms, counts | rms at the hybrid, mV | Peaks from the mean, counts | Largest lines, counts |
  |---|---|---|---|---|---|
  | 2 mV/div (×5, 0x2FD4) | ÷1 | 4.17 | 0.26 | −79 to +56 | 12.0 MHz 2.0, 40.0 MHz 1.5, 8.0 MHz 1.1, 24.0 MHz 1.0 |
  |  | ÷10 | 2.83 | 0.18 | −13 to +12 | 5 kHz 0.6, 24 kHz 0.4 |
  | 5 mV/div (×2, 0x300A) | ÷1 | 2.12 | 0.33 | −38 to +27 | 12.0 MHz 0.8, 40.0 MHz 0.8 |
  |  | ÷10 | 1.41 | 0.22 | −7 to +6 | 12.5 MHz 0.2, 25.0 MHz 0.1 |

  - Peaks and lines as in §11.16: the largest single samples in 8 records of 20,000 samples, the largest
    lines in the spectrum of one record of 65,536 samples.
  - Through ÷1 the rms is a little under that of channel 4 (4.76 counts at 2 mV/div, 2.23 at 5 mV/div). The
    lines at 12 and 40 MHz are there as well.
  - Through ÷10 the lines and the rare peaks are gone. So they come in on the cable, as on the other inputs.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | −0.70 | −0.14 | +0.05 | +0.07 | +0.07 | +0.06 | +0.05 | +0.05 |
  | 20 mV/div: ÷1, level 0x2333 | +0.05 | +0.08 | +0.08 | +0.06 | +0.05 | +0.02 | +0.04 | +0.02 |

  - Mean over the plateau from 5 µs on: +0.02 % and +0.04 %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has a tail, as that of channel 2:** the step is 0.70 % short from 5 to 20 µs after the
    edge and 0.14 % short up to 50 µs, and right after that. Channel 2 has 0.48 and 0.10 % (§11.14).
  - Through ÷1 there is no tail, and no excess: +0.05 % from 5 to 20 µs.
  - So the inputs go in pairs. Channels 1 and 2 have the tail through ÷10 and nothing through ÷1. Channels 3
    and 4 have an excess of 0.13 to 0.28 % in both positions and no tail.
    - A tail through ÷10 alone points at the compensation of that divider [inferred].
- **How exact [inferred]:** as on the other inputs. About 0.1 % against the CAL level of 1.000 V from 5 mV
  to 500 mV/div. About 0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 %
  in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    tail of the ÷10 path is not corrected: from 100 mV to 500 mV/div the first 20 µs after an edge read
    0.70 % short. The ÷100 path was not put through that test.
- **State left:** channel 1 at 200 mV/div: front end 0 = 0x107E00, gain 0x2595, offset 0x21B3 (0 V at −2.5
  divisions). Record 1 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 1 reads −83
  to 84.
  - Channels 2, 3 and 4 are as §11.14 to §11.16 left them, with their BNCs open.
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame0.json`, `closure_frame0.json`,
  `sqcheck_frame0*.json`, `ocarry_frame0.json`, `noise_frame0.json`, `adcstep_frame0*.json`,
  `rep_frame0_0.002.json` and the logs of the runs.
  - Changed: `fecal.py` has the option `--trim160` (stage 1 sets the amplitude DAC for a step of 160 counts
    before it finds the trims; the result file says `trim160`).
  - New: `pre.py` prints the front-end words and the range of two records of every channel. It changes no
    setting.
- **Open:**
  - Records 2, 3 and 4 with trims found on 160 counts, and `adcstep.py` on records 2 and 3. Each needs the
    cable on its BNC again.
  - The curve of each ADC for steps of other sizes: a table for each ADC.
  - The tail of the ÷10 path of this channel and of channel 2, and the ÷100 paths.
  - The carry of the offset DAC at 0x2000 on channel 2, and the other carries on all four.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.860 and
    97.18), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.
