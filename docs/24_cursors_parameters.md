# 24 Cursors and parameters (CURSORS/MEASURE)

The CURSORS/MEASURE key of the LC584's panel on the AI-64 screen, after the LC series operator's manual (chapter 14
and appendix D). Pass/Fail testing and the disk-drive measurements are left out.

| Part | Where |
|---|---|
| The parameters (portable C, MIT) | `sw/math/wmeas.c`, `wmeas.h` |
| Host tests (signals with known values) | `sw/host/test_meas.c` |
| Menus, cursors, statistics | `sw/scopegui/measure.cpp` |
| Drawing | `sw/scopegui/lcscreen.cpp`: `drawCursors`, `drawParams` |

## 1. Menus

| Menu | 1 | 2 | 3 | 4 | 5 | 6 (knob 1) | 7 (knob 2) |
|---|---|---|---|---|---|---|---|
| MEASURE, Cursors | Off / Cursors / Parameters | Time / Amplitude | Relative / Absolute | Diff-Ref / Diff & Ref | | Ref cursor, Track Off / On | Difference cursor |
| MEASURE, Parameters | same | Std Voltage / Std Time / Custom | statistics Off / On | on trace, or CHANGE PARAMETERS | | from, Track Off / On | to, and the points between |
| CHANGE PARAM | On line 1–5 | Category | | DELETE ALL, or MORE … SETUP | | measure | of, or the two sources |
| SETUP | | | | levels are absolute / percent | hysteresis | from (level, edge) | to |

RETURN goes one level up. A cursor moves by 0.01 division a step, by more when the knob is turned fast.

**Cursors.** Time cursors are arrows on every trace (reference from below, difference from above), or one cross-hair
in Absolute; a bar at their end says that they are on a sample. Amplitude cursors are dashed lines. The values are in
the trace labels, the time and 1/Δt under the grid; a trace with its own horizontal scale (a zoom, a spectrum) has a
line of its own. With Track a bar at the top or left edge shows the distance that is kept.

**Parameters.** Standard Voltage: pkpk, mean, sdev, rms, ampl. Standard Time: period, width, rise, fall, delay. Custom:
up to five on any traces. The statistics (average, low, high, sigma, sweeps) go on while they are not shown; they start
again on CLEAR SWEEPS and when an acquisition setting or the parameter changes.

## 2. How the values are found

- **top, base:** the peaks of a 100-bin histogram, one in each half of the range. Where none stands out, maximum and
  minimum are taken (a sine), with the crossed-out pulse as a warning.
- **50 % crossings:** with a hysteresis of 20 % of the amplitude. period, freq, duty and the cyclic values (cmean,
  crms, csdev, cmedian) are over whole periods from the first crossing, at most 100. width is that of the pulses that
  start as the first one after the left cursor: positive or negative.
- **rise, fall:** 10–90 % (r20-80%, f80-20%; any levels with r@level, f@level), the mean of all edges. `<`: an edge
  passed between two points, so the value is an upper limit.
- **Two traces:** Δdly (first 50 % crossings), Δt@lv (any levels and edges), Δc2d± (each clock edge to the next or
  from the last data edge), phase (how far the first source is ahead, from the rising edges).
- **Symbols:** pulses = mean of several periods, sine = whole periods, crossed pulse = no two levels, `<` = upper
  limit, arrows = points at the ADC's end.

## 3. Resolution

The values come from the points of the frame on the screen, not from the whole record. While Parameters is on, the
screen asks for as many points as the wave protocol carries (2000–4000 on 10 divisions instead of about 1000; every
sample at the fast time bases). A pulse shorter than 1/400 division at the slow time bases can be missed, and an edge
of few points reads long: the simulator's edge of 2.4 ns reads 2.8 ns at 500 ns/div (points 1.5 ns apart) and 2.41 ns at
5 ns/div. Measure edges at a time base that shows them.

The time cursors follow the drawn curve (sin(x)/x at the fast time bases); the parameters take straight lines between
the samples.

## 4. State

2026-12-24, scopegui r0.38 on the scope, the CAL signal (1.00 V square) on channel 1, 140 to 290 sweeps each:

| CAL | Time base | Averages |
|---|---|---|
| 1 kHz | 500 µs/div | ampl 0.9999 V (sigma 0.6 mV), pkpk 1.085 V, mean 509.9 mV, period 1 ms, width 500.3 µs, rise and fall < 1.5 µs |
| 1 MHz | 500 ns/div | period 1 µs (sigma 74 ps), width 498.8 ns (0.11 ns), rise 9.7 ns (0.6), fall 9.5 ns (0.5) |
| 1 MHz | 5 ns/div | rise 8.5 ns (5.3 to 13.2), delay 0.41 ns (0.04) |

The CAL edge is fast to about 80 % and then creeps, so its 90 % point, and with it the rise time, is uncertain. At
500 ns/div the screen keeps its 50 frames/s with Parameters on; at 500 µs/div the longer frames halve it to 25.

Custom (pkpk, freq, duty 50.02 %, width, over+) and the amplitude cursors were tried on the same signal with r0.39.
Not tried on the scope: the panel's knobs, other channels, two-trace parameters.

XY display and persistence do not exist here, so
their cursors do not either.
