# 25 Persistence (ANALOG PERSIST)

The ANALOG PERSIST key and the persistence menus on the AI-64 screen, after the LC series operator's manual (chapter 11).
Written 2026-12-28.

| Part | Where |
|---|---|
| The map: hits, fading, shades (portable C, MIT) | `sw/math/wpers.c`, `wpers.h` |
| Host tests | `sw/host/test_pers.c` |
| Menus, which sweeps go in | `sw/scopegui/persist.cpp` |
| Drawing | `sw/scopegui/lcscreen.cpp`: `drawPersist` |

## 1. Menus

| Menu | 1 | 2 | 3 | 4 | 5 | 6 (knob 1) | 7 (knob 2) |
|---|---|---|---|---|---|---|---|
| DISPLAY SETUP, off | | Persistence OFF / On | Dot Join OFF / On | trace labels | Screen Setup (docs/20 §7) | | Grid intensity |
| DISPLAY SETUP, on | | Persistence, and for how long | Persistence Setup | trace labels | Screen Setup | For trace | saturate at |
| PERSISTENCE | Last Trace OFF / On | Persist for 0.5, 1, 2, 5, 10, 20 s, Infinite | | Persist All traces / Top 2 | Using Analog / Color Graded | For trace 1–4, A–D, All | saturate at |

- ANALOG PERSIST does the same as "Persistence". The settings start as in the original firmware: off, Last Trace on, Infinite,
  All traces, Analog, 50 %.
- **saturate at:** places with this share of the most hits, or more, have the brightest shade; those below take the other
  shades. A lower value shows rare events better. The key switches between 0 % (every hit is the brightest) and the value
  before. With "All" the value is set for all traces; the one shown is that of trace 1.
- **Top 2:** the first two of the trace labels. The others are lines.
- The sweeps in the maps are counted under the grid.
- Not here: XY display and more than one grid, which share these menus on the LC.

## 2. The map

- One map for each trace: 100 columns a horizontal division, and a row for each code of the ADC (32 a division).
- **A sweep** goes in as a scope's beam would draw it: every column gets one hit, spread over the places that the trace crosses
  there. So flat parts are bright, and a fast edge is a closed, faint line. With Dot Join off only the samples count.
- **Shades:** a place's hits against the most hits of its map. Analog: 35 to 100 % of the trace's colour, the brighter one where
  traces cross. Color Graded: violet (few) to red (most), one spectrum for all traces.
- **Persist for T:** the hits fade to a tenth in T, and a place without a new hit for T is empty. Without triggers the picture
  gets darker and goes. While the acquisition is stopped it stays.
- **Peak Detect** (docs/12 §11.33): the extremes go in too. In RIS and Sequence each new picture is a sweep. A roll has no
  sweeps: its traces stay lines.

**What goes in and what starts it again**
- CLEAR SWEEP, a changed acquisition setting, or a changed definition, scale or zoom of a trace A–D start the maps again.
- A sweep that can be from before the change stays out, as with the averages (docs/22 §1).
- STOP and the trigger modes are no such change: the maps go on after a stop. The same holds now for the averages, extrema and
  statistics. Before, a sweep still on its way at STOP threw them away: an average of 10 showed 1 sweep (found with a stand-in
  adapter, 2026-12-28).

**More sweeps:** without persistence the screen asks for a frame every 20 ms. With it, the next one is asked for as soon as one
has come, and all of them go into the maps; the picture is made anew 25 times a second.
- **Many sweeps a frame** (docs/20 §2, Burst): the adapter takes as many as fit into 20 ms, with 55 µs or so between them, and the
  screen program puts every one into the maps. It asks for no more than it can take in within 10 ms, by the time the last ones
  took, and for the next frame before it starts on this one. So the picture and the knobs keep up.
- The traces A–D are computed for every sweep, so averages and extremes count them all. The parameters are those of a
  frame's last sweep.
- SINGLE, RIS, Sequence, and Peak Detect where the points leave samples out, stay at one sweep a frame.

## 3. How the original does it

[read] in 9.3.0:
- A map for each trace: 256 rows by the screen's columns, 16 bits a place, saturating.
- Each sample adds 1, by the CPU, from the waveform's bytes. Samples at the ADC's limits (−128 and 127) are left out. Here they
  are at the grid's edge, so that a glitch over the edge is not lost.
- Every 0.3 × "Persist for" all places are halved.
- The MDA430 (docs/chips/lc584/mda430.md) is a chip for this. The firmware creates it only with an MTC428 of revision above
  2.1; the board here has 1.13 (0x1D), so it works without.
- No use of the MNX427 was found in this code.

## 4. State

On the scope (2026-12-28), CAL on channel 1, a 5 kHz square of ±2.5 V on channel 2 (the trigger). One sweep a frame: scopegui
r0.49, firmware 1228-1534. Many: r0.50, firmware 1228-1920 and 1228-2036. The processor time is that of scopegui, of one of the
AI-64's two cores.

| Time/div | Channels | Sweeps a second, one a frame | Many a frame | Processor time, one | Many |
|---|---|---|---|---|---|
| 5 ns | 4 | 250 to 290 | 580 | 70 to 72 % | 52 to 60 % |
| 5 ns | 1 | | 1800 | | |
| 500 ns | 4 | 81 | 108 | 53 % | 46 % |
| 50 µs | 4 | 70 | | 60 % | 53 % |
| 50 µs | 1 | | 280 | | |
| 50 µs, without persistence | 4 | 50 (none) | | 19 % | 20 % |

The screen shows 25 to 46 pictures a second with it. The adapter alone gives 1250 (four channels) and 2290 sweeps a second at
5 ns/div with this signal (docs/12 §11.37).

- Analog and Color Graded, Last Trace on and off, 2 s and Infinite, and STOP (the picture stays) look as they should. A change
  from 500 mV to 2 V/div during the run left no trace in the map.
- Not tried on the scope: the key and the knobs by hand, Top 2, traces A–D, Peak Detect, RIS, Sequence.
- Seen at 5 ns/div: the edge crosses the trigger level about 2 ns before the trigger mark. That is the trigger comparator's
  hysteresis on an edge of 12 ns (docs/12 §11.36), not the drawing.

What a sweep costs on the AI-64 (`pm_points()` and the sin(x)/x between the samples, one channel), before r0.50 and since:

| Trace | Before | Now |
|---|---|---|
| 5 ns/div, an edge, 100 samples | 192 µs | 85 µs |
| 1000 points, flat with noise | 90 µs | 66 µs |
| 1000 points, a sine of 10 periods | 192 µs | 184 µs |
| 1000 points, a sine of 100 periods, a solid band | 1.2 ms | 1.1 ms |

## 5. Open

- **Every sample at slow time bases:** a frame has about 1000 points of the record. The MNX427's histogram for each column
  (docs/chips/lc584/mnx427.md §5.2) would have them all. To be measured first.
