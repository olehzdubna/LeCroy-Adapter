# 23 — Demodulation: the constellation of a modulated carrier

The LC584 captures a digitally modulated carrier on one input. The AI-64 screen then finds its carrier and symbol
timing and shows the symbols on the I/Q plane, as a vector signal analyser does. The modulations are BPSK, QPSK,
8PSK and 16-QAM with root-raised-cosine pulses. This is our own addition: the LC series never had it.

| Part | Where |
|---|---|
| The demodulator (portable C, MIT) | `sw/math/demod.c`, `demod.h` |
| Host tests (synthetic records) | `sw/host/test_demod.c` |
| Full-rate records on the wave port | `sw/ui/wave_proto.h` (`WAVE_POINTS_LONG`), `wave_frame_lc584` in `sw/app/adaptertest/lc584_wave.c` |
| Screen, menus | `sw/scopegui/demod.cpp` (`demod*`), `lcscreen.cpp` (`drawIqGrid`, `drawDemod`) |
| A modulated carrier in the simulator | `sw/ui/wave_sim.c` (`wave_sim_mod`), channel 3 |

## 1. The record

The screen asks for records of the source channel alone, at the full rate (decimation 1), FORCE (no trigger), up
to 65535 points (`WAVE_POINTS_LONG`, one channel a request). The setup picks the sample rate and record length:

- **Sample rate** (`dm_period`): the slowest of the 1-2-5 periods that keeps the signal and the carrier's image
  clear: at least 2.5 × (carrier + half the signal's bandwidth), at least 2 × carrier + 2.5 × the bandwidth (the
  image the mixing makes, folded), and at least 8 samples a symbol. The bandwidth is (1 + roll-off) × symbol rate.
  On the LC584 the fastest is 2 GS/s, so the carrier plus half the bandwidth stays below 800 MHz (the input's own
  bandwidth is 1 GHz). The LC584's front end has no anti-alias filter at the lower rates: whatever lies above half
  the sample rate folds in.
- **Record** (`dm_record`): about 2000 symbols plus the filters' ends, at most 65535 points. At 50 samples a
  symbol (10 MHz carrier, 1 MBd: 50 MS/s) that is 65535 points and about 1280 symbols.

The screen sends the time base as `tb584 <ns> <points>` and takes only frames of that period and length; one from
before a change is dropped.

## 2. The demodulator (`dm_run`)

One record at a time, no history between records:

1. **Carrier, coarse** ("find carrier" on): the centroid of the signal's hump in the record's spectrum (Hann
   window, the noise floor taken off as the median over ln 2), starting at the set carrier with a window of half
   the bandwidth plus a symbol rate, then narrower, eight times round. The set carrier needs to be within about a
   symbol rate.
2. **Down to complex baseband**: mixed with the carrier, a windowed-sinc low pass (Blackman) that keeps the signal
   (half the bandwidth plus a quarter symbol rate) and stops before what folds in on the decimation and before the
   carrier's image, decimated to 8–16 samples a symbol.
3. **Matched filter and the frequency error**: a root-raised-cosine filter of ±16 symbols, then the spectral line
   of the M-th power (M = 2 BPSK, 4 QPSK and 16-QAM, 8 8PSK), searched within half a symbol rate of zero (the
   M-th power also has lines one symbol rate either side) in an FFT padded to four times the length, refined by
   a golden-section search of the DTFT. The baseband turned back by it and filtered again.
4. **Symbol timing**: the spectral line of |y|² at the symbol rate (Oerder & Meyr). The symbol rate is always
   searched within ±2 % of the set one (the same padded FFT, then the DTFT), and the matched filter rebuilt for
   the rate found. The symbols are
   interpolated (cubic) at the instants found.
5. **Carrier phase**: the M-th power of the symbols in a sliding window of ±32 symbols (Viterbi & Viterbi),
   unwrapped. Then the whole phase is found twice more from the decisions, in the same window, from the symbols as
   interpolated. That second form matters for 16-QAM: there the M-th power's estimate jitters from symbol to
   symbol, and a correction on top of it would leave that jitter in.
