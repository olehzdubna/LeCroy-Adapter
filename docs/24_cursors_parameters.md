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

**Amplitudes: every sample.** With the hardware trigger the frame has a histogram of all samples between from and to
(docs/12 §11.34). minimum, maximum, pkpk, top, base, ampl, over+, over−, mean, median, rms, sdev, area and the arrows for
the ADC's ends come from it, and "to" and points show the number of samples. So a peak between two points counts, and
pkpk is larger than the drawn trace shows (Peak Detect draws it). It counts whole points, so an end can be one point off.
When from, to or the time base has just changed, the frame's histogram is of another part: the values are then the points',
and that sweep is left out of the statistics. The same holds when from or to is moved while stopped, until the next
trigger.

Roll, Sequence, RIS, math traces and the 93xx have no histogram: the points, as below.

**50 % crossings: every sample** (docs/12 §11.35). period, freq, width, duty, delay, Δdly, phase and cycles come from the
crossings that the adapter finds in all samples between from and to, up to 201 of them (100 periods). So a signal whose
period is shorter than the spacing of the points still has its period. The search takes from a few ms to as long as the
transfer, or longer, so the screen asks for it only for the traces of such a parameter, and also for the cyclic voltages. An input
with several digitizers is searched in the samples of the first one. A frame that was asked for before the trace or the
parameter changed lacks them: it is left out of the statistics too. So is one that can be from before a setting changed: asked
for while a command was still on its way to the adapter. A change of V/div sets the attenuator, then the gain, then the offset, and
a sweep can be taken in between: the generator's edge of 11.8 ns then read 2.6 to 2.9 ns (scope, r0.46 and a test with 100 changes,
2026-12-28). The cyclic voltages take their whole periods from the
crossings and their values from the points; periods with no point in them have none.

**Edge times: every sample too.** rise, fall, 20–80 % and 80–20 %, and r@level and f@level at those per cents, come from the samples
beside the same crossings: up to 100 edges of each kind, of which the mean is shown. The adapter goes from the middle of an
edge outwards, no further than the edges beside it, until the samples pass the two levels: each of the first 16 samples, then
steps of an eighth of the way at most.

An edge with fewer than two samples between its levels has only an upper limit, shown with `<`: one sample's time, or what the
lines between the samples give if that is longer. This holds for the points of a frame as well.

**Other times: the points of the frame on the screen,** not the whole record: r@level and f@level at other levels, t@level,
Δt@lv, Δc2d±. Without a histogram this is so for all times. Their levels are from top and base as above. While Parameters is on, the screen asks for as many points as the wave protocol carries (2000–4000 on 10
divisions instead of about 1000; every sample at the fast time bases). A pulse shorter than 1/400 division at the slow
time bases can be missed.

**Digits.** A time, and freq, duty and phase, is shown as far as it is known: to a tenth of the spacing of the samples (or of the
points, where it comes from those), divided by the number of periods or edges in the mean (`wp_value.step`). At least four
digits and at most seven; the columns of the statistics have room for nine characters. Zeros at the end stay. This is the
resolution, not the accuracy of the time base. An upper limit (`<`), sigma and the amplitudes have four digits.

A single sweep can be off by up to one sample over the periods in the mean, when a fast edge passes from one side of a
sample to the other between the first and the last period. On the scope (r0.44 and r0.45, 2026-12-28) the generator's 200 µs at 500
µs/div, 24 periods and 0.5 µs a sample, had one such sweep in about 150: lowest 199.987 and 199.990 µs, highest 200.001 µs, sigma
1.2 ns. A calculation with a generator 0.5 to 1 ppm off the scope's clock gives the same. The CAL signal comes from the scope's
clock and has none.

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

With the histogram (r0.42, firmware 1228-1429, 2026-12-28) the 1 kHz CAL signal at 500 µs/div, 143 sweeps of 9997 samples:
ampl 1.002 V (sigma 0.5 mV), pkpk 1.100 V, mean 496.9 mV (0.2 mV), sdev 501.3 mV, still 25 frames/s.

With the level crossings (r0.43, firmware 1228-1503, 2026-12-28), Standard Time, sigma over the sweeps:

| Signal | Time base | Sweeps | period | width |
|---|---|---|---|---|
| CAL 1 kHz, channel 1 | 500 µs/div | 142 | 1 ms (2.6 ns) | 500 µs (4.2 ns) |
| CAL 1 kHz, channel 1 | 20 ms/div | 23 | 1 ms (3.7 ns) | 500 µs (84 ns) |
| generator 5 kHz, channel 2 | 500 µs/div | 147 | 200 µs (1.6 ns) | 100 µs (2.5 ns) |
| generator 5 kHz, channel 2 | 20 ms/div | 23 | 200 µs (1.9 ns) | 100 µs (26 ns) |

With the edge times of every sample (r0.47, firmware 1228-1534, 2026-12-28): at 500 µs/div rise and fall of both signals < 500 ns,
at 20 ms/div < 20 µs (before < 1.5 µs and < 60 µs). The generator's rise is 11.8 ns (sigma 0.8 ns, 276 sweeps) at 500 ns/div,
0.5 ns a sample, and 13.2 ns at 5 µs/div, 5 ns a sample: with two or three samples on it an edge reads somewhat long.

At 20 ms/div the points are 60 µs apart and the samples 20 µs. The frame rate stays at 26 a second at 500 µs/div and 5 at 20
ms/div, where the record alone takes 200 ms.

Custom (pkpk, freq, duty 50.02 %, width, over+) and the amplitude cursors were tried on the same signal with r0.39.
Not tried on the scope: the panel's knobs, other channels, two-trace parameters.

XY display does not exist here, so its cursors do not
either.
