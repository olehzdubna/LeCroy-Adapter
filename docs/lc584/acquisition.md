# LC584: roll, sequence, RIS

The ways to acquire besides one record a trigger. Code: `sw/model/lc584.c`, `sw/app/adaptertest/lc584_wave.c`; the requests of the wave port:
`docs/20` §2.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.21 Roll: reading the memories while the acquisition runs (2026-12-20)

- **Why:** above 100 ms/div a frame waits for a whole screen of signal and as much again for the trigger search:
  2.2 s at 100 ms/div (§11.19), 22 s at 1 s/div. Fewer samples would not help: the wait is the time span. The
  LC584 rolls from 0.5 s/div (operator's manual): the incoming samples run across the screen as they come.
- **How 9.3.0 does it** (docs/chips/lc584/mam424_hmm436.md §3.2): a normal free-running acquisition with the
  MAM424s' roll bits on. Each 64 samples the reference chip (channel D, path d) flags a block in its status, on
  the time-base interrupt; the CPU acknowledges it and reads the block straight from the memories' data ports,
  16 reads per path. No write-position register is read: each read moves the port on by one sample.
- **Firmware 1220-1926:** `lc584_roll_on/off/st/ack/read()` (sw/model/lc584.c) and the probe `roll584 <µs a
  sample> <blocks> [word|byte]`: arms at that sample period (record 10,000, nothing stops it), roll on, polls
  letter a's reference chip every 1 ms tick, acknowledges, reads the block of each channel, stops.
- **On the instrument [measured]:** the CAL BNC on BNC 1, 500 Hz 1 V square, 200 mV/div at −2.5 div offset.
  - ST of letter a's reference chip: 0x45 after the arm, 0x75 with roll on, 0xF5 with a block waiting, 0x75
    again after the acknowledge and the reads. Letter b: 0x04, then 0x34.
  - 100 µs a sample, 50 blocks: one every 6.39 ms (6.40 expected); 6 or 7 idle polls between them. BNC 1's
    samples from −84 to +82 counts, 10 high and 10 low (500 Hz); the block means repeat with the 5-block cycle
    that 64 samples on a 20-sample period give, over all 50 blocks: no sample lost. The first 8 reads of the first
    block are stale (0x40, 0x41), as 9.3.0 assumes.
  - Words: the sample is the high byte, the low byte 0. Two byte reads per sample get two consecutive samples
    (0x4EAE across an edge): every access moves the port. So one word read per sample.
  - The levels: +78/+79 and −81/−82 counts, as a normal frame at the same setting (+78.94, −81.17 mean).
  - 10 µs a sample (a block every 0.64 ms, polled every 1 ms): one more block waits (bit 7 still set after a
    read, the next poll finds it at once), but the block means no longer follow the signal: blocks are lost.
    With the 1 ms tick roll needs blocks of 3 ms or more: 50 µs a sample and up (50 ms/div and slower with
    1000 samples a division).
  - MTB411 status at the stop 0xEA, as in a normal frame.
- **Next:** a roll task that keeps the acquisition running and collects the blocks, a roll request on the wave
  port that returns the new points, and the screen scrolling them in from 100 ms/div up, to 10 s/div.

## 11.22 Roll on the screen: the roll task, the wave port's roll request (2026-12-20)

Firmware 1220-1938, scopegui r0.16. Sources: `sw/app/adaptertest/lc584_wave.c` (`l584r`, `roll_task`,
`wave_roll_lc584`), `sw/model/lc584.c` (`lc584_roll_*`), `sw/ui/wave_proto.h` (`WAVE_REQ_ROLL`), `sw/ui/ui.c`
(`roll_frame`, `ui_rolling`, `ui_trace_tp`), `sw/ui/wave_sim.c` (`sim_roll`), `tools/roll584.py`.

- **The roll task** (priority 80, above the other adapter tasks) runs every 1 ms tick under the command lock: it
  takes up to two waiting blocks (§11.21), reads 64 words from each of the four inputs, and keeps every
  `decim`-th sample in a ring per input (8192 points). It counts the blocks and estimates the lost ones from the
  gap between blocks. It starts with the first roll request (acquisition armed for the 10k record, roll bits on)
  and stops after 1.5 s without one, on a frame request, on `tb584` and on `lc584 init`, `acq`, `rec` and `buf`.
  From 50 µs a sample only.
- **The wave port** (docs/20 §2): a request with flag ROLL carries the low 16 bits of the next point the client
  wants; the reply has the points after it (at most `points`, the newest if more came in) and the number of the
  first. It waits for new points up to 200 ms, without the command lock. Every client keeps its own position, so
  two screens can roll at once. A new time base or point count starts again (ROLL_START).
- **The screen** rolls from 100 ms/div to 10 s/div on the LC584: the newest point at the right edge, the trace
  growing from there, "ROLL" in the status, STOP holds it. The ui core keeps only the points with samples,
  oldest first (`hdr.points` of them), so math and FFT take them as a frame.
  The trigger is not used yet (NORMAL and SINGLE roll as AUTO).
- **Test** (`tools/roll584.py`, 100 ms/div: 100 µs a sample, 10 samples a point, the CAL output on BNC 1, the
  screen stopped):

  | | Result |
  |---|---|
  | CAL square 500 Hz, 1 V (it runs off the sampling clock: the points alternate) | 5997 points in 6.00 s (999 a second), 933 replies, 0 gaps in the numbering, the alternation never broken; +78/−82 counts as in a frame |
  | Adapter counters | 938 blocks, 0 lost |
  | CAL as DC, 200 ↔ 800 mV every 0.25 s by command | steps 248–257 points apart (250, the commands' jitter); −49.1 and +46.8 counts (±48 expected); the first 4 points after the start still the square wave (the block then being filled was taken before the change: up to one block, 6.4 points, of latency) |
  | Total for both parts | 1408 blocks, 0 lost |

- **Open:** a roll that stops on a trigger (the operator's manual's NORMAL roll) needs the hardware trigger; a
  V/div change that switches relays holds the bus about 12 ms (two blocks at 100 ms/div: within the margin,
  §11.21).

## 11.25 Sequence, and the end of a slow record (2026-12-24)

`lc584_seq_arm()`, `lc584_seq_next()`, `lc584_seq_select()`; firmware command `seq584`, wave request WAVE_REQ_SEQ.

- Each segment is a ring of its own in the MAM424s (its record and 5 blocks), the first ones on chip a, the rest on b;
  no ring goes over the end of a chip. SR bit 0 and the reload values name the chip and block a ring starts at.
- At a segment's end the task reads the stop block, IT, RT and the time stamp (MTB411 +0x1A, +0x1C), clears, and starts
  the next ring; PE, PO, the trigger and the clock stay as they are. The MTB411's _ITMB wakes it through
  GPIO0_15's falling edge; without an edge it polls each 1 ms tick.
- **First run** (firmware 1224-1448, 2026-12-24): 2 to 4096 segments on one, two and four inputs at 0.125 to 10 ns a
  sample complete, 12 to 18 segments of each read back with every edge in its place, on both chips. From a segment's end
  (the edge of _ITMB, one for each segment) to the next start 53 µs, at most 69 (the manual: 30 typical, 65 at most).
- **The status is late after an arm:** from 50 ns a sample on, the MTB411 still showed the last record's end when it
  was read right after the next arm, and segments "ended" 55 µs apart with IT = RT = 0. The status follows the block
  clock, and is believed only after the blocks a record has to take.
- **And early at the end:** the status shows the end up to a block before the last block is in; read then, the stop block
  is one too low and the record 64 samples early. Seen from 2 µs a sample on, in sequences and in plain triggered frames
  (there 8 of 12 at 10 µs a sample), whenever a poll came in between. _ITMB falls at the end itself, once for each
  segment: `lc584_acq_complete()` waits for it, or for two blocks more.
- **The time stamp** (+0x1A, +0x1C) counts 64 periods of the divided clock, N × 16 ns, from CTS on, also when ENPP makes
  the digitizers slower: 16.000 ns at N = 1, 31.994 at 2, 639.996 at 40. It is the count at the clock edge that took the
  trigger in, so that stamp × N × 16 ns − (IT, RT, MCG RT as in §11.23) is the trigger itself (`lc584_trig_time()`): 100.000 µs
  between the triggers of a 10 kHz signal at 10 ns a sample, where the stamp alone moves by 640 ns.
- **With both corrected** (firmware 1224-1501, `tools/seq584.py`: 0 bad): sequences right at every rate tried, 0.125 ns
  to 20 µs a sample, and 100 plain triggered frames at 1 to 20 µs. From a segment's end to the next start 54 to 56 µs, at
  most 72, but once 5.3 ms at 20 µs a sample (that segment and the next ones were right; not explained). The order of
  the segments, STOP on the way and AUTO's end work. The triggers of a 1 to 10 kHz square wave by the stamps: within
  0.8 ns of an even grid, sd 0.16 to 0.27 ns at every rate.
- **With HBCKC at 32 MHz** (fw 1229-1940, 2026-12-30, 1000 segments of 1000 samples at 1 ns and 4000 of 130 at 10 ns, twice in turn): from a
  segment's end to the next start 48.3 and 48.4 µs, at 16 MHz 52.0 to 52.2. The most in a sequence is 58 to 66 µs with either. Between two
  segments there are 35 bus cycles (one or two more for the status), all single ones to registers: §11.40's DMA does not touch them.
- **Dead time 30 µs** (fw 1229-1953, 2026-12-30; the manual's typical value). Between two segments 9.3.0's fast handler runs a prepared list of
  reads that ends with one clear of MTB411 and MCG426, then the writes for the MAM424s and the two starts, and checks nothing (`b8478`, `b8fcc`).
  `lc584_seq_next()` now does much the same: one look at the BERR latch at the end instead of one after each access
  (`bus_hold()`, `bus_release()`), one clear instead of two, no second read of the status, and the times' odd bytes before the even ones, as each
  change of BA0F is a cycle of its own on CS5. 32 bus cycles instead of 35. [measured, 32 MHz]:

  | Segments | Before, typical / most | Now |
  |---|---|---|
  | 1000 of 1000 samples at 1 ns | 48.3 / 65.5 µs | 29.8 / 46.6 µs |
  | 4000 of 130 samples at 10 ns | 48.4 / 58.3 µs | 30.0 / 38.3 µs |

  With an access that gets no answer the next segment may have started before it is noticed; the sequence is then stopped as before. RIS and the
  bursts of §11.37 go from one record to the next the same way: `tools/ris584.py` and `tools/burst584.py` 0 bad, one input with 104
  points 4640 sweeps a second (4190 to 4340 before).
- **CAL's edges are late now and then at 32 MHz.** `tools/seq584.py` found triggers up to 1.1 ns off the even grid of a 10 kHz CAL signal (its limit was
  1.0). 9600 triggers each, at 0.125 to 10 ns a sample [measured]:

  | HBCKC | Over 0.75 ns late, fw 1229-1953 | fw 1229-1940, with the old dead time |
  |---|---|---|
  | 32 MHz | 250 (2.6 %), around +1.05 ns | 117 (1.2 %) |
  | 16 MHz | 0 | 1; a small group around +0.55 ns with either firmware |

  All of them are late, at any value of the interpolator, and with fw 1229-1953 they go with the phase of a clock that runs freely against the trigger. In
  the records of 41 such segments the edge is at +0.236 ns from the trigger, in 59 others at +0.235 ns, sd 0.013 in both: the trigger is right
  and the edge itself was late. So it is the CAL output that is disturbed [likely by HBCKC; how is not known, nor why it is more often with the new
  firmware]. `seq584.py` now allows 1.5 ns on the grid and compares the edges in the records.
- **A generator's signal is not late** (2026-12-30, fw 1229-1953): 10 kHz, square, 5.07 V p-p on BNC 1, the same measurement with 6000 triggers at 32 MHz and
  6000 at 16 MHz, 0.125 to 10 ns a sample: sd 0.06 ns, at most 0.24 ns off the grid, no difference between the two clocks. The 0.06 ns are the
  scope's and the generator's together.
- **All segments on the grid** (corrected 2026-12-27, firmware 1227-2022; not measured on the scope): each has WAVE_POINTS_MAX / count points. Until
  then these were every n-th point with n rounded down, so 10 segments of 1024 points showed only the first 818 of each,
  and a fast signal was undersampled. Now the whole segment is divided into pairs of extremes in their order
  (`wave_seq_share()`, `wave_extremes()`), from at most 8 times as many points as are shown.

## 11.26 RIS (2026-12-24, firmware 1224-1509)

`lc584_ris_*()`, `tb584 <ps/1000> <points> exact <post> 1234 ris`; the wave port's frames then come from many triggers.

- 9.3.0 divides the 500 ps between two samples into bins, sorts the triggered records by where the trigger falls, keeps
  the one nearest to each bin and gives up after 2000 triggers that bring nothing (04 §4.4). Its manual: 200 ps/div to
  1 µs/div, 104 triggers on average, AUTO shows what there is each second.
- Here 25, 10, 5 or 2 steps of 20 to 250 ps. A record's trigger place (`lc584_trig_pos()`, IT and RT to 10 ps) gives its
  step; with 25 steps at random places all are there after 25 × (1 + 1/2 .. + 1/25) = 95 triggers on average. Only the
  steps the screen's points need are waited for.
- The records are taken as a sequence's segments, up to 100 between two readouts, and only those used are read.
- Measured with the CAL square wave on BNC 1 (`tools/ris584.py`, 0 bad):
  - All 54 frames complete, at 20, 50, 100 and 250 ps and 20 kHz to 1 MHz. At 20 ps a point (25 sets): 17 to 20 ms a
    frame, 100 to 400 triggers, counted in whole batches of 100.
  - A rising edge at 20 ps against the mean of 60 single shots at 8 GS/s: 90 ps later, and with that taken off at most
    1.6 counts different (rms 0.7), steepest 105 counts/ns. The 90 ps are the trigger's fixed
    time, which is not the same with four inputs and with one (below).
  - From point to point rms 1.4 counts, worst 6.
  - 500 Hz in requests of 40 ms: 15, 21, 23, 23, 25 of 25 sets. AUTO without a trigger shows an untriggered record.
  - Not measured: signals from another generator, delay after the trigger, inputs 2 to 4.
- **Below 1 ns/div** (2026-12-30, scopegui r0.59, firmware 1230-1331; `tools/fast584.py`, the CAL square wave of 1 V on BNC 3
  through the AP020): 200 ps/div with one input at 8 GS/s, 500 ps/div with two at 4 GS/s, 100 ps/div in RIS (docs/20 §3).
  - The short frames the screen asks for (49, 53 and 83 points) are complete and at most 1.3 counts from long records of the
    same rate; 1 to 2 ms each, RIS 12 ms. All four on the real screen.
  - The record crosses the trigger level after the trigger's mark, ns, 60 frames a slope:

    | Inputs | Rising | Falling | Spread (sd) | Fixed time | Divisions at the fastest |
    |---|---|---|---|---|---|
    | 1, 8 GS/s | 0.279 | 0.254 | 0.016 to 0.026 | 0.27 | 1.3 |
    | 2, 4 GS/s | 0.172 | 0.123 | 0.013 to 0.019 | 0.15 | 0.3 |
    | 4, 2 GS/s | 0.425 | 0.404 | 0.024 to 0.028 | 0.41 | 0.4 |
    | RIS (4) | 0.398 | 0.372 | 0.010 to 0.012 | 0.39 | 3.9 |

    Both slopes agree, so it is not the hysteresis (§11.36) but a time of the input's own, and it changes with the number of
    inputs in use. RIS has that of four inputs. §11.36 has 0.24 ns for input 1 and 0.08 for input 2.
  - Corrected since: §11.44.
- **At 50 Ω** (2027-01-01, firmware 0101-2051, scopegui r0.76): the CAL square wave of 1 kHz and 1 V by a plain cable on channel 1, 100 ps/div, Dot Join
  off. 50 points of 20 ps, 50 GS/s. The edge rises 0.39 of its 0.5 V in this ns, 10 to 90 % of that in 0.52 ns [read off the picture].

  ![The CAL output's rising edge in RIS at 50 GS/s, 100 ps/div and 50 Ω, each acquired point a dot](../img/lc584_ris_50gs_50ohm.png)

- An unfinished frame starts again when a setting changes: `lregs.gen`, and the gain and offset DACs, which `gen` does
  not count.

## 11.45 All segments of a sequence without the margins (2026-12-30)

- A segment has more points than the screen's 10 divisions: 1 % on both sides, and at the fastest time bases 16 points each for
  the interpolation (docs/20 §3). The frame of all segments put them all into a segment's share: at 200 ps/div 49 points for
  the 16 on the screen, so a segment looked three times as long as it is. At 50 ns/div and slower it is 2 to 5 %.
- A request of version 2 now says which points are the screen's, for the trigger at the point asked for (`hist_from`,
  `hist_to`; `seq_points()` in sw/ui/ui.c). The adapter moves them with each segment's own trigger (`wave_seq_part()`). An older
  firmware ignores them, and a request without them (`tools/seq584.py`) gets all points as before.
- Many segments, of which only the minimum and maximum are shown: where the margins are more than a sixth of the screen's
  points the adapter reads the points themselves, as the MNX427s' extremes are over all samples.
- `tools/overview584.py HOST [CH] [--x10]` compares each segment's share with that segment's own frame.
- On the scope 2026-12-30 (firmware 1230-1544, scopegui r0.60), CAL on channel 2 through the AP020: 0 bad at 8, 4 and
  2 GS/s with 10, 100, 600 and 3000 segments (up to 16 segments compared in each). The frame of all segments takes 2 ms for 10
  segments, 0.3 s for 3000 at the fastest time bases and 0.64 s for 3000 at 10 ns/div. The screen at 200 ps/div and 1 ns/div
  shows each segment's edge in the middle of its share.
