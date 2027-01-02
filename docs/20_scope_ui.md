# 20 — Scope screen, front-panel mock-up and the wave port

The screen and the panel controls are written once, in portable C (`sw/ui/`), and run in two hosts:

- **now:** the Qt6 desktop app `sw/scopepanel`, a mock-up of the 93xx front panel, live against the adapter or on
  the built-in simulator;
- **later:** the adapter firmware itself, drawing into the BBB's RGB565 HDMI framebuffer (`board/display.h`, tested
  by `app/hdmitest`) with the real front panel (`sw/panel/fp.c`) feeding the same events.

```
 front panel ──key/knob names──▶  ui core (sw/ui/ui.c)  ──ui_render──▶ RGB565 framebuffer ──▶ Qt window / HDMI
                                   │  ▲
              settings (ui_host) ◀─┘  └── wave frames (wave_proto.h) ◀── adapter port 5001 / wave_sim
```

## 1. Pieces

| File | What |
|---|---|
| `sw/ui/wave_proto.h` | the frame format, shared by the firmware, the app and `tools/wavecat.py` |
| `sw/net/waveport.c` | the adapter's port 5001 (`net_tcp_server()` in `net/net.c`, shared with the script port) |
| `sw/app/adaptertest/init.c` `wave_frame()` | builds one frame: arm, wait, TDC position, decimated read; `wave_frame_lc584()` in `lc584_wave.c` for the LC584 |
| `sw/model/m93xx_acq.c` `m93xx_acq_read_decim()` | every n-th sample of the record (`bus_read16_stride()`) |
| `sw/ui/ui.[ch]` | settings, key/knob handling, menus, the screen |
| `sw/ui/autoset.c` | AUTO SETUP (§7) |
| `sw/ui/ui_draw.[ch]`, `font_8x16.c`, `font_6x12.c` | RGB565 drawing, 4-bit antialiased DejaVu Sans Mono (`tools/font/mkfont.py`) |
| `sw/ui/wave_sim.[ch]` | simulated scope with the frame function's contract |
| `sw/scopepanel/` | the Qt6 app (screen, soft keys, panel, link) |
| `tools/wavecat.py` | command-line client: headers, statistics, frame rate |

## 2. Wave port (TCP 5001)

The client sends a 16-byte request for every frame and gets one frame back, so frames never queue up. All fields
are little-endian and naturally aligned; the structs have no padding (checked with `_Static_assert`).

**Request, `struct wave_req` (16 bytes):**

| Off | Field | Meaning |
|---|---|---|
| 0 | `magic` u32 | `"LCWR"` 0x5257434C |
| 4 | `version` u16 | 1 |
| 6 | `flags` u16 | bit 0 AUTO: untriggered frame after the timeout; bit 1 FORCE: untriggered at once; bit 2 ROLL (below); bit 3 SEQ (`wave_proto.h`); bit 4 PEAK, 5 HIST, 6 CROSS, 7 BURST (below) |
| 8 | `timeout_ms` u16 | trigger wait, 1..60000 |
| 10 | `points` u16 | per channel, 16..4096 (up to 65535 when `ch_mask` has one channel: full-rate records, docs/23), ≤ the record; 0 = 1024 |
| 12 | `ch_mask` u8 | bit 0 = ch1 |
| 13 | `trig_pct` u8 | trigger position in the record, % from the start; 0 = 50 |
| 14 | `roll_pos` u16 | ROLL: the low 16 bits of the next point wanted (`roll_first` + `points` of the last reply); BURST: how many sweeps more, and the milliseconds for them × 256 |

**Frame: `struct wave_hdr` (128 bytes), then for each channel in `ch_mask` (ch1 first) `points` int8 samples.**

| Off | Field | Meaning |
|---|---|---|
| 0 | `magic` u32 | `"LCWF"` 0x4657434C |
| 4 | `version`, `hdr_bytes` u16 | 1, 128 |
| 8 | `seq` u32 | frame number per connection |
| 12 | `status` u16 | 1 TRIGGERED, 2 AUTO (untriggered), 4 TIMEOUT (no data), 8 ERROR (no data), 16 RETRY (no data: another acquisition, or a new record or time base, came in between; ask again), 32 ROLL (new points), 64 ROLL_START (started again), 128 SEQ, 256 RIS, 512 PEAK (pairs of extremes after the points), 0x400 HIST, 0x800 CROSS, 0x1000 EDGES, 0x2000 BURST (below) |
| 14 | `points` u16 | per channel |
| 16 | `ch_mask`, `bits`, `trig_src`, `trig_slope` u8 | channels sent, 8, 0 none / 1..4 / 5 EXT / 6 the mains, 0 rising / 1 falling |
| 20 | `decim` u32 | record samples per point |
| 24 | `rec_points` u32 | record length |
| 28 | `roll_first` u32 | ROLL: the number of the first point (the adapter counts the points of a roll); BURST: the sweeps at the frame's end |
| 32 | `sample_ns` f64 | record sample period |
| 40 | `trig_pos` f32 | trigger in points from the first point, fractional (the TDC, docs/19 §2.26) |
| 44 | `trig_level_div` f32 | the level in divisions on the source's trace, NaN if unknown |
| 48 | `time_us` u64 | adapter uptime at the end |

**Roll (LC584, docs/12 §11.21–11.22).** A request with ROLL keeps the acquisition running on the adapter: a task
takes the MAM424 blocks every 1 ms tick and keeps every `decim`-th sample (`decim` = record / `points`, as for a
frame). The reply carries the points after `roll_pos` (at most `points`, the newest when more came in; maybe 0),
the first numbered `roll_first`, and waits up to `timeout_ms` (200 at most) for one. The first request, a new time
base or a new `points` starts again (ROLL_START). A frame request, `lc584 init` or 1.5 s without a roll request
stop it. From 50 µs a sample (a block every 3.2 ms); `roll584` without arguments shows the points, blocks and
blocks lost (a V/div change that switches relays holds the bus about 12 ms).
| 64 | `ch[4]` 16 bytes each | `volts_per_div` f32, `offset_div` f32 (the ground level), `counts_per_div` f32 (25 on the 93xx, 32 on the LC584), `coupling` u8 (DC1M, AC1M, GND, DC50), `bwl` u8 (full, 200 MHz, 25 MHz), `range` u8 (model index), `flags` u8 (1 = set by `vert`; 2 = overload at 50 Ω, the input is grounded until its next `vert`; 4 = bits 7:4 are the probe's code, `WAVE_PR_*`; for `WAVE_PR_BUS` the command `probe584` says which, and `coupling` and `offset_div` are the FET probe's). `volts_per_div` is that at the BNC: the screen multiplies by the probe's attenuation |

A sample `c` is at `c / counts_per_div` divisions from the screen centre: the offset is analog, so it is already in
the samples.

**Peak detect (LC584, docs/12 §11.33).** With PEAK in the request, a frame whose points are several record samples apart
also carries the lowest and the highest of all samples. After the points of all channels come, ch1 first again, `seg`
pairs for each channel (int8 minimum, maximum), each over `seg_done` points' samples; `wave_frame_size()` is the size of
the whole. 1000 to 2000 pairs a frame (`wave_peak_group()`), each over four samples or more. The points are the same as
without it. A roll, a sequence, RIS, a frame that has every sample, the software trigger and the 93xx answer without.

**Histogram (LC584, docs/12 §11.34).** A request of version 2 has 8 more bytes: `hist_from` u16, `hist_to` u16,
`cross_mask` u8, `edge_mask` u8, 2 zero bytes.
With HIST (0x20) the frame carries how often each code came up in all samples from point `hist_from` to point
`hist_to` − 1. After the points, and the pairs if there are any, come the two numbers again, then 256 u32 for each
channel, code −128 first; the status has 0x400. Where PEAK gets an answer without pairs, HIST gets one without counts. The
adapter's headers say version 2. The screen sends version 1 until it has seen one, so an older firmware goes on working.

