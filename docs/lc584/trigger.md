# LC584: the trigger

The hardware trigger and everything in the TRIGGER SETUP menu. Code: `sw/model/lc584.c` (`lc584_trig_set()`), the `trig584` command in
`sw/app/adaptertest/lc584_app.c`. The chips: `docs/chips/lc584/mst429.md`, `htr420_trigger.md`, `mtb411.md`.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.23 The hardware trigger (2026-12-22)

**Code:** `lc584_trig_set()`, `lc584_acq_arm_trig()`, `lc584_acq_poll()`, `lc584_acq_take()` in `sw/model/lc584.c`;
`trig584 hw on|off` and `trig584 probe` in the firmware. `lc584 init` connects it; if that fails, or after
`trig584 hw off`, the software trigger works as before.

**Set-up for an edge**, in this order:
1. Pick-off: bit 21 (out1, 0x200000) of the source's 24-bit front-end frame, clear on the others.
2. Comparators, 80 bits to 0x3441_4000: 0x0300 + coupling (2 = DC) + 0x0030 for a falling edge; 0x0302 on the others.
3. Threshold DACs: code = 8192 + 1000 per division on the source, 0x3FFF on every other one.
4. TV / external input register 0x3441_5000 = 0xA0.
5. MST429: trigger unit 00, pattern, 2F, 20, 1E; the three qualifiers 00 00 29 20 A7; 41, 20, C0 and FF to valcasc,
   trigcasc, sync and MCLR. Pattern bit 2 x n for channel n + 1.

**Status** (MTB411 +1): 0xEA to 0xFA armed, 0x8E or 0x86 at the end. `_ITMB` was low at the end of nearly every record,
but not at once in all of them; the code polls bit 2, with bit 5 clear.
- With the MTB411's divider (20 MS/s and slower) the status is 0x8A for a while after the arm: bit 5 (recording) is not
  set yet. The first version took a clear bit 5 for the end and read the old memory: from 50 us/div on, the picture was
  a mix of records, with IT and RT 0. Records that did complete at 20 MS/s were within 0.21 samples of the edge.

**Position.** From the trigger to the stop block:
`IT x 10 ps - 2000 ps + (RT x 8 - (MCG RT >> 5)) x 2 ns + (64 x post - 22) samples`.
IT ran from 201 to 396: 10 ps a step over a 2 ns period. The result is late by a constant 13.4 ns, taken off as
`LC584_TRIG_SKEW_PS`.

**Measured** with the internal 1 MHz square wave at 1 GS/s, the position against the edge in the record, 60 to 100
records a case, after the 13.4 ns:

| Level | ch1 rise / fall | ch2 rise / fall | ch3 rise / fall | ch4 rise / fall |
|---|---|---|---|---|
| 1 div | -0.01 / +0.41 ns | (a) / +0.42 | -0.43 / +0.28 | -0.07 / +0.26 |
| 2 div | +0.16 / +0.22 (b) | -0.12 / +0.18 (b) | +0.11 (b) / +0.17 | +0.18 / +0.09 |
| 3 div | +0.27 / +0.09 | +0.29 / -0.00 | +0.43 / +0.09 | +0.30 / -0.06 |

- Scatter 0.10 to 0.28 ns rms, the edge search in the record included.
- (a) The nearest edge the search found was 125 ns away in 57 of 60 records. The cause is [open]: the wave's low end was
  near this level.
- (b) Measured before the correction, 13.4 ns added.
- The calibration wave clipped at the top (127), and ch1 rising had the edge in 46 of 100 records at 2 div. [open]
- The levels are 9.3.0's nominal ones, not calibrated.

**Slow rates** (firmware 1222-1805, CAL BNC 10 kHz on BNC 1, 10720 samples, position against the edge): 50 MS/s 0.20
samples mean, 0.23 rms (40 records); 20 MS/s 0.10, 0.21 (40); 10 MS/s 0.11, 0.28 (40); 2 MS/s 1.00, 3.5 (20); 500 kS/s
0.11, 0.29 (6).
- At 2 MS/s the first record after the rate change was 16.2 samples off, which accounts for the 3.5 rms. [open]
- On the screen the slowest time bases show aliasing, as the original does; left as it is (user, 2026-12-22). A frame carries every decim-th sample of the
  record, about 100 points a division, with no minimum and maximum: 10 kHz at 5 ms/div has two points a period.
  [inferred from the code, not measured]

**Default** since firmware 1222-1844: the trigger came up by itself after the reboot. The screen goes to 1 ns/div
(docs/20 §4); not yet judged on the scope.

**Open:** threshold calibration, the couplings other than DC, levels below the centre, the external input.
The screen refreshes well at 20 to 100 ns/div, where the software search had nearly stopped (user, 2026-12-22).

**Not the trigger:** a script that opened a new connection per command ran the BBB out of sockets
(`kern.ipc.maxsockets`) for about a minute; it recovered by itself. Send many commands over one connection
(`bbbcmd.py HOST -`).

## 11.27 Triggers on pulse width and interval

`lc584_smart_set()`, `lc584_ee_read()`, `lc584_std_parse()`, `trig584 width|interval [lt <ns>] [gt <ns>]`, `trig584 edge`, `trig584 std`.

- **Program** (9.3.0's modes PULS_ and INTV_): the comparator gives the sign (inverted for falling edges and, as the chip
  measures the low pulse, for positive pulses); the trigger unit takes the source, with bit 7 of pat_h for widths; lat 0x29 or 0x27; sync 0xC4 for widths.
