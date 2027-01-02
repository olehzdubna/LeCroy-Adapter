# LC584: the inputs

V/div in any steps, 50 Ω, Grounded, probes, the zero correction. Code: `sw/model/lc584.c`, `sw/model/probus.c`, `sw/app/adaptertest/lc584_app.c`.
The front ends themselves: `docs/chips/lc584/front_end.md`; the gain calibration: `docs/log/gain_calibration.md`.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.20 VAR: any V/div from 2 mV to 10 V (2026-12-20)

- **Why:** the 1-2-5 steps go 0.5, 1, 2, 5 V/div; a signal that fills the screen at 700 mV/div is either a third of
  it or off it. The LC584 has a VAR key for this: the VOLTS/DIV knob then steps in about 2 % from the setting.
- **How:** the attenuator and the gain stage stay those of the 1-2-5 setting at or below the value; only the gain
  DAC's code moves (`lc584_vert_var()`, `lc584_var_point()`).
  - The code comes from the gain calibration (§11.14 to §11.17): the hybrid's sensitivity S (counts at the ADC per
    volt at the hybrid) against the gain code, per input and gain step (×1, ×2, ×5). The knots are the tuned 1-2-5
    points (0.05 %) and the 1024-code sweeps of the calibration away from them (300 codes and more):
    18 or 19 knots for ×1, 11 or 12 for ×2 and ×5, codes 0x0C00 to 0x3400.
  - Between knots: a monotone cubic (Fritsch–Carlson, harmonic slopes) of ln S against the code, inverted by
    bisection for S = 32 × attenuation / (V/div). The attenuations (÷9.85, ÷97.1) are measured per input.
  - The offset DAC's code for 0 V and its step per division move with the gain code: both linear between knots.
  - A 1-2-5 value itself still comes from the table, so nothing changes there.
- **Firmware 1220-1830:** `vert <1..4|all> <V/div>` takes any value from 2 mV to 10 V (`0.62`, `620m`); 10 V/div
  is new (÷100, ×1, a low gain code). `vvar584` shows and loads the knots; the calibration file is version 3 with
  them (versions 1 and 2 still load; `M93_CAL_IMAGE_MAX` 8192 bytes). Dated copies of the file
  are in `tools/lc584_proto/calibration/`. `vcal584.py` sends them after the table
  and the trims; `--no-save` leaves out `cal save`.