**Level crossings (LC584, docs/12 §11.35).** With CROSS (0x40) beside HIST the adapter takes base and top from the histogram
of each channel in `cross_mask` (`wp_levels()`, `sw/math/wmeas.c`) and searches the same samples for the crossings of the
middle between them, with a hysteresis of 20 % of the amplitude. After the histograms comes a `struct wave_cross` for each
channel of the frame: the number of crossings, the level and the hysteresis in counts (f32), and 201 u32, the places in 1/128
record samples from the first point, bit 31 set for a crossing upwards. The number is 0xFFFFFFFF where there is no search: a channel
not asked for, a flat signal, or a search that failed; the status has 0x800. An older firmware sends the histogram alone,
and the times are then those of the points.

**Edge times.** The channels in `edge_mask` are searched for crossings too, and the adapter looks at the samples beside each of
them (`wp_edges_find()`, `sw/math/wmeas.c`; docs/24 §3). After the crossings comes a `struct wave_edges` for each channel: the mean
times in record samples (four f32: rising 10 to 90 %, falling 90 to 10 %, rising 20 to 80 %, falling 80 to 20 %), of how many
edges (four u16; the first 0xFFFF: not looked for), and a u16 whose bit k says that an edge of kind k had fewer than two
samples between its levels, so that its time is a limit; the status has 0x1000.

**Burst (LC584, docs/12 §11.37).** With BURST (0x80) one answer brings many sweeps, for the persistence display (docs/25 §2).
After the first trigger the adapter takes more by the Sequence hardware, as many as were asked for (1 to 255) at most, for as
long as they and reading them fit into the time given (1 to 255 ms) and into the frame (65,663 bytes). The frame is that of the
last sweep, with all else that was asked for. At its very end come the `roll_first` sweeps before it, oldest first, each its
`trig_pos` (f32) and then the points of all channels, ch1 first; the status has 0x2000. `wave_sweep()` makes a frame of each. A
roll, a sequence, RIS, a frame without a trigger and one with pairs of extremes come alone. An older firmware sends the one
sweep, and the 93xx do too.

**Firmware (`wave_frame()`):**
- 937x and 9304; the LC584 has its own function (below); otherwise the frame is ERROR.
- It arms with `post` = (100 − `trig_pct`) % of the record.
- It waits for the pre-trigger fill, then for the trigger, with `acq_start()` / `wait_for()`, the same as `acq` and
  `acqt`. Those waits let go of the adapter lock every millisecond, so shell commands, the overload watch and the
  other acquisition users still run.
- After a trigger it reads RT / DRT / IT (`m937x_acq_info()`). Without one it forces and stops (AUTO), or reports
  TIMEOUT.
- It reads every `decim`-th sample: `decim` = record / `points`.
- A shell acquisition, or a new record or time base (`acq_gen`), during the waits gives RETRY. The same counter
  voids the last `acqt` record for `recdump`.

**Measured (2026-11-19, 9374, CAL 1 MHz on ch2):**

| set-up | frames/s |
|---|---|
| 1024 points × 4 channels at 4 ns | ≈ 300 |
| 1040 points, 4 channels, 5 ns (app) | ≈ 250 |
| 288 points at 4 ns (app) | ≈ 890 |

The frame's trigger position against the ch2 crossing in its own data:

| set-up | mean | max |
|---|---|---|
| record 1024, trigger at 10 / 50 / 90 % | −0.05 … 0 points | 0.34 |
| 64 K record → 1024 and 4096 points (decimation 64 / 16) | +0.19 / +0.09 points | 0.36 |

Force and auto give AUTO frames, normal mode without a trigger gives TIMEOUT. `tools/wavecat.py [host] -n 20
--auto` prints the headers and the rate.

**Firmware on the LC584 (`wave_frame_lc584()`, 2026-12-20; run on the instrument in 1220-1415 and 1220-1424,
docs/12 §11.18):**
- **Hardware trigger, the default** (docs/12 §11.23): one record a frame with the trigger at `trig_pct`, its position
  from the time base's counters. Without a trigger by `timeout_ms` the record is stopped: an AUTO frame or TIMEOUT.
- **Software trigger** (`trig584 hw off`, or when the hardware set-up fails): the rest of this list. Each try is a forced
  acquisition (`lc584_acq()`, stopped 1 ms after the ring has filled) of the record plus as many samples again (at
  least 1024, at most the 100,000 of `LC584_ACQ_MAX`).
- `lc584_edge()` looks for the first edge through the level on the source's samples at the frame's point
  spacing (`decim`): a pulse narrower than one screen point can slip through, as on a scope without peak detect.
  The edge has to lie
  `trig_pct` of the record from the start and the rest of the record from the end, so the frame fits. A rising
  edge counts only after the trace has been 4 counts (1/8 division) below the level, a falling one 4 counts above.
  The crossing is interpolated between the two samples around it, so `trig_pos` is fractional and the trace stays
  still on the screen.
- Between tries the adapter lock goes for a millisecond. The wait from arm to stop ends a pseudo-random 0 to 1 ms
  past a clock tick (`l584_delay()`): a record that ends on the tick would put the edge of a signal in step with
  the ticks (the CAL BNC's 1 kHz) on the same place every time (docs/12 §11.18). Without an edge by `timeout_ms`: an AUTO frame (the end
  of the last acquisition) with `WAVE_REQ_AUTO`, else TIMEOUT. FORCE takes the first acquisition.
- The source's acquisition is read every `decim`-th sample for the search, the other channels only the `points`
  of the frame. A strided read takes one bus cycle (about 0.97 µs) per point instead of one per sample
  (`lc584_rec_read()`, stride). It leans on the buffer's read latch returning the word of the previous address for
  any address, as it does for the next one; `lc584 rec <ch> <first> <points> <decim>` compares the two ways, and
  they agreed on the instrument at every decimation tried (docs/12 §11.18). On by default; `tb584 stride off`
  reads by blocks.
- Forced frames, four channels, 2026-12-20: 247 frames/s at 5 ns/div (96 points at 2 GS/s), 112 at 200 ns and
  1 µs/div, 83 at 10 µs/div, 40 at 50 and 100 µs/div. What is left at the slow time bases is the transfer of the
  whole acquisition (the record and the search margin) into the buffer memory, 0.158 µs per sample.