- **Conditions:** cond 02, 03 (width), 0A, 0B (interval) for "not shorter", "not longer". Two limits take two units: the
  trigger unit has the lower limit and 00, 01 or 08, 09 for inside, outside, qualifier 3 the upper one and 9F;
  valcasc 0x51.
- **Limits from 100 ns to 20 s:** the count n = (t - 13 ns) / 2 ns - 1. The time register holds 0x40 and n mod 16, the
  MTB411's timer (n / 16) x 2 - 1: T1 for the trigger unit, T2 for qualifier 3 [read: `ae404`, the timers' order for
  boards that are not revision B at 0xB1D64]. This answers mst429.md's open question on the extended count.
- **Delay lines:** each unit's stands at 10 ns, by its factory curve: EEPROM records "9614-3 STd1" (trigger unit, DAC E
  address 8) and "STd2" (qualifier 3, address 7). Read once, before the first such trigger. Limits below 100 ns use
  the lines alone: §11.29.
- **Measured** 2026-12-24 (`tools/smart584.py`, firmware 1224-1541, CAL signals on BNC 1), 0 bad: >=, <=, inside and
  outside for widths of 500 ns to 50 us and intervals of 500 ns to 1 ms, both signs, limits 20 % off; a 25 ns pulse is
  under 100 ns. The trigger is 0.2 ns before the end of the pulse or interval (sd 0.06 ns), with the edge trigger's skew.
  ">=" changes over at +1.0 to +3.7 ns, "<=" at -1.8 to +1.2 ns. RIS and Sequence tests: 0 bad.
- **What the first runs showed** [measured]:
  - The delay line's code matters: at 0x2000 the limits do nothing; 0x400 more moves them by 2 ns (-5 ns at 0x400, +7 ns at
    0x1800). Without the EEPROM the code is 0x1000.
  - The chip measures the low pulse: the comparator is inverted for positive pulses.
  - With two limits the condition belongs to the trigger unit and 9F to qualifier 3; the other way round it never triggers.
- **The EEPROM** takes no word address on this board and gives the slave's own address before the data. `lc584_ee_read()` reads
  the ring of 2 KB in one go from wherever it stands and turns it to the header; the first try after a start can find the
  bus busy, the controller's init frees it. Records: E, A, B, C, D, STd1..4 (STd2..4 alike in the parts compared). 10 ns is
  code 0x0D9A (width), 0x0FF2 (interval) for the trigger unit, 0x0DF8, 0x1016 for qualifier 3.
- Open: inputs 2 to 4, other signals than CAL.

## 11.28 Dropout trigger

- `trig584 dropout gt <ns>`, type Dropout in TRIGGER SETUP: triggers the set time after an edge of the chosen slope when no
  other such edge has followed; each edge starts the time again. 100 ns to 20 s.
- 9.3.0's stage 47, TOUT_RE [read]: as the interval trigger of §11.27 (lat 0x27, T1, the interval curve) with cond 0x0E and
  sync 0xC2. Its other two, TOUT_NR and TOUT_STAT, are not used by its menus.
- **Measured** 2026-12-24 (`tools/smart584.py`, firmware 1224-1548, CAL signals on BNC 1), 0 bad: triggers with the time at
  0.8 periods and not at 1.2 (500 ns, 1 us, 1 ms periods, both slopes). For times of 100 to 480 ns the trigger is 0.6 to
  1.0 ns early, sd 0.5 to 0.7 ns: about what steps of 2 ns give (0.58) when the count does not start with the edge [inferred].
  Widths, intervals, RIS and Sequence as before: 0 bad.
- Open: the trigger's place for times over 480 ns, inputs 2 to 4, a signal that really stops.

## 11.29 Trigger times below 100 ns

