# 22 — Waveform math (traces A–D) and the CAL BNC set-up

The LC series processes waveforms on four traces, A to D, besides the four channels. This document describes how
the rebuild provides them on the AI-64 screen (`sw/math`, `sw/scopegui`), and the CAL BNC set-up from the
UTILITIES menu (firmware `calbnc`, the screen's CAL BNC SETUP). Written from the LC operator's manual's description
of each function (its menus, scaling rules and tables), not from LeCroy's code.

## 1. What the LC series offers

- **Traces A–D.** Each is a zoom of a source or a math function of one or two sources. A source is a channel, a
  memory, or another trace, so functions chain: A the average of 1, B the FFT of A, C a zoom of B. A trace can't take
  itself, directly or through others.
- **Math types** (MATH SETUP, REDEFINE A–D; "use Math?" No is a zoom):

  | Type | What |
  |---|---|
  | Arithmetic | sum, difference, product, ratio of two sources |
  | Average | summed (a fixed number of sweeps, then it stops) or continuous (an exponential weighting 1:1 … 1:1023) |
  | Enhanced resolution | a low-pass FIR of 0.5 to 3 bits in 0.5-bit steps: 2, 5, 10, 24, 51 or 117 taps, −3 dB at 0.5, 0.241, 0.121, 0.058, 0.029, 0.016 of Nyquist, no phase shift, unity at DC; the record shrinks by the filter |
  | Extrema | roof, floor, or both (envelope) over a number of sweeps |
  | FFT | power spectrum (dBm), power density (dBm/Hz), magnitude, phase, real, imaginary; five windows; DC suppression |
  | FFT average | the power average of the spectra of an FFT trace |
  | Functions | negation, absolute value, square, square root (of the absolute value), reciprocal, exp, exp10, ln, log10, derivative, integral |
  | Rescale | a·x + b |

- **FFT scaling** (the manual's rules, which we keep): the points from the left screen edge; the window; the
  transform scaled by 1/N and by the window's coherent gain, the bins below Nyquist doubled, so that a sine of 1 V
  peak reads 1 V; power in dBm with 0 dBm = 1 mW into 50 Ω (0.316 V peak); the power density is the power spectrum
  less 10·log10(ENBW·Δf). N need not be a power of two (the instrument's record sizes are 1-2-5 numbers).
- **Windows** (the manual's table): rectangular (1; ENBW 1.0 bin; coherent gain 0 dB), von Hann (0.5, −0.5;
  1.5; −6.02 dB), Hamming (0.54, −0.46; 1.37; −5.35 dB), flat top (0.281, −0.521, 0.198; 2.96; −11.05 dB),
  Blackman–Harris (0.423, −0.497, 0.079; 1.71; −7.53 dB). The table's Blackman–Harris gain fits a0 = 0.42 rather
  than the 0.423 it lists: with 0.423 it is −7.47 dB.
- **Accumulations** (averages, extrema, FFT average) start again on CLEAR SWEEPS and when an acquisition setting
  changes. A sweep that can be from before the change, asked for while a command was still on its way to the adapter, is
  shown but not taken in (`wm_engine.skip`; docs/24 §3). On the scope (2026-12-28), a ±2.5 V square, 500 mV to 2 V/div, 10
  sweeps: before (r0.47) the envelope went to full scale in 4 of 5 tries and the average read about ±3.1 V in 2 of 5; with
  r0.48 none of 10 was wrong.
- **Controls** (the ZOOM + MATH block): TRACE ON/OFF A–D, SELECT A B C D (which trace the zoom knobs work),
  horizontal and vertical ZOOM and POSITION knobs, RESET (the zoom off), MATH SETUP. Not yet here: Multi-Zoom and
  Auto-Scroll, "for Math use max points", sin(x)/x interpolation, memories M1–M4 as sources, sequence segments.

## 2. The math core (`sw/math`, portable C, MIT)

- **`fft.c`**: a complex FFT of any length, mixed radix with decimation in time, in the manner of KISS FFT but
  written anew (FFTW is GPL, and TI's FFTLIB is licensed for TI devices only). Butterflies of their own for radix 2,
  3, 4 and 5, a generic one for any other factor (a large prime factor costs that many operations a point).
  Single precision, twiddles computed in double. `fft_smooth_size(n)` gives the largest size ≤ n with factors 2, 3
  and 5 only: the FFT takes that many of the screen's points.
- **`wmath.c`**: the waveform (`struct wm_wave`: values in their unit, x0 and dx in s or Hz, the unit, the sweep
  count, a scale hint), the trace definitions (`struct wm_def`) and the engine (`struct wm_engine`: four
  definitions, which are shown, the results, and the screen's time window for the FFT). `wm_eval()` computes the
  shown traces and what they need, in their order of dependence; a trace met again while it is being computed is a
  loop and gets the error "circular". `wm_channels_needed()` tells which channels the frames must hold, through
  chains too.
- **Units** follow the function: V·V → "V^2", V/V → none, derivative "V/s", integral "Vs", sqrt "V^.5", exp and log
  take the number without its unit, spectra "dBm", "dBm/Hz", "deg". A function without a value (ln of a negative
  value, 1/0) gives NaN, which the screen leaves as a gap.
- **ERES filters:** designed at start-up to the table: for each step a family of filters from the narrowest (a box
  of the given taps) through a Hann shape to Hann-windowed sinc filters of rising cut-off, and a bisection to the
  one whose response at the table's frequency is −3 dB. Their noise gain matches the steps: 0.50, 1.00, 1.50, 2.03,
  2.52, 2.95 bits for white noise.
- **Phase** is set to 0 where the bin is below 1/1000 of the largest, as noise has no meaningful phase.
- **Host tests** (`sw/host/test_math.c`, `make -C sw/host`): the FFT against a plain DFT at 21 sizes (1 to 2500,
  primes included); a 1 V peak sine reads 1 V and 10 dBm, 0.316 V peak reads 0 dBm, a sine reads −90° against a
  cosine; the power density; a tone between two bins loses 3.92 dB with the rectangular window and almost nothing
  with the flat top; DC doubled, and gone with suppression; the screen window picks the points; the five windows
  against the table; the ERES taps, unity at DC, −3 dB points and bits, and a step through ERES stays centred;
  summed (stops at its count) and continuous averages, extrema with their views, CLEAR SWEEPS, a restart on a
  different record; arithmetic with sources shifted in time, refused with different time bases; derivative,
  integral, sqrt, ln and rescale with their units; a chain 1−2 → FFT → FFT average (half the power is −3 dB), FFT of
  a spectrum and FFT average of a time trace refused, a loop found; the channels a chain needs.
- **Speed** (PC, one core, -O2): FFT of 1000 points 11 µs, 2000 23 µs, 2500 30 µs, 4096 46 µs, 5000 69 µs; four
  traces of 4000 points (1−2, its FFT, ERES 3 bits, an FFT average) 0.65 ms, mostly the 117-tap ERES filter and the
  logarithms. On the AI-64 (r0.12, 1920 × 1080, the four traces of §3 at 25 frames/s): 24–25 % of one A72 core
  for the whole app, against about 18 % without traces; most of the difference is drawing four more traces. The
  C7x DSP is not needed for this.

## 3. On the screen (`sw/scopegui`)

- **Data:** each frame's channels go to the engine in volts, (count / counts per div − offset div) × V/div from the
  frame header, at their times from the trigger. The engine runs after every frame (and after a change while the
  acquisition is stopped). The frame requests include the channels the shown traces need even when those channels
  are off (`need_mask` in the ui core).
- **Accumulations** restart when any acquisition setting changes (a byte compare of the ui core's settings without the trigger
  mode, so that STOP keeps them), on CLEAR SWEEP, and when a definition changes.
- **Menus** (the CHANNEL and SETUP groups of docs/20 §7 are unchanged):

  | Group | MENU 1 | MENU 2 | MENU 3 | MENU 4 | MENU 5 | MENU 6 (upper knob) | MENU 7 (lower knob) |
  |---|---|---|---|---|---|---|---|
  | ZOOM + MATH (MATH SETUP) | REDEFINE A and what A is | REDEFINE B | REDEFINE C | REDEFINE D | | | |
  | SETUP OF A, zoom | use Math? No/Yes | | | | | | zoom of (source) |
  | Arithmetic | use Math? | Math Type | operator | | | 1st | 2nd |
  | Average | use Math? | Math Type | Avg Type Summed/Continuous | | | for N sweeps, or weight 1:N | of |
  | Enh.Res | use Math? | Math Type | | | | enhance by 0.5–3 bits | of |
  | Extrema | use Math? | Math Type | show Envelope/Roof/Floor | | | for N sweeps | of |
  | FFT | use Math? | Math Type | result | window | suppress DC | points and Δf (shown) | of |
  | FFTAVG | use Math? | Math Type | | | | for N sweeps | of FFT |
  | Functions | use Math? | Math Type | | | | function | of |
  | Rescale | use Math? | Math Type | of | | | multiply by (key: sign) | add (key: zero) |
  | UTILITIES | HARDCOPY SETUP | TIME/DATE SETUP | GPIB/RS232 SETUP | MASS STORAGE UTILITIES | SPECIAL MODES | CAL BNC SETUP | |
  | CAL BNC SETUP | mode | SET TO DEFAULT | shape Square/Pulse (CAL signal) | | | amplitude (and into 50 Ω) | frequency (CAL signal) |

  A MENU key steps a list or an option; the source menus also step with their key. Sweep counts go in 1-2-5 steps
  up to 10⁶. RETURN goes up one level (SETUP OF A → ZOOM + MATH, CAL BNC SETUP → UTILITIES), else closes the menus.
  Of UTILITIES only CAL BNC SETUP works yet.
- **Keys:** TRACE ON/OFF A–D (`ZOOM TRACE A`…`D` in the key map) show and hide a trace and select it; SELECT A B C D
  steps through the shown traces; RESET takes the zoom and scale of the selected trace back to their start; CLEAR
  SWEEP restarts every accumulation.
- **Knobs** (the selected trace): ZOOM X magnifies in 1-2-5 steps (to 0.4 points a division at most), POSITION X
  moves the zoom window by 0.2 of a zoomed division a step, ZOOM Y steps the units/div, POSITION Y moves the zero by
  0.1 div.
- **Scales:** a time trace's horizontal axis is the main time base, magnified about the screen's centre; a
  spectrum's 10 divisions hold its half sample rate (Hz/div a 1-2-2.5-5 value; the original has only 1-2-5), magnified from 0 Hz. A new result is
  scaled once: a zoom, average, ERES or extrema lies on its source (the channel's V/div and zero, or the other
  trace's scale); a spectrum in dB gets 10 dB/div with its largest value one division under the top; anything else
  its hint or a 1-2-5 scale from its range, centred.
- **Drawing:** under the channels, in orange (A), violet (B), red (C) and mint (D); an envelope as its roof and
  floor; the trace's letter at its zero on the grid's right edge. The labels on the left list the channels, then
  the traces with their definition, horizontal and vertical scale (an error, such as "needs an FFT trace", in
  place of the scales), and the sweep count of an accumulating trace; beyond five labels they are two lines each.
  The selected trace's label has a heavier frame.
- **On real frames [2026-12-20]:** CAL at 10 kHz on BNC 1, 50 µs/div, trigger on 1; A = AVG(1), B = FFT(1) zoomed
  ×20 (5 kHz/div), C = ERES(1), D = FFTAVG(B). The FFT shows the DC bin, the 10 kHz line at about +5 dBm (a 1 V
  p-p square's fundamental is 0.64 V peak, 6.1 dBm) and the 30 kHz line 9.5 dB under it; the FFT average the
  odd-harmonic comb 20 kHz apart. With every frame triggered (25 frames/s), AVG(1) and ERES(1) lie on trace 1.
  A summed average of frames in AUTO takes in the untriggered ones too (at 100 µs/div,
  where the software trigger mostly misses, it is no average of anything).
- **Keyboard** (bench): M MATH SETUP, U UTILITIES, 5–8 TRACE ON/OFF A–D, Tab SELECT, R RESET, C CLEAR SWEEP, Z/X ZOOM
  X, [ / ] ZOOM Y, , / . POSITION X, ; / ' POSITION Y.

## 4. The CAL BNC set-up

- **What the hardware has** (docs/chips/lc584/calosc_beep.md §4.1, docs/19 §2.20, docs/12 §11.14):
  - the selector, bits 7..5 of the calibrator latch: square wave, 25 ns pulse, trigger out, ground, DC level,
    trigger enable (ready);
  - the high level: precision DAC E output 1, 0 V at code 8191.8 and 1.000 V at 0x3FFF into 1 MΩ (half into 50 Ω);
  - the repetition: the MTB411's DV register, 500 Hz to 2 MHz in 1-2-5 steps (0x3E, 0x3A, 0x38, 0x2E, 0x2A, 0x28,
    0x1E, 0x1A, 0x18, 0x0E, 0x0A, 0x08); 0 gives 8 MHz.
- **The operator's modes** (UTILITIES, CAL BNC Setup): CAL signal (square or pulse), Off (ground), Pass/Fail (ground
  here: no pass/fail tests yet), Trigger Out, Trigger Rdy (trigger enable), DC Level; the amplitude 0.05–1 V; the
  frequency 500 Hz–2 MHz; SET TO DEFAULT, a 1 kHz square wave of 1 V, which is also the power-on state.
- **Firmware:** `lc584_calbnc()` (`sw/model/lc584.c`) writes DAC E, DV and the selector bits, keeps the other latch
  bits (bit 4, the internal calibration signal; bit 0 is never written), and records the set-up in `lc584_regs`.
  `lc584_init` ends with the default. Shell: `calbnc` shows it, `calbnc default`, `calbnc <cal|off|passfail|trigout|
  trigrdy|dc> [square|pulse] [Hz] [mV]` (what is left out stays). Host tests against the mock: the default after
  init, each mode's bits with bit 4 kept, DAC codes 0x2199 (50 mV), 0x2666 (200 mV), 0x2FFF (500 mV), 0x3FFF (1 V),
  DV by frequency, and nothing written for a frequency off the list, a level out of range or an unknown mode.
- **Screen:** CAL BNC SETUP sends `calbnc` at each change, on every new connection, and with the other settings after
  an `lc584 init`.
- **On the instrument [measured 2026-12-20]** (`tools/calbnc584.py`: the CAL BNC cabled to BNC 1, the wave port,
  BNC 1 at 200 mV/div with 0 V at −2.5 div unless noted):
  - `lc584 init` leaves `cal square, 1000 Hz, 1000 mV (latch 00)`. DV reads back 0x7A for the 0x3A written (bit 6
    reads as set).
  - Modes: CAL signal square 1 kHz −0.016 / +0.985 V (the channel's own zero is −16 mV here), mean 0.48 V; Off,
    Pass/Fail and Trigger Out 0 V (no trigger pulses: the software trigger does not drive the trigger
    circuits); Trigger Rdy a steady high level, 0.985 V at 1000 mV (the armed state, or the level alone: open);
    DC Level 0.985, 0.484 and 0.035 V at 1000, 500 and 50 mV; the pulse at 1 kHz is not seen at 1 µs a point (too
    short).
  - Square wave amplitude at 1 kHz, each on a range where it is about 5 divisions: 1000 mV → 1001.2 mV (200 mV/div),
    500 → 501.6 (100 mV/div), 200 → 200.6 (50 mV/div), 50 → 50.1 mV (10 mV/div): within 0.3 %.
  - Frequency from the times between edges, 1 kHz to 2 MHz: all within 0.1 % (2 MHz −0.03 %). 500 Hz has only one
    edge in the longest record (1.07 ms at 1 µs a point).
  - The 25 ns pulse at 2 MHz and 1 MHz (0.5 and 1 ns a point): 26–27 ns between the middle crossings, top about
    0.90 V with a peak of 0.98 V.
  - Refused with the usage line: 3000 Hz, 1001 mV, 40 mV, an unknown mode.

## 5. Open

1. FFTs longer than a frame (4096 points today): "for Math use max points" needs the full record from the adapter
   (the LC584 has up to 4 MB a channel), which the wave port does not carry yet.
2. Multi-Zoom and Auto-Scroll; sin(x)/x interpolation; memories as sources; cursors and measurements on A–D;
   persistence of the traces (done: docs/25).
3. The panel feel of the zoom knobs (steps, directions, an acceleration for long moves).