- Shell commands (the app sends them on the command port, which serves two clients at once, so a script can run
  beside the screen; the commands still run one after another):

  | Command | What |
  |---|---|
  | `tb584 <sample ns> <points>` | the hardware's sample period: the longest of the LC584's periods that divides the one asked for (`lc584_rate_best()`) and is no longer than 10 ns, or than a record of 10,000 samples allows if that is longer. The periods: the MCG426's own dividers (2 GS/s down to 25 MS/s) and, from 50 ns on, the MTB411's divider behind the MCG426's ÷100 (docs/12 §11.19). At 100 points a division 100 MS/s up to 10 µs/div, then 50 MS/s at 20 µs/div, 20 MS/s at 50 µs/div, 1 MS/s at 1 ms/div, as on an LC584 set to a 10 k record. The record is `points` samples of the period asked for, so every decim-th sample of the hardware's. At most 1 ms a point (100 ms/div). |
  | `tb584 <sample ns> <samples> exact [<post> [<inputs>]]` | that sample period itself (an error if the LC584 does not have it), a record of that many samples, up to 2,095,808 with 256K MAM424s, starting `post` samples after the trigger (hardware trigger only). `inputs`: 1234 (when left out), or the two or the one to acquire, such as 23 or 2: down to 0.25 ns and twice the record, or 0.125 ns and four times the record |
  | `level584 …` | the trigger level's scale, centre and hysteresis by channel (docs/12 §11.30, §11.36); `cal save` keeps them |
  | `late584 …` | the trigger mark's place by input and channel use (docs/12 §11.44); `cal save` keeps them |
  | `ilv584 …` | the trims and delays of the ADCs where several take one input, by interleave set (`struct lc584_ilv`); `cal save` keeps them; from `tools/ilvcal584.py` |
  | `vert <1..4\|all> <V/div> [dc\|ac\|gnd\|dc50] [offset div] [full\|200m\|25m]` | the front end from the gain calibration's table (`lc584_vert_set()`) for 1-2-5 values from 2 mV to 5 V: attenuator /1 below 100 mV, /10 below 1 V, else /100; gain stage ×5 at 2 mV, ×2 at 5 mV; the gain DAC's code; the offset DAC's code for 0 V plus the offset in divisions. 32 counts per division. Any other value from 2 mV to 10 V (`0.62`, `620m`, `10`) through VAR (`lc584_vert_var()`, docs/12 §11.20): the path of the 1-2-5 setting at or below it and the gain code from the VAR data (`vvar584`). `dc50` takes up to 1 V/div, /10 from 100 mV on, `gnd` keeps the BNC on 1 MΩ; both need the data of `lz584` (docs/12 §11.41). An overload at 50 Ω grounds the input. |
  | `trig584 <1..4> <pos\|neg> <level div> [dc\|ac\|lfrej\|hfrej\|hf]` | the trigger's source, slope, level and coupling (DC if none is given; docs/12 §11.47); `hw on\|off` selects hardware or software |
  | `trig584 ext\|ext5 …`, `trig584 line …`, `trig584 ext50 on\|off` | the external input, with levels in volts, the mains, and 50 Ω at EXT (docs/12 §11.50) |
  | `vcal584 <1..4> <range> <gain> <zero> <codes per div>` | one entry of the V/div table; `tools/lc584_proto/gaincal/vcal584.py HOST` sends all 44 from `cal_frame0..3.json`, and the ADC trims each input was calibrated with (`lc584 trim`), then `cal save` (`/sd/cal584.bin`, loaded by `lc584 init`, which also sets those trims again; a file from before the trims still loads, with the trims at mid-scale). The calibration has no zero code for 2 mV (and 5 mV on input 4); those entries take it from the next range up on the same attenuator, with the slope scaled by the V/div. |

## 3. Screen core (`sw/ui/ui.c`)