- Widths from 600 ps, intervals and dropouts from 2 ns, the manual's limits. `trig584 width|interval|dropout` as before.
- **9.3.0** [read: `Mst429_encodeTime` b1720, the curve's choice c802c]: the unit's delay line measures alone and its timer
  is 0. From 10 ns on the time register is 0xA0 and the line stands at the time by the EEPROM's "<100ns" curve; below
  10 ns 0xE0 and the "<10ns" curve. Where the test is "not longer than" (one limit, the upper one of a range, the lower
  one for "outside") the line gets 0.9 ns less, below 10 ns 0.12 ns less.
- The curves are needed: without them `lc584_smart_set()` refuses such a limit (-ENOENT).
- **Measured** 2026-12-24 (`tools/smart584.py` part 4, firmware 1224-1555, CAL signals on BNC 1):
  - Dropouts of 2 to 9.9 ns: the trigger is 0.11 to 0.23 ns early (sd 0.03 at most). 10 to 99 ns: 0.04 ns early to
    0.42 ns late (sd 0.08 at most). Both slopes.
  - The CAL BNC's 25 ns pulse, 27.17 ns wide in the records at the centre: ">=" changes over at +0.33 ns, "<=" at
    +0.14 ns. One and two limits from 0.6 to 1200 ns on it and its 1000 ns period: 18 of 18 right.
  - At levels off the centre the widths do not fit the records: at -1.5 divisions +5.58 and +3.33 ns, at +1.5 divisions
    -2.58 and -4.08 ns. Next point.
  - **Edges and widths against the level** (`tools/edge584.py`, the same pulse, levels as they act by the next point): the
    trigger is 0.08 to 0.17 ns before the rising edge from -2 to +0.5 divisions, 0.10 to 0.19 ns before the falling one
    from +2 to -0.5. So the trigger path is not slower on the steep part. Late, and scattered, only where the edge ends:
    rising +1.84 ns at +1.5 and +3.46 at +2 divisions, falling +1.95 at -1.5 and +10.1 at -2. The chip's width is within
    0.4 ns of the record's from -0.5 to +1 division, +1.85 ns at -1, +3.43 at -1.5, +2.61 at +1.5, +6.25 at +2, +15.0
    at -2. There the pulse is flat: its width in the record changes by 5 to 24 ns a division, by 1 ns at the centre.
  - The widths near the pulse's ends are thus a matter of where on a flat edge the comparator trips: 0.1 to 0.4 divisions
    would do, but not at -2, by the pulse's foot (1.8). Why it is that much is [open]: at +1.5 and +2 divisions the times of the two edges give a narrower pulse than the record,
    the chip a wider one; the hysteresis with the comparator inverted, as for widths, has not been measured. On edges it is
    over twice that of the next point (§11.36).
  - **The level** (`tools/level584.py`, 1 kHz squares of 50 to 1000 mV on each BNC, 50 to 500 mV/div, 6 to 8 points a
    setting, within 0.02 divisions of the lines). Level that acts = scale x level set + centre, plus or minus half the
    hysteresis; means of the four settings, which agree within 0.01 in scale and 0.03 divisions in the centre:

    | Channel | Scale | Centre, div | Hysteresis, div |
    |---|---|---|---|
    | 1 | 1.060 | -0.04 | 0.24 |
    | 2 | 1.056 | +0.13 | 0.24 |
    | 3 | 1.041 | -0.01 | 0.21 |
    | 4 | 1.053 | -0.01 | 0.17 |

    So scale and centre belong to the channel, not to the sensitivity. Coarser settings than 500 mV/div, and finer than
    50, not measured. Corrected by §11.30.
  - The parts from 100 ns on, RIS and Sequence: 0 bad.
- Open: pulses under 25 ns (they need another source), inputs 2 to 4.

## 11.30 Trigger level by channel

- `struct lc584_level`, scale and centre per front end: the code is 8192 + 1000 x (level - centre) / scale for every
  hardware trigger, edge and SMART. Without them, or with values out of range, the nominal code.
- `level584 <1..4> <scale> <centre div> [<half hysteresis div>]` sets them (the last one: §11.36), `level584 default` drops them, `cal save` keeps them: `cal584.bin`
  version 5. Versions 1 to 4 still load, with nominal levels. A firmware from before this refuses a version-5 file: going
  back to one takes the saved version-4 copy too.
- `tools/level584.py` prints the command for the channel it measured. With a correction already in it measures what that
  leaves, and the command holds both.
- **On the scope** 2026-12-24 (firmware 1224-1640): the lines 1.0593 -0.0365, 1.0560 +0.1293, 1.0408 -0.0125 and
  1.0525 -0.0063 for channels 1 to 4, saved and loaded again. Channel 1 with it: scale 0.990 to 1.005, mean 0.999,
  centre -0.009 to +0.016 divisions over 50 to 500 mV/div.
- With the correction in, `smart584.py`, `ris584.py` and `seq584.py` on channel 1: 0 bad. The 25 ns pulse's width
  (§11.29) comes closer off the centre too: at -1.5 divisions +3.33 and +1.55 ns (it was +5.58, +3.33), at +1.5 divisions
  -0.14 and -1.36 ns (-2.58, -4.08); from -0.5 to +0.5 within 0.14 ns.
- Open: channels 2 to 4 with the correction in.

## 11.31 Runt trigger

- A runt crosses a first level and comes back over it without having crossed a second one. The trigger is at its end.
  Positive runts start at the lower level and do not reach the upper one, negative ones the other way.
- `trig584 runt [lt <ns>] [gt <ns>]`, with the width limits of §11.27 and §11.29, or none for any width; `trig584 upper
  <div>` sets the upper level, the level of `trig584 <ch> pos|neg <div>` is the lower one. TRIGGER SETUP: type Runt, "with"
  Level, Width or Edge (docs/20).
- Settings, from 9.3.0's modes 36 to 40: both deciding units on the source with lat 0x39 and pattern bit 7, the trigger
  unit's condition 06 without a limit, else as for widths; the second unit 0x9F; VALCASC 0x51, TRIGCASC 0xA0, sync 0xC4.
  The first level is on the trigger comparator, the second on the validate comparator; both inverted for positive runts,
  as for widths.
- The validate comparator's level line is not measured: it gets the channel's scale (§11.30) and no centre.
- `tools/runt584.py`: the CAL square wave with the second level beyond its end (each pulse a runt) and within it (none),
  both signs, with limits; where the second level acts, at three heights; the 25 ns pulse.
- **On the scope** 2026-12-24 (firmware 1224-1657, scopegui r0.36, channel 1, 200 mV/div): `runt584.py` 0 bad.
  - 500 ns pulses, 11 sets of limits at 4 second levels: 44 of 44 right for positive runts, 44 of 44 for negative. The
    trigger is 0.16 to 0.21 ns before the runt's end, sd 0.03 to 0.05 ns. The 25 ns pulse, positive: 8 of 8.
  - The second level: a positive pulse counts as crossing it from 0.11 to 0.16 divisions beyond the set level, a negative
    one from 0.26 to 0.28, the same at three heights. If the hysteresis is alike both ways, that is 0.2 divisions either
    way and a centre 0.07 off. Not corrected.
  - `smart584.py`, `ris584.py` and `seq584.py` after it: 0 bad.
- Open: channels 2 to 4, other sensitivities, the menu on the panel.
- With the CAL output every pulse is a runt or none is. A single runt among full pulses needs another source.

## 11.32 Slew rate trigger

- An edge that crosses a first level and then a second one; the time between the two is compared with limits as for widths
  (600 ps to 20 s), or none for any time. The trigger is where it crosses the second level. Rising edges go from the lower
  level to the upper one, falling ones the other way.
- `trig584 slew [lt <ns>] [gt <ns>]`; the levels as for the runt (§11.31). TRIGGER SETUP: type Slew Rate, "with" dV, dT or
  Slope (docs/20).
- Settings, from 9.3.0's modes 41 to 45: as the runt's, but lat 0x38, no pattern bit 7, TRIGCASC 0x48, sync 0xC1. The
  comparators are inverted for falling edges. The delay lines have the widths' curves.
- `tools/slew584.py`: the CAL square wave's edges with levels within and beyond it, where the trigger is, and the time
  the chip finds against the records, for several pairs of levels.
- **The order of the levels** [measured 2026-12-24]: the time ends at the trigger comparator, so that has the second level
  and the validate comparator the first one, the other way round than for a runt. Set as for a runt (firmware 1224-1705)
  the chip never triggered on either slope; swapped, on every edge. `lc584_two_levels()` puts both where they belong.
- With both levels at the centre the trigger came out 2.0 ns after the edge, so the position gets 2 ns less for this type
  (`LC584_SLEW_SKEW_PS`); 9.3.0 has a 2 ns value for the slew modes only [read], most likely for the same.
- On the scope with firmware 1224-1705 and `slew584.py` swapping the levels and taking off the 2 ns itself, channel 1:
  - with levels in the signal and beyond it, and 12 sets of limits: 36 of 36 right for rising edges, 36 of 36 for falling
  - the trigger is within 0.6 ns of where the record crosses the second level, up to 3.2 ns late with that level at 1.5
    divisions, where the edge is flat
  - the time reads long. -1 to +1 division takes 0.8 ns in the records; "<=" triggers from 1.4 ns, ">=" up to 1.8 ns
    rising and 3.4 falling. -1.5 to +1.5 takes 3.0 and 3.7 ns; from 5.1 up to 7.0 and from 5.9 up to 8.4.
  - The two limits lie apart because one odd edge of the thousands that pass in a shot is enough: at 1 kHz they are
    about half as far apart. The levels as they act at rest add 0.8 ns at most; the rest is mostly the larger hysteresis on
    edges (§11.36).
- **With the fix** (firmware 1224-1725, scopegui r0.37, 2026-12-24, channel 1): `slew584.py` 0 bad, the same figures. The
  time less the record's, the middle of the two limits: +0.5 ns over 1 division, +0.8 (rising) and +1.6 (falling) over 2,
  +3.1 and +3.4 over 3, +5.0 and +5.3 over 3.6 of the signal's 5. The script checks the first two spans to 2 ns and only
  shows the others. `runt584.py`, `smart584.py`, `ris584.py`, `seq584.py`: 0 bad.
- Open: channels 2 to 4, other sensitivities, the menu on the panel.
- The CAL output's edges take some ns: times above about 30 ns need another source.

## 11.36 The trigger on slow edges, and the comparator's hysteresis

Seen on the screen at 5 ns/div (2026-12-28, channel 2, a generator's edge of 12 ns, 2 V/div): the edge crosses the trigger level
1.75 ns before the trigger mark.

- **Measured** the same day (`tools/lag584.py`, firmware 1228-1534): both slopes, full bandwidth, 200 and 25 MHz; the generator
  (5 kHz, ±2.5 V) on channel 2 at 1, 2 and 5 V/div, the CAL signal on channel 1 at 200 mV/div.
- **On an edge the trigger comes when the signal is 0.25 to 0.3 divisions beyond the level**, above it on rising edges and below
  it on falling ones, whether the signal passes at 0.03 or at 0.5 divisions/ns. So it is a hysteresis, not a slow comparator.
- One centre, one hysteresis and one fixed time for a channel fit all edges of 0.05 divisions/ns and more:

  | Channel | Centre, div | Half the hysteresis, div | Fixed time | Left, median | Left, 90 % within |
  |---|---|---|---|---|---|
  | 1 | -0.03 | 0.34 | -0.24 ns | 0.03 ns | 0.16 ns |
  | 2 | -0.02 | 0.29 | -0.08 ns | 0.06 ns | 0.25 ns |

  A time of the comparator's own, dependent on how far the signal is beyond the level, makes the fit hardly better.
- **At rest** the same comparators turn at +0.07 to +0.10 and -0.11 to -0.14 divisions, as in §11.29. There the signal stays for
  50 us and more beside the level, and the noise's peaks do the rest: with the 25 MHz limit, so with less noise, the same
  measurement gives 0.18 divisions either way instead of 0.11 (channel 1). So `level584.py` gives the centre and the scale, but
  not the hysteresis that acts on edges.
- The centre of channel 2 holds at 1, 2 and 5 V/div too, where §11.29 had not measured.
- On steep edges the mark is right: the CAL signal's middle at 2 divisions/ns is within 0.2 ns.
- **It explains most of the slew rate trigger's long times** (§11.32), and those widths near a pulse's ends (§11.29) in kind.
  Between levels moved by 0.34 divisions today's edges on channel 1 take, against the middle of the chip's two limits:

  | Levels | Rising, edge / chip | Falling, edge / chip |
  |---|---|---|
  | ±0.5 div | 0.42 / 0.87 ns | 0.42 / 0.87 ns |
  | ±1 div | 1.04 / 1.60 | 1.13 / 2.41 |
  | ±1.5 div | 5.99 / 5.98 | 6.90 / 7.14 |
  | ±1.8 div | 12.36 / 10.76 | 12.16 / 12.18 |

  Times around 1 ns are still 0.5 to 1.3 ns long [open].
- **9.3.0** [read] has a threshold curve for rising edges and one for falling ones, measured by itself (docs/03 §6), so its level
  is where the signal is when the comparator turns. This firmware has one line through the middle (§11.30).
- **In the firmware** (1228-1855, on the scope since 2026-12-28): `lc584_two_levels()` moves an edge trigger's threshold down by
  half the hysteresis for rising edges and up for falling ones. `struct lc584_level` has it by channel, 0.30 divisions where it is
  not measured; `cal584.bin` version 6 keeps it. Versions 1 to 5 still load, with 0.30. A firmware from before this refuses a
  version-6 file: going back to one takes the saved version-5 copy too. The SMART types keep the middle.
- `tools/lag584.py` fits centre, hysteresis and fixed time itself and prints the `level584` command.
- **On the scope** with it, the same edges (`tools/lag584.py`), the trigger after the record crosses the level set, ns:

  | Channel | Firmware | Mean | Median, without sign | Nine in ten within | Worst |
  |---|---|---|---|---|---|
  | 2, at 1 and 2 V/div | before | +1.30 | 1.12 | 2.26 | 4.47 |
  | | 0.30 for all | -0.13 | 0.14 | 0.25 | 0.52 |
  | | its own values (0.305) | -0.15 | 0.14 | 0.25 | 0.48 |
  | 1, at 200 mV/div | before | +0.74 | 0.18 | 2.65 | 3.30 |
  | | 0.30 for all | -0.14 | 0.23 | 0.28 | 0.34 |
  | | its own values (0.350) | -0.26 | 0.27 | 0.31 | 0.59 |

  - The edge of the first line, rising, 2 V/div, at half a division: +1.58 ns before, now -0.14.
  - The channels' own values are no better than 0.30 for all: what is left is the fixed time. So 0.30 stays, and nothing new
    has to go to the card.
- **The price, small signals** (CAL square waves on channel 1, the level in their middle): the comparator turns at the level, but
  the signal has to go back by nearly the whole hysteresis before it can trigger again. Every sweep of 15 triggered from 0.4
  divisions on without the correction, from 0.8 with 0.20 and from 1.0 with 0.35 (0.30 not measured). Below that the level has to be
  turned towards the upper end for rising edges, the lower one for falling ones. The screen's first setting, half a division
  above the lower end of a signal of 2 divisions, triggers in 40 of 40, with 0.35 in 5.1 ms a sweep instead of 4.0.
- **Very slow signals:** noise turns the comparator early, so the trigger is up to about 0.2 divisions before the level; it was
  0.1 after it.
- `smart584.py`, `runt584.py`, `slew584.py`, `ris584.py` and `seq584.py` with it: 0 bad.
- Open: channels 3 and 4; the SMART types.

## 11.44 The trigger's mark by input and channel use (2026-12-30)

- **Seen** below 1 ns/div (§11.26): the record crosses the trigger level after the mark by a time that is the same on rising
  and falling edges, 0.15 to 0.41 ns on channel 3. §11.24's table for input 1 has the same in it: 125 ps with four inputs at
  2 GS/s, -95 with two at 4 GS/s, 30 with one at 8 GS/s, all with a spread of about 20 ps. `LC584_TRIG_SKEW_PS` (§11.23) is one
  number for all of them.
- **Why it depends on both** [inferred]: the input, because its comparator and its samples have paths of their own; the channel
  use and rate, because each interleave set has other digitizers and delay codes (§11.12, §11.24).
- **In the firmware:** `r->late[input][set]`, ps, added to the trigger's place in `to_start()`, so for frames, RIS, Sequence and
  bursts alike. The sets are those of `ilv584`, and `4` for four inputs below 2 GS/s, which has none. The input is the
  trigger's source; the other traces of the frame move with it. `late584 [<1..4> <set> <ps> | default]` shows and sets
  them, `cal save` keeps them: `cal584.bin` **version 8**, 56 bytes more. Versions 1 to 7 still load, with no correction. An
  older firmware refuses version 8: keep the version-7 copy (tools/lc584_proto/calibration/2026-12-30).
- `tools/late584.py HOST CH [--x10] [--set]` measures an input with the CAL signal, both slopes in each set and with two
  inputs each partner, sets the times and measures again.
- **On the scope** (firmware 1230-1453; the CAL signal by cable, on input 3 through the AP020; 60 edges a slope). The times, ps:

  | Input | 4, 2 GS/s and RIS (`4f`) | 4, slower (`4`) | 2, 4 GS/s (`2f`) | 2, slower (`2`) | 1, 8 GS/s (`1ff`) | 1, 4 GS/s (`1f`) | 1, slower (`1`) |
  |---|---|---|---|---|---|---|---|
  | 1 | 241 | 309 | 14 | 90 | 137 | 110 | 87 |
  | 2 | 240 | 296 | 54 | 116 | 179 | 149 | 130 |
  | 3 | 351 | 430 | 80 | 139 | 201 | 174 | 163 |
  | 4 | 300 | 346 | 55 | 93 | 178 | 152 | 133 |

  - With them set, both slopes' mean is within 5 ps in most sets and 23 ps in all. The largest are two inputs at 2 GS/s,
    where the partner decides which pair of digitizers an input gets: 40 to 45 ps between them on inputs 2 and 3.
  - The same at 10 to 100 mV/div (20 to 100 at the tip): within 22 ps. What is left of the hysteresis puts each slope
    up to 36 ps to its side.
  - RIS and 8 GS/s, 90 ps apart in §11.26, are now within 20 ps (input 4, `tools/fast584.py`).
  - Input 3 the same after a restart of the adapter (351 and 199 ps against 351 and 201), and within 5 ps over a minute. But
    some 4 minutes after the scope was switched on all its times were 65 ps longer: the warm-up.
  - **Warm-up** [measured 2026-12-30, input 2 through the AP020, both slopes' mean, after 65 minutes switched off]: the edge comes
    187 ps after the mark 1.6 minutes after the start and 121 ps after 3.2 minutes, against 32 ps 12 minutes after a start (one
    input at 8 GS/s: 181, 110 and 19). That fits an exponential of 175 s within 2 ps, and gives 70 ps at 4 minutes, as seen on
    input 3. So less than 10 ps is left after some 10 minutes [from the fit]. Not corrected: 0.16 ns is a division only at the
    fastest time bases. Run `tools/late584.py --set` 15 minutes after the start or later.
  - Saved, `cal584.bin` version 8 (tools/lc584_proto/calibration/2026-12-30b).
- **The SMART types with it** [measured 2026-12-30, input 1, firmware 1230-1544, 18 minutes after the start]: `smart584.py`, `runt584.py`
  and `slew584.py` 0 bad. At 1 GS/s the mark of width, interval and runt is 0.08 to 0.14 ns after the pulse's end (sd 0.05), where
  it was 0.16 to 0.21 ns before it without the times (§11.27, §11.31): these types come some 0.1 ns later than the edge trigger. Dropouts
  below 10 ns at 2 GS/s: 0.02 to 0.11 ns after their time.
- Not measured: the SMART types on inputs 2 to 4, other inputs' traces against the trigger's.

## 11.47 The trigger couplings

- **Menu:** TRIGGER SETUP, coupling: DC, AC, LFREJ, HFREJ, HF, one for each source, as the operator's manual has it (docs/20 §7).
  HF is AC with the comparator's `_WINDHF` mode 1 [read, docs/05 §3.3], for rising edges of the edge trigger alone; a SMART
  trigger takes AC instead. The software trigger has no coupling.
- **Command:** `trig584 <1..4> pos|neg <level div> [dc|ac|lfrej|hfrej|hf]`, DC if none is given; `trig584 cpl <coupling>` changes
  it for the present source. Model: `enum lc584_tcpl`, `lc584_trig_set()`; the control words' low bytes are 0x02, 0x01, 0x00,
  0x08 and 0x41, with 0x30 for falling edges.
- AC, LFREJ and HF take the signal's mean away, and the front end's offset with it: their level counts from there.
- 9.3.0 measures the zero of AC and LFREJ, and a line of its own for HFREJ [read, docs/05 §3.4]. This firmware takes the line of DC
  (§11.30) for all of them. `tools/tcpl584.py HOST CH` measures how far off that is, the filters' corners, the trigger's delay and
  the smallest signal, with the CAL output on the channel's BNC.
- **On the scope** (2026-12-30, firmware 1230-1938, scopegui r0.65, channel 4, 200 mV/div, square waves of 2 divisions; the levels'
  middle measured with the wave's middle at 0 and at +2 divisions):

  | Coupling | Levels' middle, off by | Filter | Trigger after the rising edge's middle | Smallest wave at 1 MHz |
  |---|---|---|---|---|
  | DC | +0.03, +0.01 div | none | +0.01 ns | 0.8 div |
  | AC | -0.03, -0.03 | not seen from 500 Hz on | +0.03 ns | 0.8 |
  | LFREJ | +0.03, +0.01 | high-pass, 3.2 to 3.3 us, 48 to 50 kHz | 0.00 ns | |
  | HFREJ | -0.08, -0.05 | low-pass, 3.8 to 4.3 us, about 40 kHz | +2.04 us | |
  | HF | +0.06, +0.06 | not seen from 500 Hz on | +0.04 ns | 0.2 |

  - DC's line does for all of them: no zeros of their own needed.
  - The manual has 50 kHz for both filters, but for LFREJ of this series 100 MHz, which it is not.
  - **HFREJ's delay** is the filter's: the edge is 2 us before the trigger mark, so at 200 ns/div and faster it is left of the
    screen with the trigger in the middle.
- **HF has no hysteresis:** it answers to levels up to 0.3 divisions beyond the wave, there at any time (noise). In firmware 1230-1923, with the
  threshold moved down by half the hysteresis, as for the other couplings (§11.36), level 0 triggered on falling edges as often as on
  rising ones, at 10 kHz to 2 MHz; with the threshold itself in the wave's middle all of 160 came at the rising edge. So
  `lc584_two_levels()` does not move it for HF. That is why it answers to smaller signals too.
- HF passes only every 4th edge to the trigger chip (§11.48).
- With sine waves of a generator on channel 3 (§11.51): HFREJ 49 kHz, LFREJ 55 kHz, AC 4.9 Hz (10 Hz in the manual); DC and HF up to 100 MHz.
- HF at the frequencies it is for, and where it should not be used: §11.56. Not tried: channel 2.

## 11.48 Hold-off

- **Menu:** TRIGGER SETUP, Edge, holdoff: Off, Time (2 ns to 20 s), Evts (1 to 99 999 999), as the operator's manual has it (docs/20 §7).
  Only the edge trigger has it; the software trigger has none.
- **Command:** `trig584 holdoff off | time <ns> | events <n>`. Model: `lc584_hold_set()`, in force with the next `lc584_trig_set()`.
- **Program** [read, docs/05 §4.3], in the trigger unit alone, the rest as for the plain edge:

  | | lat, cond | sync | time register | T1 |
  |---|---|---|---|---|
  | time: 9.3.0's mode 10, EDGE_H_TIME | 2B, 02 | 0x80 | as the limits of §11.27, delay line by the intervals' curve | as there |
  | events: mode 5, EDGE_D_EVTS | 2B, 06 | 0x82 | n = count - 1: 0x30 + n up to 15, else 0x10 + n mod 16 | 0, else (n / 16) x 2 - 1 |

- **Test:** `tools/hold584.py HOST CH`, CAL on the channel's BNC. It reads the time between a sequence's triggers in periods of the signal: with a
  hold-off they are all multiples of one number of periods. The acquisition is ready again after some 32, 44 or 61 us, by the record,
  so the numbers in between show, too.
- **On the scope** (2026-12-30, firmware 1230-1950, channel 4), 0 bad:
  - **The chip counts on its own**, also while no acquisition waits: the triggers used are always on the grid the hold-off gives.
  - **Events:** with n every (n + 1)th edge is a trigger, for 1 to 1 000 000.
  - **Time:** the timer starts with the first edge after the trigger, not with the trigger as the manual has it. So one edge more is left
    out: at 1 us between edges 2 ns give every 2nd edge, 1.5 us every 3rd, 99.5 us every 101st; checked up to 1 s.
  - The time is 3 to 5 ns shorter than set, and 35 ppm at long ones, the CAL output's clock against the scope's.
  - The trigger mark is within 0.04 ns of the edge with times, events and without, on both slopes; for events 9.3.0's 0.44 ns
    are taken off (`LC584_EVENTS_SKEW_PS`).
  - **HF coupling passes every 4th edge only**, also without a hold-off. An event is then four edges.
- **What the late timer means:** for a group of pulses that comes back after a period, the time has to be under the period less the
  distance of the group's first two edges, not under the period; and over the group's length less that distance.
- **Other register values** [measured]: 22 combinations of lat 2B, 27, 2F, cond 02, 22, 42, 0A and sync 80, C0, 82, C2 do not start the timer
  with the trigger and stay on the edge:
  - sync C0, and lat 2F: no hold-off at all. Lat 27: an interval trigger, none for longer times than the period. Sync C2 with lat 2B: no trigger.
  - Cond 22, 42 and 0A with lat 2B: as 02.
  - Sync 82 with cond 02 gives the manual's numbers, but the trigger is no longer at the edge: most likely at the timer's end, as
    in 9.3.0's modes that delay by time.
  - A program written again needs T1 and the time register as well before MCLR: with lat, cond, sync and MCLR alone the time was lost.
- With bursts of 50 pulses on channel 3 (§11.51) by time always the first pulse of a burst, by events the count goes on from burst to burst.
- Not tried: channels 1 and 2; times below the CAL signals' 500 ns against edges that are closer; over 1 s and 1 000 000 events.

## 11.49 Window

- **Menu:** TRIGGER SETUP, Edge, slope Window, with a "window size" around the level (operator's manual; docs/20 §7). A trigger when the signal
  leaves the range level ± size, upwards or downwards.
- **Command:** `trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <size div>`, hardware trigger and edge type only, not with HF. Model:
  `LTC_WINDOW` with the coupling.
- **Settings** [read, docs/05 §3.3]: `_WINDHF` 2, both outputs inverted; the lower level on the trigger DAC, the upper one on the validate DAC, both
  half the hysteresis (§11.36) towards the middle, since the one works on a falling edge, the other on a rising one. The MST429 has the plain
  edge's program, so the hold-off (§11.48) works as with an edge.
- **Test:** `tools/window584.py HOST CH`, the CAL square wave of 1 MHz, against the edge trigger at the same levels.
- **On the scope** (2026-12-30, firmware 1230-2018, scopegui r0.67, channel 4, 200 mV/div):
  - The ways out are right for nine windows: both, one or none, by which of the two levels lie within the signal. DC, AC and LFREJ, too.
  - **At rest** both levels act within 0.03 divisions of the edge trigger's.
  - **An edge has to be in the window for 0.45 ns:** none of the edges of up to 0.46 ns triggered, from 0.44 ns on they do. The operator's
    manual has 0.5 ns. It counts from the whole hysteresis (0.6 divisions) beyond the level at which the edge comes in. The CAL signal's own
    edges are too fast for ±0.8 divisions and less; at 200 MHz bandwidth ±0.6 is the limit, at 25 MHz ±0.4 works.
  - At ±0.3 and less the two thresholds meet, and there is no trigger at all. The menu ends at ±0.4, as 9.3.0's.
  - **The trigger's place:** downwards as the edge trigger's, within 0.1 ns. Upwards 0.1 to 0.35 ns before it, and 1.2 ns where the CAL
    signal's edge is almost flat (0.13 divisions per ns): the upper level acts 0.05 to 0.15 divisions low on edges. The validate
    comparator's own centre is not measured (§11.31). Not corrected.
  - Hold-off by 1 and by 5 events leaves one way out only, by 2 both, as it should with two events a period.
- In RIS a signal that leaves both ways lays two waveforms over each other; a hold-off by one event should keep them apart [inferred].
- `window584.py`'s comparison of the levels in part 3 came after this run: tried on the simulated adapter only.
- Open: channels 1 to 3, HFREJ, the menu on the panel.

## 11.50 The sources EXT and line

- **Menu:** TRIGGER SETUP, trigger on 1 2 3 4 Ext Ext5 Line (operator's manual; docs/20 §7). Ext5 is the EXT input behind its divider by 5.
- **Commands** (hardware trigger only). Model: sources `LC584_SRC_EXT` and `LC584_SRC_LINE`, `lc584_ext_set()`:

  | Command | What |
  |---|---|
  | `trig584 ext\|ext5 pos\|neg\|win <level V> [coupling] [size V]` | levels in volts at the BNC, to ±1.2 V and ±6 V |
  | `trig584 ext50 on\|off` | 50 Ω at EXT, only while the overload watch runs |
  | `trig584 line pos\|neg` | the mains: an edge, no level, no coupling |
  | `trig584 std` | reads the EEPROM records, EXT's too, and prints them |

- **MST429 inputs** [read, docs/chips/lc584/mst429.md §4.1]: EXT is input 4, line input 6. A pattern has two bits for an input, used and inverted, so
  they lie in its high byte: EXT 0x01. For the mains 9.3.0 sets the inverted bit with the positive slope: 0x30, negative 0x10.
- **EXT's comparator** is the fifth HTR420, with thresholds of its own (trigger DAC and validate DAC of the group E). Its control word is a
  channel's, for couplings, slopes, Window and the SMART types alike.
- **EXT's levels come from the factory**, record "9614-3 E" of the board's EEPROM, 88 bytes, little-endian [read]. After the 12-byte name: the
  path's delay in s, a second number not used here, the divider, then for each comparator the lines for a rising and for a falling edge, two
  points of code and volts each. This board's:

  | Comparator | rising | falling |
  |---|---|---|
  | trigger | 3203.2 codes/V, 0 V at 8122.5 | 3209.0 codes/V, 0 V at 8301.6 |
  | validate | 3170.3 codes/V, 0 V at 8167.0 | 3180.5 codes/V, 0 V at 8345.0 |

  So the hysteresis is ±28 mV about a centre of −6 mV, the divider 5.378, the path 10.367 ns. The model takes a comparator's mean slope,
  which is within 4 codes (1.3 mV) of the record. Without a plausible record: 3200 codes/V, ±28 mV, divider 5.
- **`_TRTV_E`** (docs/05 §3.5): bit 5 = 0 puts the divider in, bit 4 = 1 the 50 Ω. Selection 0 of the multiplexer gives the mains to both TV inputs;
  the adapter's word 0xA0 has always had that, 9.3.0 writes 0xA2 without a TV source.
- **50 Ω at EXT:** its overload is bit 12 of SDROV. The board opens the 50 Ω itself for as long as that lasts [schematic]; the adapter then goes to
  1 MΩ, as 9.3.0 does, and the screen says so (`WAVE_CH_EXT_OVERLOAD`).
- **The trigger's place** [read]: 9.3.0 has a path for each source: 12.4 ns for a channel (its records here have none, that is the default),
  10.367 ns for EXT, 0 for line. A trigger is late by its path, so with a shorter one less is to be taken off: the mark moves by +2.03 ns for EXT
  and +12.4 ns for line. Until firmware 1230-2044 both had the wrong sign (§11.52).
- **SMART types** take Ext and Ext5, not Line. The screen goes to the active channel then; the model keeps the mains an edge trigger.
- **Simulator:** a signal of its own at EXT (`wave_sim.ext`, nothing by default) and mains of 59.98 Hz.
- **Test:** `tools/line584.py HOST [CH]` for the mains, without a signal: time stamps of a sequence, the two slopes, hold-off, the hum of an open
  probe, and what the EXT record gives.
- **Line on the scope** (2026-12-30, firmware 1230-2044, scopegui r0.69), 0 bad:
  - A trigger in each of 39 periods on either slope, 16.663 ms (60.015 Hz), from one to the next even to 1 and 2 us rms, 4 us at most.
  - The negative slope comes 7.95 ms after the positive one; the way it is measured is good to about 1 ms, half a period is 8.33 ms.
  - Hold-off by 1 and 3 events: every 2nd and every 4th period.
  - **Against hum on channel 1**, a loose wire on the 10:1 probe, 71 mV at the BNC: it stands still, the mean of 6 frames is as high as each one. The
    slopes are 172 degrees apart, 7.95 ms again, so they are not quite half a period apart; the comparator's threshold is a little off the
    middle [inferred].
  - Pos triggers at +83 degrees of that hum, seen as a sine, Neg at -105 degrees. A wire picks the mains up through a small capacitance, into
    10 Mohm, so its hum leads by almost 90 degrees: Pos is within about 10 degrees (0.5 ms) of the mains' rising zero and Neg within about 15 of the
    falling one, as the manual has it [inferred]. A wire next to the other leg of a split-phase supply would turn that over; not checked
    with a transformer.
- **EXT's record as the adapter reads it** there: 3206.1 codes/V, 0 V at 8212 ± 90, divider 5.378, path 10.367 ns: the values above.
- **EXT on the scope:** §11.52.