- **The screen:** the VAR key (bench keyboard V; the channel menu's V/div button) puts the active channel's
  VOLTS/DIV knob on a grid of about 2 % (1.00, 1.02 … 1.98, 2.00, 2.05 … 4.95, 5.0, 5.1 … 9.9 a decade); VAR again
  goes back to the nearest 1-2-5 value. 10 V/div on the LC584 only (`range_max`); VAR on the LC584 only
  (`var_ok`), the 93xx say "VAR: not on this model".
- **On the instrument [measured]:** firmware 1220-1830, the knots sent with `vcal584.py --no-save` (168 knots, not
  saved: `/sd/cal584.bin` is still version 2), the CAL BNC on BNC 1 as a 100 kHz square wave, 20 ns a point.
  `tools/var584.py` compares the step at a VAR value with the step at a neighbouring 1-2-5 value at the same CAL
  amplitude, so the CAL level drops out: error = step / step(ref) × V/div / V/div(ref) − 1.

  | V/div (ref) | CAL | Path | Gain code | Step, counts | Error | Low level (−2.5 div asked) |
  |---|---|---|---|---|---|---|
  | 14 mV (10 mV) | 50 mV | ÷1 | 0x2BB2 | 113.9 | −0.34 % | −0.013 div |
  | 31 mV (20 mV) | 100 mV | ÷1 | 0x1FCE | 103.4 | −0.05 % | −0.039 div |
  | 42 mV (50 mV) | 250 mV | ÷1 | 0x1ACD | 190.0 | −0.53 % | −0.011 div |
  | 70 mV (50 mV) | 250 mV | ÷1 | 0x132C | 115.0 | +0.33 % | −0.034 div |
  | 88 mV (100 mV) | 500 mV | ÷1 | 0x0FFC | 181.3 | −0.08 % | −0.011 div |
  | 140 mV (100 mV) | 500 mV | ÷10 | 0x2B7A | 113.6 | −0.42 % | −0.038 div |
  | 310 mV (200 mV) | 1 V | ÷10 | 0x1F91 | 103.1 | +0.24 % | −0.056 div |
  | 420 mV (500 mV) | 1 V | ÷10 | 0x1AA0 | 75.5 | −0.30 % | −0.020 div |
  | 700 mV (500 mV) | 1 V | ÷10 | 0x12F7 | 45.7 | +0.61 % | −0.042 div |
  | 880 mV (1 V) | 1 V | ÷10 | 0x0FCB | 36.1 | −0.50 % | −0.010 div |
  | 500 mV, 1 V (themselves) | 1 V | | | 63.7, 31.9 | +0.04 %, +0.09 % | −0.003, −0.079 div |

  - From 10 mV to 1 V/div VAR is within ±0.6 % of the 1-2-5 settings next to it. The repeat of the reference
    itself (last row) shows the method's own scatter at these steps: 0.1 %.
  - The 0 V level stays within 0.06 division, like the 1-2-5 settings' (−0.003 to −0.09 division in the same run).
  - The ÷100 path (1 V/div and up) against 1 V/div, the CAL at its 1 V most, 24 frames each (`var584.py --high`):

    | V/div | 1.2 | 1.4 | 1.6 | **2** | 2.5 | 3.1 | 4 | **5** | 7 | 10 |
    |---|---|---|---|---|---|---|---|---|---|---|
    | Step, counts | 26.9 | 22.5 | 19.7 | 15.8 | 12.5 | 10.3 | 7.9 | 6.2 | 4.7 | 3.1 |
    | Error | +0.87 % | −1.42 % | −0.96 % | **−0.97 %** | −1.78 % | +0.46 % | −1.23 % | **−3.07 %** | +2.41 % | −2.07 % |

    The tuned 2 V and 5 V settings (bold) read −1 % and −3 % here too: a step of 3 to 16 counts is only good to a
    few % this way (the ADC's code widths). VAR falls in the same band; a larger source would tell more.
  - The first version of the test split the levels at a quarter of the swing from the middle; that cuts off the
    inner noise tails and read a 6-count step 20 % large. `var584.py` now finds the edges on a running mean and
    averages whole half-periods (0.2 % on a simulated 3.2-count step with 1 count of noise).
- **Saved:** `cal save` wrote the version 3 file with the knots (5268 bytes); `cal load` reads the same knots
  back. scopegui r0.14 with the VAR key and 10 V/div is on the AI-64.
- **Open:** BNC 2 to 4 not checked (their knots come from the same
  calibration runs); the ÷100 path against a source above 1 V; VAR with the ×2 and ×5 stages (2 to 10 mV/div)
  needs a source below the CAL BNC's 50 mV.

## 11.41 50 Ω, Grounded and the probes' coding rings (2026-12-30)

- **Settings:** `vert <n> <V/div> dc50|gnd` besides `dc` and `ac` (docs/20 §2). 50 Ω goes from 2 mV to 1 V/div, /10 from 100 mV/div on.
  Front-end words of input 1: `104d02` (50 Ω /1), `102d02` (/10), `106c02` (Grounded: neither path connected, the 1 MΩ amplifier clamped).
- **Overload:** the overload word is read every 30 ms while an input is at 50 Ω. A hit grounds that input, and the screen shows OVERLOAD.
  The watch needs the command lock, so a long command delays it. The `reboot` command grounds inputs that are at 50 Ω before the reset.
  No false alarm in the measurements below. A real one was not tried: it takes more than 5 V into 50 Ω. That the board drops the path by
  itself is from the manuals of the LC554/LC564 and the 9374 (chips/lc584/max549.md), not measured here [open].
- **Zero and offset** [measured, `tools/lz584.py`, 8 gain codes on each input, nothing driving them]:
  - An offset code moves the trace as far as at 1 MΩ, the other way: ratio -0.974 to -0.990 against the 1 MΩ path measured in the same
    run with the BNC open, -0.988 to -1.004 against the table of §11.20. The two differ by 1.3 % [cause open].
  - zero(50 Ω) = K + zero(1 MΩ) / ratio, with one K for an input: within 11 codes over all three gain steps, with the 1 MΩ zeros measured
    in the same run. /10 and Grounded move it by less than 1.5 codes on average, 3.5 at most.
  - The word 9.3.0 uses for Grounded (ctrl9 and ctrl1 on) keeps the offset DAC's effect and the zero of the 1 MΩ path, within 1 count at
    50 mV/div. So the scope can find its 1 MΩ zeros by itself, whatever is on the BNC (§11.42).
  - Sensitivity: the EEPROM has volts per offset code for both paths, so the ratio gives the 50 Ω path's factor: 0.955 to 0.957 at /1, 9.25 to
    9.27 at /10. It moved by 0.3 % between two runs.
- **With a signal** [measured, input 2, `lz584.py HOST --cal 2`]: the CAL BNC's DC step at 50 Ω over the same step at 1 MΩ, both with the same
  number of divisions. A source of 50.0 Ω would give 0.5:

  | 50 Ω V/div | Step, open | Path | Ratio |
  |---|---|---|---|
  | 1 V | 0.9 V | /10 | 0.4943 (a step of 14 counts only) |
  | 500 mV | 0.9 V | /10 | 0.5038 |
  | 200 mV | 0.9 V | /10 | 0.5047 |
  | 110 mV | 0.9 V | /10 | 0.5066 |
  | 95 mV | 0.9 V | /1 | 0.5083 |
  | 50 mV | 0.4 V | /1 | 0.5046 |
  | 20 mV | 0.15 V | /1 | 0.5045 |
  | 10 mV | 0.05 V | /1 | 0.5032 |

  So 50 Ω reads some 1 % more than half, 1 V/div apart. That is the source's or the path's: a source of 49.1 Ω would do it, its own
  tolerance is not known. Left as it is.
- **Inputs 1, 3 and 4 with the signal** [measured the same day, firmware 1230-1759, the same steps]:

  | Input | 1 V | 500 mV | 200 mV | 110 mV | 95 mV | 50 mV | 20 mV | 10 mV | Mean without 1 V |
  |---|---|---|---|---|---|---|---|---|---|
  | 1 | 0.5042 | 0.5025 | 0.5055 | 0.5052 | 0.5048 | 0.5033 | 0.5067 | 0.5040 | 0.5046 |
  | 3 | 0.4947 | 0.5072 | 0.5029 | 0.5067 | 0.5079 | 0.5044 | 0.5018 | 0.5038 | 0.5050 |
  | 4 | 0.5001 | 0.5110 | 0.5043 | 0.5017 | 0.5070 | 0.5047 | 0.5053 | 0.5029 | 0.5053 |

  Input 2's mean is 0.5051. All four read the same 1 % high, so the cause is common to them: the CAL output with 49 Ω, or an error of the
  method in all four paths [open]. Grounded, 0.9 V at the BNC moves the traces by 0.35 mV at most, at 100 mV/div.
- **Grounded holds:** a 0.9 V step at the BNC moves the trace by 0.02 mV at 2 mV/div, and 1 V of 1 MHz square wave adds nothing to the noise.
- **Kept** by `lz584` and `cal save`, file version 7. Older firmware does not read it; `/sd/cal584.v5` is the file from before.
- **Where the trace lands** (`lz584.py HOST --check`): 23 settings on each input, offsets -2.5, 0 and 2.5 div: at most 0.10 div off.
- **The 1 MΩ zeros of the table are old:** 0 V was up to 20 codes from them. A code is a count at 2 mV/div, so input 4's 15 codes are 0.47 div
  there; nothing at 50 mV/div and up. §11.42 corrects them.
- **Coding rings:** ADC0858 inputs 0 to 3 are BNC 1 to 4 for input 1 [measured; the others by order]. Read twice a second. A PP006 on input 1 reads
  194 or 195 (x10: 174 to 204), an empty BNC 253. Two equal readings set the attenuation; the screen's V/div, offset, level and measurements are
  then those at the probe's tip. 90 scans, none failed. Noise at 2 mV/div is the same with the scans as before them: 2.7 to 3.1 counts rms.

## 11.42 The inputs' zeros by the scope itself (2026-12-30)

- **The drift** [measured, all inputs shut off by the clamp, against the VAR table of 2026-12-14, 8 gain codes at x1, x2 and x5]: 0 V has moved
  by about the same number of offset codes at every gain: +9, +17, +13 and +23 for inputs 1 to 4, within some 3 codes at x5. Where a code
  is less than 0.1 count the figures scatter more, which does not matter there. The attenuator (/1, /10, /100) makes no difference.
- With the clamp the zero is 2 to 4 codes from that of an open input at DC 1 MΩ: 0.1 div at 2 mV/div. A driven input was not compared [open].
- **How:** `lc584_zero_run()` closes the clamp of the inputs' 1 MΩ amplifiers and leaves their coupling and attenuator relays alone; an input at 50 Ω or
  Grounded goes to our Grounded. At x5 it looks for the offset code of 0 counts at three gain codes, for all inputs at a time, and
  keeps the mean of the last two against the table: `zshift`, one number for an input and path. Then every setting comes back with it.
  It is not kept in the calibration file. The 1-2-5 settings now take the VAR table's zeros too, once there is a shift.
- **When** (as OM 12-19, "Automatic Recalibration"): an input's first time on a path, 0.5 s after its last `vert`; when the board's NTC is a degree
  from the last time, a minute later at the soonest; every hour (since firmware 1230-1759 as in §11.46). Not during a sequence or roll, but before one that begins. An input set
  by hand (`lc584 fe`, `gain`, `offset`) is left alone until its next `vert`. A trigger in those 0.1 to 0.2 s is missed.
- `zero584` shows the shifts, `now`, `auto on|off`; `clear` goes back to the tables' zeros, for the tools that measure those tables (`lz584.py` does it).
  On the screen: UTILITIES > SPECIAL MODES > Auto Recal, and the System status page.
- **On the scope** (fw 1230-1215, `tools/zero584.py`, 25.9 °C): ten runs agree within 1.6 codes; 39 to 207 ms each. Inputs 3 and 4 open, the trace's
  distance from its place in div, with the tables' zeros and with those found:

  | V/div | 2 mV | 3.1 mV | 5 mV | 10 mV | 50 mV | 100 mV | 1 V | worst of 13 |
  |---|---|---|---|---|---|---|---|---|
  | 3, DC 1 MΩ, tables | -0.017 | +0.142 | +0.048 | +0.031 | +0.013 | +0.065 | +0.060 | 0.142 |
  | 3, DC 1 MΩ, found | +0.005 | -0.126 | -0.103 | -0.053 | -0.005 | -0.017 | -0.020 | 0.126 |
  | 4, DC 1 MΩ, tables | +0.546 | +0.422 | +0.202 | +0.092 | +0.015 | +0.108 | +0.113 | 0.546 |
  | 4, DC 1 MΩ, found | -0.011 | -0.092 | -0.030 | -0.048 | -0.016 | -0.043 | -0.034 | 0.092 |

  At 50 Ω nothing to gain on that day: worst 0.060 div before, 0.074 after (the table was half a day old). An open input needs 0.15 s after
  the attenuator's relays before it can be measured at 2 mV/div; without that wait it read 0.28 and 0.41 div there.
- **After the clamp opens** [measured, fw 1230-1205]: a driven input (the CAL BNC, 10 mV/div) is back at once, within 0.01 div at DC and
  0.07 div AC coupled. An open one at 2 mV/div is 0.4 div off at DC, 0.1 div after 60 ms, and off the screen AC coupled, 0.1 div after
  100 ms. So nothing is acquired for 100 ms after a run with an input at DC 1 MΩ, 150 ms with one at AC 1 MΩ (fw 1230-1215). The first
  frame of an open input at 2 mV/div is then still 0.10 to 0.16 div from where it settles, against 0.4 div and off the screen.
- With CAL on input 2, the run that was due came once and first, before plain frames (the picture stands for 0.27 s), a sequence of
  10 segments and a roll, and all three worked [measured]. A change of temperature: in the first 3.3 minutes after a
  cold start, the board going from 12 to 19 °C, it ran 7 times without a failure, the last at 19.0 °C [measured 2026-12-30]. Not
  tried: the hourly run, RIS [open].
- **Runs that fail** [measured the same day, fw 1230-1544]: one of the first 13 automatic runs did not find the zeros of inputs 1 and 4
  (`-ERANGE`), and 5 of 100 by hand. The old zeros stay then, and it tried again after a minute only if the temperature asked for
  it. The cause is noise: all inputs had to settle to 1 code in the same pass, within 40 passes, and with a noise of 0.9 codes a
  pass that fails in 5 % of the runs [simulated]. The good runs took 75 to 267 ms, their zeros' sd is 0.44 to 0.51 codes.
- **Drift over a warm-up** [measured the same day]: from 19.0 to about 25 °C the zeros of inputs 1, 3 and 4 moved by 4 to 5 codes per degree
  of the board. Then they went on with the board nearly steady: inputs 1 and 4 by 8 and 6 codes from the run at 24.4 °C to the
  one at 24.7 °C (0.27 and 0.21 div at 2 mV/div, a fifth of that at 10 mV/div). The front ends lag the board's NTC, so its
  temperature alone does not say when a run is due; the reading itself went from 25.4 to 24.7 °C in 90 s.
  Changed after it: each input settles by itself, twice running within 1 code, and a run that failed is repeated after a minute. The
  host test has levels that wander by 0.9 codes: 300 of 300 runs find all four, and the code before fails it. On the scope (fw 1230-1759)
  0 of 100 runs failed, in 79 to 127 ms, with the zeros' sd at 0.50 to 0.57 codes and their means within 0.6 codes of those before.

## 11.43 ProBus: the AP020 FET probe (2026-12-30)

- **How the probe says what it is:** its coding ring gives ADC0858 code 20, window 13 of the 9.3.0 table, "ask over the bus" [measured, input 3]. The
  bus is the input's own: PCD8584 bus 0 to 3 for BNC 1 to 4 [read; bus 2 = BNC 3 measured]. The controller answers a bus only
  after its initialisation there; before that a read of its status gives a bus error [measured].
- **In the probe:** an EEPROM at address 0x50 (7-bit) with records of type, length and data, and two PCF8574 ports. The records used here:

  | Type | What | This AP020 |
  |---|---|---|
  | 0x01, 0x04 | name, serial number | AP020 |
  | 0x11 | attenuation | 10 |
  | 0x15 | highest V/div at the BNC | 0.1 (1 V/div at the tip) |
  | 0x21 | offset DAC: volts at code 0, volts a code | 2.3925, 73.04 µV |
  | 0x22 | offset range at the BNC | ±2 V (±20 V at the tip) |
  | 0x24 | offset port: protocol, two addresses, latch open and closed | 1; 0x23 and 0x21 (7-bit); 1, 0 |
  | 0x34 | control byte by coupling, after one unused byte | DC 0x10, Grounded 0x00, AC 0x42 |
  | 0x36 | couplings | DC 1 MΩ, AC 1 MΩ |
  | 0x41 | delay | 7.7 ns (not used here) |

- **Offset and coupling** [read; DC and the offset measured]: the code is (volts at the BNC - zero) / step, its low 16 bits. Four one-byte writes: the
  high byte to the data port, the control byte with the latch open and with it closed to the other port, the low byte to the data port.
- **The scope's side** [read]: the input is at 50 Ω for DC and AC, with no offset of its own; Grounded is the input's. ±12 V are always on
  the connector. After power-up the ports are all ones: the output is then above +2 V at the BNC, so an AP020 needs this to work at all [measured].
- **First test by a script** (input 3, tip open, 50 mV/div at the BNC): offset 0 gives +1.3 mV at the BNC, +1 V at the tip +101.0 mV, -1 V -98.7 mV: 1 V
  moves the trace by 99.6 and 100.0 mV. Noise 1.55 mV rms at the BNC, 15 mV at the tip.
- **In the firmware:** `sw/model/probus.c`. Twice a second the ring is looked at; code 13 twice in a row and the EEPROM is read, the coupling and
  offset of the last `vert` go into the probe, and the input to 50 Ω. Taken off, the input goes back to 1 MΩ with the same settings. `vert`
  is as without a probe, `dc50` being DC; a V/div above the probe's highest becomes that. Not during a sequence or roll. Nothing is ever written to the EEPROM:
  `pcd8584_write()` refuses its address. AP021 and AP022 are the same class in 9.3.0 and are taken too [not tried]; other ProBus
  probes show their name and are left alone.
- `probe584` lists the probes, `rom <n>` prints the EEPROM as read, `again` reads them anew (an AP020 changed for another within a second).
- **On the scope** (fw 1230-1309, `tools/probe584.py`, tip open, 25.9 °C): recognised after the start of the adapter. With offsets of -3, 0 and 3 div the trace is
  within 0.05 div of its place at DC and AC and 0.09 div Grounded, from 50 mV to 1 V/div at the tip, already in the first frame. Noise in mV rms at the
  tip:

  | V/div at the tip | 50 mV | 100 mV | 200 mV | 500 mV | 1 V |
  |---|---|---|---|---|---|
  | DC | 2.8 | 3.5 | 5.9 | 14.5 | 28.1 |
  | AC | 3.8 | 3.9 | 6.2 | 14.2 | 28.1 |
  | Grounded (the scope's part) | 2.3 | 2.9 | 5.6 | 13.4 | 28.0 |

- **With a signal** (fw 1230-1315, `tools/probe584.py HOST 3 --cal`): the tip on the CAL BNC, whose DC level goes up by a known step:

  | V/div at the tip | 1 V | 500 mV | 200 mV | 100 mV |
  |---|---|---|---|---|
  | Step of the CAL BNC | 900 mV | 900 mV | 450 mV | 150 mV |
  | Read | 905.2 mV | 906.0 mV | 452.5 mV | 151.9 mV |
  | Ratio | 1.006 | 1.007 | 1.006 | 1.013 |

  A 1 kHz square wave of 1 V reads +3 to +1013 mV at DC and -504 to +509 mV at AC. It was in every one of some 3500 frames, among them those right after
  changes of V/div, offset, coupling and a zero run.
- **Put on and off while the scope runs** [measured, input 3]: off, the input is back at 1 MΩ and gets its zero (§11.42); on again, the probe is read and set.
  The screen says "AP020 removed" and "AP020 x10".
- **On the screen:** the V/div at the tip, COUPLING without 50 Ω, "Probe sensed: AP020 x10".
- **Offset:** the screen's knob goes to the probe's own ±20 V at the tip, 1000 divisions at 20 mV/div; an input without such a probe ends at ±10 divisions. With the
  probe the offset keeps its volts when V/div changes, without it its divisions, as before. So a ripple on a supply: -5 V at 1 V/div, then turn V/div
  up. `probe584` gives the limit as its last number, the header's `offset_div` is what the DAC has (73 µV a step, 0.7 mV at the tip).
- **The offset against a known level** (fw 1230-1331, scopegui r0.58, the tip on the CAL BNC, an offset of minus its DC level):

  | V/div at the tip | Offset | CAL BNC | Read | Trace off the middle | Offset changed by | Trace moved by |
  |---|---|---|---|---|---|---|
  | 100 mV | -10 div | 1000 mV | 1012.4 mV | +0.13 div | 20 mV | 20.5 mV |
  | 50 mV | -20 div | 1000 mV | 1007.7 mV | +0.17 div | 20 mV | 20.2 mV |
  | 20 mV | -25 div | 500 mV | 506.6 mV | +0.35 div | 10 mV | 10.2 mV |

  Offsets above 1 V at the tip are not measured: they need a higher known voltage [open].
- **The trigger level's volts** on the screen now have the offset in them, on every input: `level584.py` found the level at the same place on the screen with
  offsets of -2.5 to +0.5 div (§11.30), so the source's voltage there is (level - offset) x V/div.

## 11.46 How often the zeros are found again (2026-12-30)

- **The question** (user): the original firmware recalibrates about every minute; it should follow the board's temperature and the time since
  the start. 9.3.0 starts a run at every step of the temperature reading, some 0.4 °C (docs/03 §2). Ours did at 1 °C and every
  hour. Neither knows that the front ends lag the board (§11.42).
- **The rule** (`struct lc584_zero_plan`, `lc584_zero_wait()`; for each input and path): two runs give the drift, in offset codes a second. The next one
  is due when this drift would make 0.05 div at the V/div in use, after at most twice the time between the last two, from a minute to an
  hour. A board 2 °C from the last run makes one due at once, and one that failed is repeated after a minute. The input that is due
  first takes the others along.
- Runs sooner than half the time before, by hand or for the temperature, count for the drift only if they moved by 2 codes or
  more: the runs' own noise is 0.5 codes.
- **Simulated** with a warm-up like the one measured, front ends 5 minutes behind the board, 5 codes per °C, moving air of
  ±0.7 °C at the sensor; runs, and the largest error in div:

  | Rule | V/div | 0-20 min | 20-60 min | 1-3 h |
  |---|---|---|---|---|
  | this one | 2 mV | 20, 0.19 | 10, 0.06 | 3, 0.03 |
  | | 10 mV | 11, 0.06 | 3, 0.03 | 2, 0.01 |
  | | 50 mV | 7, 0.02 | 2, 0.02 | 2, 0.00 |
  | 1 °C and an hour | 2 mV | 9, 0.49 | 6, 0.28 | 31, 0.07 |
  | | 10 mV | 9, 0.10 | 6, 0.06 | 31, 0.01 |

  With the room 5 °C warmer within half an hour, 2 mV/div is off by up to 0.25 div until the runs have caught up.
- `zero584` shows each input's drift in codes a minute and the time from its last run to the next. Host test: `test_lc584_zero_plan()`.
- **On the scope** 2026-12-30 (firmware 1230-1759, warm, the board between 25.2 and 25.8 °C): after a restart and 100 runs by hand the scope
  waited 1, 2.4 and 4.8 minutes, then set 9.6, with drifts of 0.1 to 0.7 codes a minute. Not seen yet: the runs over a cold start, and an
  hour between two.

## 11.53 The first record after a V/div change

Found with AUTO SETUP and a signal generator (2026-12-31): a square of 0.5 V on 2 V DC sometimes ended without a trigger, its middle 0.26 V off,
and 2 V DC was taken for a signal.

- **The input after a relay moved** (channel 3, 2 V DC, records without a trigger, started right after the command's answer):

  | Change | Attenuator | The trace |
  |---|---|---|
  | 2 V or 5 V/div → 0.2 V/div, −9.84 div | moves | 132 counts off for 0.5 to 0.7 ms, then right |
  | 1 V → 0.5 V/div, −4 div | moves | 115 counts off for as long |
  | 0.2 V/div, −9.84 div → 2 V/div | moves | 86 counts off at first in at least one record of 8, less than 0.5 ms |
  | 0.5 V/div, −4 div → 1 V/div | moves | right from the first sample |
  | 0.2 V/div, 0 → −9.84 div; 0.5 → 0.2 V/div | stays | right from the first sample |

- **A trigger makes it likely to be seen:** the trace's way to its new place is an edge through the level, so the first record is of just that.
- **Measured** with AUTO SETUP's own commands and requests, one after the other without a pause, 104 rounds from 2 to 0.2 V/div: 91
  wrong records of 624, the first ones at 0.2 V/div. In most of AUTO SETUP's own runs there was none.
- **Firmware 1231-1201:** after a frame that changes a relay bit (`LFE_RELAYS`: attenuators, DC, 1 MΩ, 50 Ω, clamp) nothing is acquired for 6 ms
  (`l584_hold()`, the same hold as after a probe's setting and the zero correction). The same 104 rounds: 0 wrong of 624 records.
- Not tried: the other channels; how long AC coupling takes.