6. **Gain and errors**: the gain and the last rotation by least squares against the decisions, three times. The
   M-fold ambiguity of the phase stays (a QPSK constellation turned by 90° looks the same).

Results: the symbols (rms of the ideal points 1), the carrier and symbol rate found, EVM rms and peak (% of the
ideal points' rms), MER, the rms magnitude and phase errors, and the origin offset (the errors' mean, dB against
the rms). At most 8192 symbols, from the middle of the record.

## 3. Tests (`sw/host/test_demod.c`)

The records are made in the test: random symbols (a 64-bit hash of the symbol's number) on a root-raised-cosine
pulse of ±32 symbols, on a carrier, with offsets in frequency, timing and phase, noise and 8-bit quantisation.
Results on this PC (2026-12-20):

| Case | Result |
|---|---|
| QPSK, 10 MHz + 400 Hz, 1 MBd, roll-off 0.35, 50 MS/s, timing 0.37 symbol, phase 1.1 rad | 1277 symbols, EVM 0.075 %, carrier to 1 Hz |
| Carrier set 300 kHz off, "find carrier" | found, the same EVM |
| Symbol rate 0.4 % off | 1003998 Bd found (1004000), EVM 0.12 % |
| Noise 15 dB over 25 MHz (Es/N0 28.98 dB) | MER 28.99 dB |
| 8 bits, about one division rms | EVM 0.20 % |
| BPSK, QPSK, 8PSK, 16-QAM on 70 MHz at 5 MBd, roll-off 0.25, 200 MS/s | EVM 0.29, 0.29, 0.20, 0.16 % |

The floor without noise is set by the ends of the filters (±16 symbols here against ±32 in the test's
transmitter): ±6 gave 0.7 % at roll-off 0.25. One 65535-point record takes 10–13 ms on this PC (x86, one core;
30–35 ms before the FFT searches, the phasor mixer and the split filter sums of 2026-12-20, same results).

## 4. On the screen

MATH SETUP, DEMODULATION (MENU 5) opens the menus:

| Menu | |
|---|---|
| demodulate | Off / On |
| source | Channel 1–4 (press: the next) |
| modulation | BPSK, QPSK, 8PSK, 16-QAM (press: the next) |
| roll-off | 0.20, 0.22, 0.25, 0.30, 0.35, 0.40, 0.50 |
| find carrier | Off / On |
| carrier (menu knob 1) | the knob changes it by the step shown; a press makes the step ten times smaller, from the value's decade down four decades, then round again |
| symbol rate (menu knob 2) | the same |

With demodulation on, the grid's middle 8 × 8 divisions are the I/Q plane, scaled so that the ideal points have an
rms of 1. It has lines every 0.5, ticks every 0.1 on the axes, and the ideal points as circles. The symbols of the
last eight records are in the source's colour, the older ones fainter. They are plotted into an image at the
screen's own pixels: Qt's OpenGL painter strokes each point as a path of its own, which took 150 ms for 10 000 on a
PC; the image takes 3 ms. The left column shows:
- the readouts: EVM and its peak, MER, the phase and magnitude errors, the origin offset;
- what was found: the carrier and symbol rate, the symbols in the record, the level;
- the sample rate and dm_run's time, and "overrange" if samples hit the ADC's ends.

The trigger status reads DEMOD; STOP holds the last records; TIME/DIV does nothing (the setup sets the sample rate).
Use the source's V/div to fill the ADC: a few divisions peak to peak, no overrange.

In the simulator (`scopegui --sim`), channel 3 is a modulated carrier that follows the setup, with the carrier
0.04 % above the set one. `--events "MATH SETUP;MENU 5;MENU 1"` turns demodulation on.

## 5. On the instrument (2026-12-20, firmware 1220-2025, scopegui r0.17)

`tools/longrec584.py`: the CAL output, a 1 MHz square wave of 1 V, on BNC 1 at 200 mV/div, records of one channel
at decimation 1 with FORCE, five requests each over the AI-64's USB link:

| Sample period × points | Request | The square wave from its rising edges | Levels |
|---|---|---|---|
| 20 ns × 65535 | 86–93 ms | 1.000000 MHz | +78.9 / −81.5 counts |
| 20 ns × 16384 | 25–31 ms | 1.000000 MHz | +78.6 / −81.2 |
| 100 ns × 65535 (through the MTB411) | 88–96 ms | 1.000000 MHz | +79.5 / −81.7 |
| 2 ns × 65535 | 85–91 ms | 1.000000 MHz | +78.9 / −81.1 |
| 1 ns × 65535 | 82–90 ms | 1.000006 MHz | +78.9 / −81.2 |
| 0.5 ns × 65535 (2 GS/s) | 82–88 ms | 0.999991 MHz | +78.9 / −81.4 |

About 0.77 million samples a second whatever the rate: the bus reads and the link, not the acquisition. The
deviations at 1 and 0.5 ns are the edge count's resolution (33 and 66 periods in the record). A normal frame of
four channels still works after them.

On the AI-64 (the simulator's channel 3, BPSK on 10 MHz at 1 MBd, 50 MS/s): dm_run takes 59 ms for 65535 samples
(30 ms on the PC), the screen 24 ms at 1920 × 1080. With the 85–90 ms request that is 6–7 constellations a second;
the DSPs are not needed for that.

Since then (firmware 1220-2104, scopegui r0.18): dm_run on the AI-64's A72 takes 29–35 ms for the seven records
of the host bench (QPSK at 10 MHz, BPSK to 16-QAM at 70 MHz; 59–73 ms before, the same results to 4–5 digits).
The next record is asked for before the last is demodulated and the plot is redrawn only when a record comes in,
so the request's own 85–90 ms (about 11 constellations a second) should be the limit; live: §6. `roll584.py` and `longrec584.py` pass again on this firmware (6003 points in 6.00 s, 0 gaps,
0 blocks lost; 65535 samples in 81–98 ms from 0.5 to 100 ns).

## 6. With a real modulated carrier (2026-12-31, firmware 1231-1130, scopegui r0.72)

A Rigol DG992 (docs/12 §11.51), its output 1 by a plain cable on channel 3, 1 MΩ, ±0.4 V.

**`tools/demod584.py HOST CH GENERATOR [CASE...]`**, half a minute. The generator plays 16380 points at 60 MSa/s over and over: 273 symbols of a
fixed random series at 1 MBd, or 1365 at 5 MBd, made as a spectrum so that the wave has no seam. What the generator takes off by holding its
points is made up for, and its time from point to point is chosen so that it gives nothing at the frequency that would fold onto the carrier at
50 MS/s. The records are taken as the screen takes them; `dm_run()` on the PC demodulates them, and its symbols are compared with those sent. Three
records a case at 200 mV/div:

| Case | Wrong symbols | EVM | MER | Phase error |
|---|---|---|---|---|
| BPSK, 10 MHz, 1 MBd, roll-off 0.35 | 0 of 3831 | 0.77 % | 42.3 dB | 0.31° |
| QPSK, the same | 0 of 3831 | 1.00 % | 40.0 dB | 0.38° |
| 8PSK, the same | 0 of 3832 | 0.99 % | 40.1 dB | 0.40° |
| 16-QAM, the same | 0 of 3831 | 1.16 % | 38.7 dB | 0.60° |
| QPSK, 15 MHz, 5 MBd, roll-off 0.25 | 0 of 6005 | 1.65 % | 35.7 dB | 0.67° |
| 16-QAM, the same | 0 of 6006 | 2.12 % | 33.5 dB | 1.18° |
| QPSK at 10 MHz, the decoder set to 10.3 MHz and 1.01 MBd | 0 of 3831 | 1.01 % | 39.9 dB | 0.45° |
| QPSK at 10 MHz, ±20 mV, 0.2 divisions | 0 of 3832 | 13.6 % | 17.3 dB | 5.6° |

- A simulation of generator and scope with 8 bits and noise of 0.8 counts gives the same EVM within 0.2 % (the smallest signal 11.9 %): it is the
  scope's resolution and noise, not the decoder.
- The carrier is found 0.7 to 1.0 ppm high, the symbol rate within 2 ppm: the two instruments' clocks.

**On the screen**, find carrier on, channel 3 at its default of 500 mV/div, so 1.6 divisions high: BPSK 1.81 %, QPSK 1.84 %, 8PSK 1.82 %, 16-QAM
2.32 %, 16-QAM with 5 MBd 5.07 % (2.12 % at 200 mV/div above). The more of the screen's height the signal fills, the better.

| | |
|---|---|
| ![BPSK, 10 MHz, 1 MBd](img/lc584_demod_bpsk_1mbd.png) | ![QPSK, 10 MHz, 1 MBd](img/lc584_demod_qpsk_1mbd.png) |
| ![8PSK, 10 MHz, 1 MBd](img/lc584_demod_8psk_1mbd.png) | ![16-QAM, 10 MHz, 1 MBd](img/lc584_demod_16qam_1mbd.png) |
| ![16-QAM, 15 MHz, 5 MBd](img/lc584_demod_16qam_5mbd.png) | |

**Rate:** 12 constellations a second with 65535 points (dm_run 29 to 31 ms), 13 with the 20 360 points of 5 MBd: there dm_run takes 46 ms, for more
symbols at less decimation, and the drawing up to 27 ms.

**By hand: `tools/dgmod/`**, scripts that run on the generator's own computer (Python 3 and numpy; `dg900.py` in the folder above). Each says what to
set on the scope, switches the output on and, at Ctrl-C, after `--time` seconds or when its terminal closes, off again. `-h` lists the options:
carrier, symbol rate, roll-off, level (±0.4 V unless told otherwise), output; `--show` only says what it would play.
While it plays, the generator's front panel and USB are free.

| Script | Plays |
|---|---|
| `bpsk.py`, `qpsk.py`, `8psk.py`, `16qam.py` | the four modulations of the menu, 10 MHz and 1 MBd unless told otherwise (`--carrier 15M --symbols 5M --rolloff 0.25`) |
| `errors.py` | one of them (`--mod`) with errors of a known size: noise (`--mer`), carrier leak (`--leak`), I higher than Q (`--gain`), I and Q not at 90° (`--skew`). It says which EVM, MER, phase error and origin offset the scope should show |
| `keying.py ask\|fsk\|psk` | the generator's own keying of a sine between two states, without data or pulse shaping: for the normal screen and the FFT, not for DEMODULATION |

`modwave.py` makes the waves, also those of `demod584.py`. It picks the points, their rate and the time from point to point so that what the
generator also makes, around the multiples of its point rate, stays off the signal at the sample rate the scope takes. Simulated (generator, 8 bits,
noise of 0.8 counts) and demodulated with `dm_run()`: twelve settings from 100 kHz at 20 kBd to 21 MHz at 4 MBd in all four modulations without a
wrong symbol, EVM 0.5 to 2.5 %; `errors.py`'s values come out within 0.5 % of EVM and 0.3 dB. Played by the
generator so far: `qpsk.py` as it is, for a minute, 1.8 to 1.9 % on the screen (2026-12-31), as in the table above. The generator answers 8 ns when
asked for the time from point to point, whatever was set (9.5 ns here); 2.0 % instead of 0.7 % would come of that in the simulation, at 3 MHz and
1 MBd 10 % instead of 2.3 %. Which of the two it does is open.

## 7. Open

- Carriers above 15 MHz, symbol rates above 5 MBd, signals with noise or multipath, one that is not made of a repeated wave.
- More modulations (OQPSK, π/4-DQPSK, 32/64-QAM, GMSK), an eye diagram, a symbol table, and the spectrum with the
  occupied bandwidth.
- If longer records or faster updates are wanted, the filtering could move to the AI-64's C7x/C66x DSPs.