- **Screen.** Any size; the app uses 1024 × 768, and the HDMI modes are in `board/display.c`.
  - Status line: state (TRIG'D / AUTO / WAITING / STOPPED / NO DATA / ERROR), time/div, sample rate, points,
    frames/s.
  - A 10 × 8 division grid.
  - Ground markers on the left, the trigger level on the right, the trigger time on top. The level stays at its place on the screen; its volts are the
    source's there, offset included. With the trigger coupled AC, LF REJ or HF the comparator has neither the signal's mean nor
    the offset: the volts are from the mean, and the level's mark that far from the source's ground.
  - The menu column (title, up to 7 soft-key boxes).
  - Channel, trigger and notice lines.
- **Traces.** Colours: ch1 yellow, ch2 pink, ch3 cyan, ch4 green. Each point is drawn at
  `x = trig_pct · width + (i − trig_pos) · decim · sample / (time/div)`, so the trigger stays at its sub-sample
  position from frame to frame.
- **Time base.** Time/div runs 20 ns … 10 s, 1-2-5. On the LC584's screen (`tdiv_min` 0) it starts at 1 ns: at 2 GS/s
  that is 200, 100, 40 and 20 samples on the screen at 10, 5, 2 and 1 ns, and `LcScreen::drawTraces()` draws sin(x)/x
  between them (`wm_interp()`, sw/math); as dots only the samples. Faster ones go with the sample rate
  (`ui_tdiv_low()`): 500 ps with two inputs at 4 GS/s (20 samples on the screen), 200 ps with one at 8 GS/s (16; the
  manual's fastest single shot is 500 ps) and 100 ps in RIS (50 points of 20 ps; the manual's is 200 ps). When Channel
  Use, a channel switched on or Sampling takes that rate away, the time/div goes back to what is left. The math traces
  are not interpolated. The sample period is max(4 ns, time/div / 100), and the record is 10 divisions plus 64 points
  (the trigger lands on a 16-sample block, about 9 samples + 20 ns late), rounded to 16. All 27 steps checked against
  `tb9374` and `rec`: the actual periods are exact.
- **Record up to and DELAY on the LC584** (`rec_max`, `delay_ok`; the LeCroy operator's manual, chapters 6 and 7).
  - "Record up to" is 500 samples to 1 M per channel, 1-2.5-5, and 2 M; 10 k at the start. The rate is the fastest whose 10
    divisions fit that many samples, at most 2 GS/s: 1 GS/s for 100 k at 10 µs/div, 20 MS/s for 1 M at 5 ms/div. The
    periods are the original's (docs/04 §3.1) without 4 ns, whose divider has not been tried.
  - The record has 2 % and a few points more than the 10 divisions, for the edges. A frame still carries about 1000
    points of it, every decim-th sample.
  - In roll the record is at most 10 k, whatever is chosen: the roll task cannot take faster blocks.
  - DELAY goes from 100 % pre-trigger to 0 in 1 % steps, then into post-trigger delay up to 10,000 divisions: 0.1
    division a click up to 10, then 1, 10 and 100 (the original: 0.1 throughout). ZERO DELAY puts the trigger at the
    left edge. The delay is kept in divisions when time/div changes.
  - Measured on the LC584 (2026-12-24, `tools/record584.py`: a 10 kHz square wave on ch1, 100 MS/s, every edge against
    an even grid):
    - 24 triggered records of 100 k to 2.04 M, and 24 of 1.5 M and 2 M stopped without a trigger all round the
      memory: no edge missing or out of place.
    - Delays from 12 µs to 4 s after the trigger: right to about 1 ppm of the delay, the same at all of them, which is
      the difference of the CAL and the sample clock (35 ppm since the clock breakout, docs/12 §11.38).
    - A frame of four channels and 1024 points takes 7 ms at 10 k, 22 ms at 100 k, 0.18 s at 1 M and 0.35 s at 2 M,
      besides the time the signal needs.
  - **Channel Use** (`comb_ok`): 4; 2 = channels 2 and 3; 1 = channel 2; Automatic = by the channels shown or needed by
    the math: one gets all four digitizers, two get two each, more go with all four inputs. Up to 4 GS/s and 4 M on two
    inputs, 8 GS/s and 8 M on one. An input that is left out can still be the trigger source; the acquisition summary
    says "trig only" for it, and the frame leaves it out (`ch_mask`). Roll always acquires four inputs. The driver's side
    is `lc584_use()` (`sw/model/model.h`). Works on the scope since 2026-12-24
    (docs/12 §11.24): routing, trigger, records to 8 M; the ADCs matched with `tools/ilvcal584.py`.
  - **Sequence** (`seq_ok`, docs/12 §11.25, `tools/seq584.py`): On, with the knob for the number of
    segments, 2 to 4096 with four inputs, 4680 with two, 5460 with one (the LC584AL's manual: 6000). "Record up to"
    becomes **Max segment**, limited to what the memory leaves for each segment, and Sampling goes. No roll meanwhile.
    The grid shows all segments side by side over the 10 divisions, or one of them (SELECT SEGMENT) with its trigger
    time after the first; the traces A–D work on what the grid shows. SINGLE takes one sequence, NORMAL one after the
    other, AUTO also ends one when no trigger comes for the time under UTILITIES > SPECIAL MODES; STOP shows the
    segments so far. The adapter runs it by `seq584 <segments> <ms>` and WAVE_REQ_SEQ (`sw/ui/wave_proto.h`).
  - **SMART triggers** (`smart_ok`, docs/12 §11.27; the menu itself not yet tried on the panel): TRIGGER SETUP, type Edge, Glitch,
    Interval, Dropout (docs/12 §11.28: "no edge for" a time), Runt (§11.31: "with" Level, its
    upper and lower level, Width, its limits, or Edge, positive or negative runts) or Slew Rate (§11.32: "with" dV, the
    levels, dT, the limits of the time between them, or Slope). Two levels have arrows at the grid each. "at end of" picks positive or negative pulses, "between" the edges; "≤" and "≥" have a knob (three
    digits, coarser when turned fast) and On / Off, "&" is inside and "OR" outside the range. 2 ns (widths 600 ps) to 20 s. The level
    and the mode then have only their own knob and keys.
  - **Hold-off** (`hold_ok`, docs/12 §11.48), for the edge trigger: Off, Time (2 ns to 20 s) or Evts (1 to 99 999 999), the value on the
    lower menu knob, three digits, coarser when turned fast. It also shows under the trigger line, "H'off 1.32 µs", and on the status
    page. AUTO SETUP switches it off. By time the chip counts from the first edge after the trigger.
  - **Slope Window** (`window_ok`, `UI_SLOPE_WINDOW`, docs/12 §11.49), for the edge trigger, not with HF: a trigger when the signal leaves the
    level ± the window size (0.4 divisions or more, `window_div`). The upper menu knob has the size then, its key the smallest one, and
    LEVEL moves the whole window, up to where it would leave 4.8 divisions. Arrows at both ends of it, "DC 72 mV ± 148 mV" in the
    trigger line. A SMART type or HF makes the rising slope of it.
  - **Ext, Ext5, Line** (`ext_ok`, `UI_SRC_EXT` and on, docs/12 §11.50), after the four channels in the list. The levels of Ext and Ext5 are in volts,
    ±1.2 V in steps of 5 mV and ±6 V in steps of 25 mV, without arrows on the grid. MENU 5 is "External" for them, DC 1MΩ or DC 50Ω; the mode has its
    own keys on the panel. An overload at 50 Ω goes back to 1 MΩ with a notice. Line has a slope and a hold-off, nothing else; SMART types leave it out.
  - **Level and slope of each source** (`trig_in[]`, `UI_SRC()`): as the coupling, each channel keeps its own, and its upper level.
  - **RIS** (`ris_ok`, docs/12 §11.26): Sampling, Single Shot or RIS; for a repetitive
    signal from 100 ps/div to 1 µs/div, four inputs. The period is 20, 50, 100 or 250 ps, the finest "Record up to"
    allows for the 10 divisions (`ui_ris_bins()`); with none of them, and on slower time bases, it stays a single shot.
    SINGLE and NORMAL wait until all is there, AUTO shows what there is each second. Sequence switches it off.
  - **Peak Detect** (`peak`, docs/12 §11.33), Off or On, off at the start: the channels are drawn from the lowest and the
    highest sample of each screen column instead of every so-many-th sample. A glitch between two points shows, and a
    signal too fast for the time base is a solid band, not an aliased wave. "Peak Detect" at the foot of the grid says
    that the frame has it; roll, Sequence (its overview of all segments has extremes of its own), RIS and frames with
    every sample on the screen do not. Math, cursors and parameters use the samples as before. The manual has a Peak
    Detect for other models only, where the hardware does it at 2.5 ns; here it is all samples at the record's own rate.
    It takes 17 to 20 ms a frame with four channels. Works on the scope since 2026-12-28.
  - The external clock shows in the menu and answers "not available yet".
- **Controls** (names from `panel/fp_map.c`):

  | Control | Does |
  |---|---|
  | CHANNEL n | selects channel n (VOLTS/DIV, OFFSET act on it), turns it on, opens its menu: trace on/off, coupling DC/AC, BW limit full/200/25 MHz, offset zero |
  | TRACE n | on/off |
  | COUPLING, ZERO | coupling, offset 0 |
  | FIND | centres the active trace on its mean |
  | TRIGGER SETUP | source, slope, coupling (DC, AC, LF REJ, HF REJ, HF), mode, level 0 |
  | TIMEBASE SETUP | sample period, record, trigger position 50 % |
  | AUTO / NORM / SNGL / STOP | trigger modes; SINGLE stops after one triggered frame |
  | MENU 1..7, RETURN | soft keys, close the menu |
  | VOLTS/DIV | 2 mV … 5 V/div (LC584: 10 V/div; clockwise = more sensitive); with VAR on about 2 % a click (1.00, 1.02 … 1.98, 2.00, 2.05 … 4.95, 5.0, 5.1 … 9.9 a decade) |
  | VAR | the active channel's VOLTS/DIV in fine steps from its 1-2-5 value, or back to the nearest 1-2-5 value (LC584 only; the channel menu's V/div box says "V/div VAR", its button does the same) |
  | OFFSET | 0.04 div (1 count) per step, to ±10 div; with an AP020 to ±20 V at its tip, and in volts when V/div changes (docs/12 §11.43) |
  | TIME/DIV | the 1-2-5 steps (clockwise = faster); on the LC584 roll from 100 ms/div (to 10 s/div): the newest point at the right edge, the trace growing from there, "ROLL" in the status; STOP holds it |
  | DELAY | trigger position, 1 % per step |
  | LEVEL | 0.04 div per step |

  The other keys and knobs (zoom, math, cursors, store/recall, utilities, menu knobs) show "not implemented yet".
- **Host interface** (`struct ui_host`):
  - `vert(ch, settings)`, `timebase(sample_ns, rec)`, `trigger(src, slope, cpl, level_div)`, `holdoff(s, events)`;
  - `ui_next_request()` says what to ask the wave port next (nothing while stopped), and `ui_frame()` takes the
    answer.
  - A RETRY frame changes nothing on the screen.
- **Host tests** (`make -C sw/host`): requests, time base, a simulated trigger crossing at `trig_pos`, SINGLE,
  NORM timeout, AUTO, knobs, notices, clipping. The test writes `sw/host/build/ui_test.ppm` to look at.

## 4. Desktop app (`sw/scopepanel`)

```
cmake -S sw/scopepanel -B sw/scopepanel/build && cmake --build sw/scopepanel/build
sw/scopepanel/build/scopepanel                 # simulator until Connect
```

- **Toolbar:** adapter address (remembered), Connect / Disconnect, Init 9374 (`ad init`, `init9374`, then all
  settings).
- **Commands sent to port 5000** when a setting changes. A newer command with the same key replaces a queued one:
  - `vert <ch> <range> dc|ac <offset>`, and `bwl9374 <ch> …` when the limit changes (`vert` keeps it);
  - `tb9374 <period>`, then `rec <points>`;
  - `trig9374 <ch> pos|neg <level × 25>c <coupling>`.

  A failing command shows in the status bar.
- **Pacing.** One frame request and one render every 20 ms, so about 50 frames/s. Frames beyond the display rate
  would never be seen, and every frame holds the bus for its acquisition and read.
- **Layout.** The screen, then MENU 1..7 / RETURN / menu knobs, then the panel groups:
  - set-up keys;
  - ZOOM + MATH;
  - TIMEBASE;
  - TRIGGER;
  - CHANNELS;
  - TRACE ON/OFF.

  The keys are grouped as on the 93xx, not placed to scale. Every name is checked against `fp_map_9304` at
  start-up.
- **Keyboard:** ←/→ TIME/DIV, ↑/↓ VOLTS/DIV, PgUp/PgDn OFFSET, +/− LEVEL, 1..4 CHANNEL, Space STOP/AUTO, Esc RETURN.
- **Simulator:**
  - ch1 a 1 MHz sine;
  - ch2 a 1 MHz 0..0.5 V square like the CAL output;
  - ch3 noise;
  - ch4 a 100 kHz triangle.

  It follows the settings and triggers like the scope (`wave_sim.c`).
- **Scripted runs:**
  `scopepanel --live --events "CHANNEL 2;TIME/DIV:2;VOLTS/DIV:1" --ms 5000 --shot out.png` applies keys and knob
  turns at 1.5 s and saves the window. It also works with `QT_QPA_PLATFORM=offscreen`.
- **Checked live (2026-11-19):** the CAL square on ch2, triggered at the centre:
  - 500 ns/div, 200 MS/s, 250 frames/s;
  - then 100 ns/div, 250 MS/s, 200 mV/div, ≈ 890 frames/s, with the edge on the trigger mark.

  Those rates were measured before the 50 Hz pacing; `tools/wavecat.py` still asks back to back (≈ 290 frames/s).

## 5. On the adapter (`scope`)

The same ui core runs in `adaptertest` on the HDMI output, with the real front panel. First run on the 9314
(Rev G, the "9304" of docs/18) in the printed frame with the iPad 2 panel, 2026-11-25: a 1 kHz square triggered
on CH1, about 87 frames/s at 200 µs/div, knobs, keys and menus working.

```
ad init
init9304                 # or init9374; loads the saved calibration
disp rotate 180          # the panel is mounted upside down
scope start              # 1024x768, panel init, then two tasks
scope status             # frames/s, render and present times
scope menu <y0> <pitch>  # the soft-key boxes against the MENU keys, live
scope stop
```

- **Acquisition task:** `ui_next_request()`, `wave_frame()` (now 937x and 9304), `ui_frame()`.
- **Screen task:** every 40 ms the queued panel messages (`fp_map_9304` names, key presses and knob deltas) go
  to `ui_key()` / `ui_knob()`, then `ui_render()` into a back buffer and `display_present()`, which copies it into
  the framebuffer, turned when `rot180` (the LCDC and the TDA19988 cannot turn it). Render about 4 ms, the turned
  copy about 9 ms.
- **Settings:** the ui_host calls go to the model (`m93xx_vert_set` / `m937x_vert_set` and `m937x_bwl_set`,
  `m93xx_timebase` (10 ns × (FD + 1)) / `m937x_timebase`, `m93xx_record`, `m93xx_trig_edge` / `m937x_trig_edge`
  through the tcal lines); their errors show as notices. `ui.sample_min_ns` is 10 on the 9304, 4 on the 937x.
- **Locks:** the ui state under `scope.lock`, the hardware under `cmd_lock` (taken in that order), so shell
  commands and the wave port still run beside it.
- **Menu boxes:** `ui.menu_y0` / `menu_pitch` place the seven boxes beside the MENU keys: 163 + 71.5 px on the
  9314's frame, measured from a photo (`SCOPE_MENU_Y0`, `SCOPE_MENU_PITCH`). Pitch 0 (the desktop app) spreads
  them evenly.
- The rotation and the scope are not started at boot yet.

## 6. Open

1. **Tuning on the adapter:** knob directions as they feel on the panel (the steps: four counts each, as 9.3.0,
   docs/16 §2.7), the menu box positions,
   start at boot. The turned copy could be faster (32-bit stores).
2. **Roll mode for slow time bases:** in on the LC584 (docs/12 §11.22): free-running, the trigger not used yet
   (NORMAL and SINGLE roll as AUTO). A roll that stops on a trigger (the operator's manual's NORMAL roll) needs
   the hardware trigger.
3. Persistence (VAR: docs/12 §11.20; AUTO SETUP: §7). (On the AI-64 screen: zoom and math docs/22, cursors and parameters
   docs/24, persistence docs/25.)
4. **Faster than 4 ns per sample** on the 9374 (combined channels, docs/19 §3 item 2).
5. **The AI-64 screen (§7):** the iPad 3 panel. (The 9304 item is done: `wave_frame()` serves it since c799940.)
6. **The LC584 on the wave port:** slow time bases through
   the MTB411 divider (MCG FD code 0x7D, docs/chips/lc584/mcg426.md §3.4); a forced or AUTO frame needs no search margin, which would halve the transfer at slow time bases; 1- and 2-channel modes with their longer records and 4 and 8 GS/s; trims for each rate
   (the alternating ADC offsets at 2 GS/s, docs/12 §11.11); the time between the four inputs.

## 7. The screen on the AI-64 (`sw/scopegui`, 2026-12-20)

The display moves to the J721E host (multi-model-target): a Qt6 app on the BeagleBone AI-64, in the layout of the
LC series, driven by the scope's own front panel through the adapter over the USB link. A monitor on the AI-64's
DisplayPort for now; the iPad 3 panel later.

```
 front panel ─68HC05 SPI─▶ BBB adapter ──panel port 5002 (USB link)──▶ AI-64: scopegui ──▶ DP monitor / iPad 3 panel
                                       ◀─ settings 5000, frames 5001 (LC584) ──────────▶
```

- **Panel port (`sw/net/panelport.c`, TCP 5002, firmware):** the panel's messages as text lines, one client at a
  time (protocol in `net/net.h`):
  - `LCPANEL 1 <model> <version>` once the panel answers: the model picks the key map (`lc584`, `937x`, `9304`);
  - `B <code> <1|0>` key pressed / released, `K <knob> <delta>` knob turned (the raw counts; the screens make steps of them, `fp_knob_steps()`), `H` / `A` heartbeat and alive, `U`
    unknown messages, `W <text>` not ready;
  - the client may send `restart`.
  - It polls every 40 ms like `fp watch`: the panel's watchdog counts polls (166 without a heartbeat restart it).
  - It waits for `ad init` (it never starts the bus itself) and leaves the panel to `scope` (the HDMI screen) while
    that runs. A panel that does not answer is tried again every 5 s, since each try holds the adapter lock for
    about 1 s.
  - Debug from the AI-64: `nc 10.58.4.2 5002`.
- **The app (`sw/scopegui`):**
  - The engine is the ui core (§3): settings, time base, frame requests, the knobs and the direct keys. New in
    the core: `ui_changed()`, which sends settings a host changed itself to the ui_host.
  - The menus and the drawing are new, in C++.
  - Frames come from the adapter's wave port while the app is connected to it (`ScopeLink` from
    `sw/scopepanel/link.cpp`, reconnecting every 2 s), else from the simulator (`wave_sim.c`; `--sim` keeps it).
    The links use TCP keepalive (2 s idle, 3 probes 1 s apart), and a frame that does not come within its trigger
    wait plus 3 s drops the link: after a BBB reboot the old connections never get a close, and the app would
    wait for ever. Both link classes (`ScopeLink`, `PanelLink`) cut their sockets' signals in their destructors: a
    socket destroyed while connected emits `disconnected`, and the handlers ran on members already destroyed (the
    panel link restarted its freed retry timer, which glibc reported at exit as "malloc(): unaligned fastbin chunk
    detected"; found 2026-12-20 with an AddressSanitizer build on the PC, connected to the adapter through an SSH
    tunnel to the AI-64).
    The settings go to the command port as `vert`, `tb584`, `trig584` and `calbnc` (§2, LC584; docs/22 §4), the
    simulator gets them too.
    On a new connection the app sends every setting; it sends them again when a frame shows a channel without
    `WAVE_CH_SET` (after `lc584 init`), at most every 3 s. A command that fails shows on the message line. The line
    above the grid names the frame source ("simulated signals" or the adapter's address) and the panel link.
  - `sample_min_ns` is 0.5 ns, the LC584's 2 GS/s on four channels.
- **Layout** (a 640 × 480 canvas, the LC's own screen, scaled to the window and centred), after the LC operator's
  manual's screen description:
  - date and time top left; the message line above the grid; a 10 × 8 grid with ticked centre axes;
  - a framed label for each displayed trace on the left, its number on a tab;
  - the menu group's name top right, and beside MENU 1..7 the menus: a frame with its name set into the top edge,
    the options with the chosen one in inverse video, an action in capitals, or a value. A box whose key opens another
    group of menus is drawn as a stack of three sheets. The boxes are centred
    on the keys of the LC584's frame with the iPad 3 panel (1600x1200 scaled to the panel, `sw/ai64/README.md`): at
    61 + 49.4·k canvas units, 41 high, measured from a photo (2026-12-21) by fitting the screen's perspective to
    the menu frames' edges (residuals under 0.5 px) and placing the seven key centres on it (a straight comb, within
    0.5 units). The first layout, 58 + 55·k after the operator's manual, ran 31 units (about 9 mm) low at MENU 7.
    A second photo from further left and lower puts the keys at 60 + 48.5·k, MENU 7 six units (2 mm) above its box:
    the keys stand in front of the screen, so they shift against it with the viewpoint. On the panel the boxes
    look right (user);
  - each trace's number and ground level at the grid's right edge, trigger-level arrows on both sides, the trigger
    time under the grid;
  - at the bottom the acquisition summary (time/div, then each channel with its number inverse, the active one
    bright), the trigger configuration (edge icon, source, coupling, level), the sample rate and the trigger mode
    with a box that flashes with the acquisitions.
- **Menus** (a MENU key steps the options; a menu knob works the menu beside it, marked by a small knob on the
  frame):

  | Group | MENU 1..4 | MENU 6 (upper knob) | MENU 7 (lower knob) |
  |---|---|---|---|
  | CHANNEL n (CHANNEL n) | trace On/Off, coupling (opens the next one), bandwidth Full/200/25 MHz, FIND OFFSET | offset (key: zero) | V/div |
  | CHANNEL n (COUPLING) | the manual's: Coupling DC 50 Ω, Grounded, DC 1 MΩ, Grounded, AC 1 MΩ, a list with a key up and one down; V/div Offset NORMAL, ECL (200 mV/div, +1.25 V), TTL (1 V/div, −3 V), as 9.3.0's data have them; BWL OFF, 25, 200 MHz (of this channel) | Probe Atten ×1 to ×10000, a list too; with a coding ring on the connector `Probe sensed` ×n instead. An AP020 FET probe (docs/12 §11.43): `Probe sensed` AP020 ×10, and Coupling DC 1 MΩ, Grounded, AC 1 MΩ, the probe's own | |
  | TRIGGER SETUP | type Edge, trigger on 1–4, Ext, Ext5, Line, coupling DC/AC/LFREJ/HFREJ/HF, one for each source (HF, the last, has the rising slope alone; a SMART type has none and makes AC of it), slope Pos/Neg/Window; MENU 5: mode Auto/Norm/Single/Stop, with Ext and Ext5 External DC 1MΩ/50Ω | level (key: zero), with Window its size (key: the smallest) | holdoff Off/Time/Evts |
  | TIMEBASE SETUP | the manual's TIMEBASE group for the LC584: Sampling, Sample Clock, Channel Use, Peak Detect (SELECT SEGMENT with Sequence), what is acquired | Sequence | Record up to |
  | DISPLAY SETUP | persistence (docs/25 §1), Dot Join (off: points only, bigger ones where they lie far apart), trace labels, Screen Setup | For trace (persistence) | grid intensity, or saturate at (persistence) |
  | MATH SETUP, UTILITIES | the traces A–D and the CAL BNC: docs/22 §3; MATH SETUP, DEMODULATION: docs/23 §4 | | |
  | CURSORS/MEASURE | cursors and parameters: docs/24 §1 | | |
  | SHOW STATUS | pages of text in place of the grid: docs/26 | | |

  RETURN goes up one level or closes the menus. Keys without a function yet show "not available yet" on the
  message line.
- **AUTO SETUP** (`sw/ui/autoset.c`, 2026-12-30), as the manual describes it (p. 4-2): V/div and offset for every channel that is on,
  or for all four when none is, then trigger and time/div for the one with the lowest number that has a signal. It works
  with frames of its own, some 10 to 30; the traces stay as they were until it is done.
  - **V/div:** from 2 V/div on, each channel's extremes at 1 µs, 100 µs and 10 ms/div, 100 k samples each with peak detect.
    A signal from 10 Hz on with a duty cycle of 0.1 % or more shows in one of them (the manual: 50 Hz, 0.1 %; 9.3.0 looks
    at 10 µs and 2 ms/div). It ends at the most sensitive 1-2-5 step on which the signal takes 6 divisions or less, in
    the middle. The extremes of so many samples lie some 3 counts of noise outside the signal [measured], so 4 counts of
    the height do not count. Less than 5 mV at the BNC is no signal.
  - **Time/div:** triggered at half the height on a rising edge, from 20 ns/div to 20 ms/div in steps of 10 until a record has
    two such edges. From fast to slow, so that no signal shows as a slower one. The screen gets 2.5 to 6.3 periods. A pulse
    shorter than 1/100 of its period gets 1.2 to 3 divisions instead, triggered on its first edge (9.3.0: from 1/500 on). The
    notice says the frequency to two digits, or "single pulses" when the samples were too far apart to see each of them.
  - **A DC level** of 10 mV or more is shown within 3 divisions of 0 V. A channel with nothing keeps its settings, and without
    a signal on any channel so do the trigger and the time base.
  - **Set besides:** Edge, DC, AUTO, the trigger in the middle, no delay, no Sequence, DC 1 MΩ for a grounded input. AC, 50 Ω, the
    bandwidth limit, RIS and "Record up to" stay. A Channel Use without one of the signals' channels becomes Automatic.
  - **Any other key or knob** stops it and brings back the settings from before.
  - Host tests `test_ui_auto`, `test_ui_auto_rest`: 19 chosen signals and 60 random ones, 20 Hz to 200 MHz, 10 mV to 30 V, on the
    simulator (`struct wave_sim_own`); 2400 more in a longer run.
  - **On the scope** (scopegui r0.64, firmware 1230-1759, 2026-12-30), the CAL BNC on input 4, the others off: squares of 500 Hz to
    2 MHz, 50 mV to 1 V, and 25 ns pulses at 50 kHz and 1 MHz, 11 signals, all right, in 0.43 to 0.87 s and 10 to 18 frames.
    25 ns at 500 Hz, 0.001 %, is shown right too, as "single pulses" (r0.63 named it 170 Hz).
  - **With a signal generator** (`tools/auto584.py`, 70 s; channel 3, r0.72, firmware 1231-1201, 2026-12-31), 20 signals, 0 bad: sines of 10 Hz to
    100 MHz and 8 mV to 4 V, squares of 10 V and at 25 MHz, 0.5 V on 2 V DC, a ramp all below 0, pulses of 100 ns to 1 µs with 0.1 and 5 %, gaps
    of 200 ns, bursts, 2 V DC, nothing (±1 mV); 0.2 to 1.3 s. 3 Hz, below what it is made for, ends without a trigger. Until firmware 1231-1130 the
    signals on 2 V DC sometimes came out wrong, by the first record after a V/div change (docs/12 §11.53).
  - Not tried on the scope: several channels at once, the key on the panel.
- **Brightness and contrast** (DISPLAY SETUP, MENU 5, Screen Setup; `sw/scopegui/gamma.cpp`): Brightness 20 to 100 % on the upper menu knob,
  Contrast 0 to 100 % on the lower one, in steps of 5 %; their keys set 100 % and 50 %, the picture as drawn. The original's DISPLAY group has
  nothing like it.
  - They go into the gamma table of the AI-64's display output (tidss: 256 steps, 1024 in the chip), through DRM's `SETGAMMA` on the device
    that Qt's eglfs has open. Nothing is drawn differently, so it costs no time.
  - Output = brightness × input ^ p, for red, green and blue alike, p from 0.5 at 0 % contrast over 1 at 50 % to 2 at 100 %: black stays black,
    more contrast makes the dim things (grid, weak persistence) darker against the traces, less makes them lighter.
  - **It is the picture, not the backlight**, which nothing dims yet (§8).
  - Kept in `/var/lib/scopegui/screen.ini`, 3 s after the last turn. On a desktop there is no such table, and a notice says so.
- **The panel's controller board** (RTD2556VD, PCB800869) has settings of its own and takes them by DDC/CI over the DisplayPort link: Screen
  Setup, MENU 5, Panel Board Setup (`sw/scopegui/panelboard.cpp`, messages `sw/ui/ddcci.c`; r0.73, works on the scope 2026-12-31;
  `--panel-bus sim` has a simulated board for the PC).
  - Menus: Color (sRGB, Native, 5000K, 6500K, 7500K, 9300K, User), Sharpness, Board Menu (code 0xCA, by the standard the board's own menu
    allowed or not), its Language, FACTORY SETTINGS (a second press within 5 s confirms). The upper menu knob chooses what the lower one
    sets: Brightness, Contrast, red, green and blue gain and black level, Volume; the lower knob's key goes back to what it was when the
    menu was opened. Contrast stops at 10, so that the menu can still be read.
  - Left out are the board's input and its power mode: they leave the screen dark, and then nobody may answer on this input.
  - A setting takes about 0.1 s (50 ms until the answer, 50 ms pause), so a thread does it, one at a time; what a knob turns meanwhile goes
    out as one value. After each the board is asked what it has now. No answer: NO ANSWER, TRY AGAIN.
  - **The way there** (measured 2026-12-31, by a test program beside the driver): the kernel's driver (`cdns-mhdp8546`) refuses I²C over
    AUX, but the DisplayPort firmware (2.1.0) has the commands: mailbox module 1, opcode 0x15 reads, 0x16 writes; the request is length
    (2 bytes, high first), 7-bit address, MOT, then the data to write; the reply is the length done, the address, then the data read. The
    EDID read this way is the kernel's, byte for byte. A patch in the Yocto layer brings it to the driver (`sw/ai64/README.md`), and the
    I²C bus that was there before, `/dev/i2c-8`, then works (EDID and settings read with `i2ctransfer`). The PS176 adapter passes address 0x37 on.
  - The board says MCCS 2.2, model "RTK". It had brightness 50 of 100, contrast 84, gains 50, black levels 80, preset 5 (6500K), sharpness 2
    of 4, volume 50. Its list has no code that opens its own menu or presses its keys.
  - The board keeps its settings without power: brightness 100, contrast 100, preset 1 and sharpness 0 were the same before and after a few
    minutes off (2026-12-31), so the app need not send them at each start.
  - The red, green and blue levels seem to matter only with the custom colours selected [user, 2026-12-31; to be checked again], probably our
    Color: User (11). It would explain the red black level: 0 before that power-off, 80 after it, with the preset at 1. Until it is checked,
    the menu keeps the levels and Color apart and offers all of them with every preset.
  - Contrast 10 and 90 change the picture. **Brightness is only a black level**, also from the board's own wheel [user, 2026-12-31]: the
    backlight stays at full.
  - The backlight is made by another small board and cannot be dimmed yet: §8.
  - Only address 0x37 is ever used: a scaler of this kind can also be reflashed over the same two wires.
- **Menu knobs:** the upper one works the menu beside MENU 6, the lower one the menu beside MENU 7; lines on the
  LC panel join each knob to its key (the operator's manual's front panel drawing).
- **Key map:** `fp_map_lc584` (`sw/panel/fp_map.c`), measured 2026-12-20: every key pressed and every knob turned
  while the GUI logged the panel events (`journalctl -u scopegui`). 45 keys, 11 knobs. The matrix is the 9304's
  (docs/16 §2.6): shared keys and all knobs sit at the same codes; ANALOG PERSIST is B5, FULL SCREEN B3, ZERO DELAY
  takes the 9304's ZERO position (F7); no CUSTOM key (LC684 only). The menu knobs are codes 11 (upper, MENU 6) and
  15 (lower, MENU 7). The GUI picks the map from the panel port's model (`id` must have run); a code missing from
  the map shows as "key n (Xn) is not in the map".
- **At boot:** `scopegui.service` (in the `lc-scopegui` package) starts the app full screen on eglfs in place of
  TI's Edge AI demo. The image leaves the demo (`edgeai-init`) and Weston (`emptty`) installed but disabled, since
  eglfs needs the display to itself (`sw/ai64/README.md`, "The scope screen").
- **Start of the adapter:** the AI-64's `lc-adapterd` reboots the BBB at its own boot and runs `ad init`, `ad reset 0`,
  `id` and `lc584 init` (`sw/ai64/README.md`, "The adapter service"). The app meanwhile tries its links again, 3 s at
  most a try, and sends its settings once frames come. The panel port says hello again when `id` finds the model
  after the panel came up, so the key map follows.
- **Auto Recal** (UTILITIES > SPECIAL MODES, On at the start): the adapter finds the inputs' zeros by itself: after the start, then
  as often as they drift, from every minute to every hour, less at a coarse V/div (`zero584`, docs/12 §11.42, §11.46). Off where no
  trigger may be missed.
- **POWER OFF** (UTILITIES, in the place of the LC's HARDCOPY SETUP): a "Shutting down..." banner counts 10 s down;
  any key cancels. The scope's supply feeds the BBB and the AI-64 as well, so the order is:
  1. scopegui sends the adapter `poweroff arm`: acquisitions stop, `/sd` is flushed, a 90 s timer starts.
  2. The AI-64 shuts down (`--poweroff "systemctl poweroff"` in the unit; without the option nothing is shut down).
  3. At the very end, with its disks unmounted, systemd runs `lc-poweroff.shutdown`, which sends `poweroff now`.
  4. 5 s later the BBB sets `_POWERSD` (docs/chips/lc584/calosc_beep.md), and the supply switches every rail off.
     Without step 3 the 90 s timer does it.

  To start again: front button off, wait for the supply to discharge, on. If the adapter does not answer or refuses
  (not an LC584), the AI-64 still shuts down and the banner says to use the front button. A plain `poweroff` in a
  shell of the AI-64 leaves the scope on: the BBB is not armed. `poweroff cancel` disarms it. Works on the LC584
  (2026-12-22, firmware 1222-1643): the supply went off and came back with the front button, and the AI-64's root
  file system was clean at the next boot. The 90 s fallback has not been tried on the scope.
- **Opening scene** (`splash.cpp`): about 8 s at boot. Claude wakes an old scope up, and the view goes into its
  screen until that grid lies on the real one. The app runs underneath (panel and adapter links, settings), and a
  panel key, a knob step (four counts; the panel can send a stray one) or a keyboard key ends the scene and also does its normal job. The service starts the app with
  `--splash-once /run/scopegui.splash`: the scene plays when that file is missing, so once per boot and not when the
  service restarts. `--splash` plays it every time (desktop).
- **Keyboard** (bench, desktop): F1–F7 MENU 1–7, Esc RETURN, 1–4 CHANNEL, T / B / D trigger / timebase / display
  setup, Q/W and A/S the menu knobs, arrows TIME/DIV and VOLTS/DIV, V VAR, PgUp/PgDn OFFSET, +/− LEVEL, Space
  STOP/AUTO, N NORM, G SNGL, F FIND, Ctrl+X quit; the math and zoom keys in docs/22 §3.
- **Build:**
  - on a desktop: `cmake -S sw/scopegui -B sw/scopegui/build && cmake --build sw/scopegui/build`;
  - for the AI-64: the recipe `lc-scopegui` in `sw/ai64/meta-lc-adapter`. The image's Qt is cross-built and has
    no moc on the board, so the app cannot be built there.
  - `scopegui --help` lists the options (`--adapter`, `--no-panel`, `--sim`, `--window`, and `--events` / `--shot` for
    scripted screenshots). The screen is an OpenGL window, so the screenshots need a platform with OpenGL: eglfs,
    xcb, or `offscreen` where Qt's offscreen platform has it (Mesa on a PC: `QT_QPA_PLATFORM=offscreen scopegui
    --sim --no-panel --events "MATH SETUP;MENU 1" --shot a.png`).
- **CPU load on the AI-64** (1920 × 1080, 50 frames/s, measured with `top` and `perf`, 2026-12-20):
  - First version, a `QWidget`: about 112 % (1.1 of the two A72 cores). The app's own code, the signal simulator
    and the ui core included, was under 1 % of the samples. Qt's software painter took 44 % (mostly scan-converting
    the 1.4 px trace lines and clearing the 1920 × 1080 background), and handing each finished 8 MB frame to the
    GPU took the rest: eglfs uploads it as a texture (`glTexSubImage2D`), and the PowerVR driver allocates fresh
    device memory for every upload (page faults, page zeroing, cache flushes; 32 % in the kernel).
  - A `QOpenGLWindow`: QPainter draws through Qt's OpenGL paint engine, the GPU fills and draws, and no frame is
    uploaded. About 58 % (47 % the main thread, 10 % a driver thread): the CPU's share of the drawing, Qt turning
    the trace lines into triangles (`QTriangulatingStroker`) and the driver's work for each of the frame's several
    hundred draw calls (grid lines, texts, frames).
  - Now with the static layer in a texture: the grid, markers, trace labels, menus, summary and the top line are
    drawn into a framebuffer object only when they change, and each frame copies it to the screen and draws the
    traces, the clock, the acquisition box and the frame rate over it. Whether to redraw is decided by a key built
    from everything the layer is drawn from (`LcScreen::layerKey`): settings, menu, message, link and date. A
    first try recorded the layer as a `QPicture` every frame and compared the recordings; that still laid out
    every text each frame and came to 28 %. With the key, about 18 % (15 % the main thread, 3 % a driver thread),
    which is about 3 ms of CPU a frame. The board is 88 % idle. Left: submitting the frame to the GPU (kernel and
    driver), the trace triangles (about 4 %) and the signal simulator's noise (about 8 %, gone with real frames).
  - The frame rate stays at 50 frames/s, the app's pacing. The small line at the bottom right shows frames/s,
    the CPU time of the last frame, and the layer redraws per second (0 while nothing changes).
  - Antialiased traces (`SCOPEGUI_AA=1`) now use 4× multisampling; not measured.

## 8. The panel's backlight (open: always at full light)

State of 2026-12-31: looked into, nothing built, left as it is.

**The chain:** scope supply +5 V → controller board (PCB800869, RTD2556VD) → backlight board → LED strings of the panel. The controller
board takes its 5 V straight from the scope's supply [user]. The same set is described in github.com/rucca0000-ux/ipd3 ("ipd3" below; one
board measured there).

**The board in our scope: YK-ZJB-V2** [photo], as ipd3 describes it:

- The converter is marked HY5LI [user]. HY is Silergy's code for the **SY7200A** (the rest is year, week, lot) [data sheet AN_SY7200A]: input
  2.8 to 30 V, LED current = 0.2 V / R3, enable off below 0.4 V and on above 1.5 V, dimming by PWM on the enable at **20 kHz to 1 MHz**.
- The enable hangs on a line that the controller board pulls up to 5 V (10 k), through R2 (1 k): always on. The RTD2556 has no PWM on that
  line. The test pad "PWM" is the enable itself. R4, empty, would join it to the controller's backlight-enable line.
- R3 is 2.2 ohm here, 3.3 ohm on ipd3's board.

**The panel** [LG data sheet LP097QX1-SPA1 rev 0; the label of ours is not checked]: 12 strings of 7 LEDs, 5 / 18.5 / 25 mA a string (min /
typical / max) = 60 / 222 / 300 mA, 4.4 W and 440 cd/m² at 222 mA. Its logic takes 1.06 W at 3.3 V.

**Light and power**, computed from the resistors, not measured (converters at 85 %):

| board | LED current | a string | light | from +5 V | if 12 V is made in between |
|---|---|---|---|---|---|
| YK-ZJB-V2 (2.2 ohm) | 91 mA | 7.6 mA | about 180 cd/m² | 0.40 A | 0.48 A |
| SP-EDP-V01-9.7 (1.1 ohm) | 182 mA | 15.2 mA | about 360 cd/m² | 0.83 A | 0.98 A |
| the panel's typical value | 222 mA | 18.5 mA | 440 cd/m² | 1.04 A | 1.22 A |

- Both boards stay inside the panel's limits. The panel's logic (about 0.25 A) and the controller board come on top.
- The scope's PS9611 gives +5 V at 15 A nominal, 20 A at most (service manual, 4.6.1), so no other source is needed for this. What the
  acquisition board and our boards take of it is not measured. A fuse of 3 A at the supply's end of the wires is advisable.
- Dimming only takes away from these currents.

**Two other boards are at hand:** SP-EDP-V01-9.7 (2024.12.23) has the same converter (HYHaB), its enable probably through a transistor Q1,
no test pad. TLT-IPAD3 has a 16-pin driver without a marking, pads EN and PWM, and a pad "12V": only for a controller board that gives 12 V.

**How it could be made brighter** (not done): by the resistor from the converter's FB pin to ground, LED current = 0.2 V / R.

| board | change | LED current | a string | light | from +5 V |
|---|---|---|---|---|---|
| YK-ZJB-V2 | a second 2.2 ohm on top of R3 (1.1 ohm) | 182 mA | 15.2 mA | about 360 cd/m² | 0.83 A |
| YK-ZJB-V2 | R3 = 0.91 ohm | 220 mA | 18.3 mA | about 435 cd/m² | 1.02 A |
| SP-EDP-V01-9.7 | 5.6 ohm on top of R1 (0.92 ohm) | 218 mA | 18.1 mA | about 430 cd/m² | 1.01 A |

- Not below 0.91 ohm: 0.67 ohm would be the panel's maximum (300 mA). The coil's peak current is then about 1.4 A; its rating is not known, so
  check that coil and converter stay cool enough to touch. The converter limits at 2 A.
- The SY7200A is strong enough: its data sheet's curves are taken with 0.3 A in 5 LEDs from 5 V (roughly 4.8 W out, 90 % efficiency); ours
  would be 3.6 W (182 mA) or 4.4 W (220 mA). At 5 V: duty 75 % (limit 90 %), coil peak 1.2 or 1.4 A (limit 2 A at least), 20 V out (clamp
  30 V). Heat, estimated: 0.2 to 0.33 W or 0.3 to 0.45 W (rated 0.6 W at 25 °C), the chip about 35 to 55 or 45 to 75 °C above the air around
  it. So 182 mA has a good margin (the SP-EDP board runs the same chip there as it comes), 220 mA little in a warm case.
- With more current a 10 µF 25 V ceramic on the empty C2 (YK-ZJB-V2) helps the input; the data sheet wants more than 4.7 µF there.
- TLT-IPAD3: its driver is not known, so neither is the part that sets the current.
- Before one board is put in another's place: check with an ohmmeter that supply and ground are on the same contacts of the 40-pin cable.

**How it could be dimmed:**

- An N-channel transistor (BSS138, 2N7002) at the backlight board: drain to the pad "PWM", source to ground (there and AI-64 P9_1), gate
  through 1 k to the AI-64's **P9_14** (EHRPWM2 A, pad 0x178 mode 6), 100 k from gate to source. PWM at 25 kHz, inverted. While nobody drives
  it the light is on, as now. R4 stays open.
- In software: the pin and a `pwm-backlight` node in the device tree (the kernel has the driver), and Brightness in Screen Setup on it.
- ipd3's own way is a patched firmware for the RTD2556 and a bridge at R4, 0.5 to 2 kHz. Not for us: tried on one board, other builds
  differ, and a failed write needs a programmer on the flash chip.

**To measure first:**

1. The pad "PWM" to ground by a wire, scope on: the light must go out (R2 limits the current to 5 mA; 1 k in place of the wire leaves 0.42 V,
   too near the limit).
2. The voltage across the empty C2 beside it: 5 V, as ipd3 says, or 12 V, as the user suspects from a converter on the controller board.
3. The voltage across R3: 0.2 V confirms the 91 mA.
4. With the PWM running: the scope's noise with the light full and dimmed, since its load then switches at 25 kHz.
