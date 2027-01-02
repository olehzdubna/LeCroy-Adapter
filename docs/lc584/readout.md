# LC584: from the memories to the adapter

What the MNX427s find during the transfer (peak detect, histogram, level crossings), many sweeps a request, and how the samples are read faster:
the 32 MHz clock, several words an instruction, DMA. Code: `sw/model/lc584.c`, `sw/app/adaptertest/lc584_wave.c` and `clock.c`, `sw/board/clkgen.c`.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.33 Peak detect

- A frame carries every so-many-th sample of the record, so what lies between two points is not seen, and a signal too
  fast for the time base shows as a slow one. With peak detect the frame also has the lowest and the highest of all
  samples for each screen column (docs/20 §2, §7).
- The MNX427s find them while the MTC428 moves the record into the buffer memory (mnx427.md §5.2): the transfer goes in
  one scan count for each column, and after each the CPU reads Min and Max. The read of Min starts the next search. 9.3.0
  does the same for its screen, always (docs/04 §4.6).
- `lc584_acq_transfer_find()` (`sw/model/lc584.c`); `lc584_acq_transfer()` is the same without columns. An input that
  has two or four digitizers gets the extremes of all of them.
- `peak584 [<points>]` takes a record as the wave port's, moves it without and with columns, and compares the extremes of
  every column with all the samples in the buffer memory. `tools/peak584.py` runs it for several records and Channel
  Uses and checks the frames and their times.
- **On the scope** (firmware 1228-1405, scopegui r0.41, 2026-12-28): `peak584.py` 0 bad.
  - 11 records of 2 k to 102 k samples, 10 ns to 0.125 ns, on four, two and one input: every column of every input
    exact, 1.4 M samples compared.
  - The transfer alone takes 0.158 µs a sample, all four digitizers at once. A column adds 14 to 18 µs with four
    digitizers read: the scan count, the poll and eight byte reads.
  - A frame of four channels and 1024 points takes 17 to 20 ms more, whatever the record: 7.5 ms becomes 25 at 10 k, 23
    becomes 42 at 100 k, 90 becomes 110 at 500 k. The screen went from 50 to 25 frames/s at 500 µs/div with 10 k.
  - A 5 kHz square wave at 20 ms/div is a flat line on its lower level without it, as the points lie one period apart,
    and a band over its whole height with it.
  - RIS and Sequence use the same transfer without columns: `ris584.py` and `seq584.py` 0 bad with this firmware.
  - Open: the menu key on the panel by hand.

## 11.34 Histogram for the parameters

- The parameters (docs/24) came from the points of the frame, one sample of many. Now the frame can carry a histogram of
  the samples between the parameters' two cursors: how often each of the 256 codes came up. Extremes, top, base, mean, rms and
  sigma follow from it for every sample; times still need the points.
- The MNX427s count the codes in the same pass that moves the record (mnx427.md §4.2, §5.2). `lc584_acq_transfer_find()`
  stops the transfer at the two ends of the part. At the start it clears the counters (20 µs) and gives the histogram set-up,
  at the end it reads the counters from the lowest to the highest code found and goes back to the plain set-up. The columns
  of peak detect go on through it: the extremes come out of both set-ups.
- An input with two or four digitizers gets the sum of theirs. The ends are then rounded down to a turn of them.
- The request says which points (docs/20 §2). The screen asks before it knows where between two samples the trigger will be,
  so an end can be one point off.
- `peak584 [<points> [<from> <to>]]` checks both: the counts of every code against all the samples in the buffer memory, with
  and without columns. It also compares the record with that of a plain transfer, as a sample lost at a stop would move it.
  `tools/peak584.py` runs it with several parts and checks the frames.
- **On the scope** (firmware 1228-1429, scopegui r0.42, 2026-12-28): `peak584.py`, `ris584.py` and `seq584.py` 0 bad.
  - 11 records on every Channel Use, five different parts: every count, every column and the record itself exact, 1.4 M
    samples compared. So the MNX427s can change over in the middle of a transfer.
  - The transfer takes 0.1 to 2.6 ms longer: the more codes the signal covers and the more inputs, the longer.
  - A frame of 1024 points takes 0.6 to 1.5 ms more (four or two channels), one of 4096 points of one channel 3 ms.
  - 5 kHz, 5 V square wave at 500 µs/div and 20 ms/div: ampl 4.946 and 4.940 V, sdev 2.473 and 2.470 V from 9997 samples.
    From 2 to 7 divisions (12.5 periods, one low half more) the mean is −96 mV, −99 mV expected.

## 11.35 Level crossings for the times

- Period, width, duty cycle and delay (docs/24) come from the points of the frame. The MNX427s can list where a signal crosses
  a level (mnx427.md §4.5, §5.2), so these times could come from every sample.
- `lc584_crossings()` (`sw/model/lc584.c`) searches the record that lies in the buffer memory, by MTC428 command 2, all four
  channels at once. A crossing counts when the signal has left a band around the level on the other side, and it is where
  the level itself was crossed last before that: the rule of `sw/math/wmeas.c`. The CPU then reads the two samples beside each
  crossing and puts it on the line between them.
- The search goes in counts of samples. Before each the CPU writes the word where it starts, and each has one sample
  more than it needs, as the last one of a count is left out. So none is lost.
- A list holds 255 crossings; the parameters take 100 periods at most, 201 crossings. A channel whose list has enough leaves the
  search. The counts are made short enough that a list does not fill on the way; if one does, that channel is done and the
  others start again.
- An input with two or four digitizers is searched in the samples of its first one. The CPU finds the place among all of
  them between two of those.
- `cross584 [<hysteresis %> [<from %> <to %>]]` compares the crossings with a look at every sample. `tools/cross584.py` runs
  it with the CAL signal on several records and Channel Uses, and measures the time.
- When a list fills up, the rest of the count has to run out before the CPU gets at the buffer memory again (mnx427.md
  §5.2). Firmware 1228-1441 and 1228-1445 did this wrongly: the search ended in a bus error, and no record came in until the
  BBB was rebooted. Since 1228-1452 the search also puts the MTC428 and the MNX427s back after an error, and `lc584 init`
  lets a count run out that was left behind.
- A list can also fill up with the very last sample of a count. The MTC428 then reads a count of 0, not busy, but with bit 6 of its
  first byte set (mtc428.md §5.1). Up to firmware 1228-1920 the search took that for the end: a bus error, and no record came in until
  `ad init`, `ad reset 0` and `lc584 init` (seen once, 2026-12-28, in the noise of an open input). Since 1228-2036 bit 6 counts as a
  sample still to go. `cross584` prints how often it was so ("at an end"): 36 and 31 lists in two runs of 200 records of 3000
  samples, and every search came out right [measured].
- An input that is overdriven between its edges has one code there. A record without an edge of it has no level and no
  crossings; that is not an error.
- **On the scope [measured]** (firmware 1228-1452, 2026-12-28, `tools/cross584.py`, CAL signal on channel 1, the generator on
  channel 2): 21 records, 10,000 to 500,000 samples a digitizer, 0.125 ns to 1 µs a sample, one, two and four inputs.
  Every crossing is the one found by a look at every sample. The period of the CAL signal is within one sample over the
  whole record of its nominal value.
- The time of the search, beside the transfer:

  | Samples a digitizer | Inputs | Transfer, ms | Search, ms |
  |---|---|---|---|
  | 5,000 | 2 | 0.9 | 1.2 |
  | 10,000 | 4 | 1.7 | 5.4 to 7.5 |
  | 25,000 | 1 | 4.0 | 4.8 to 5.1 |
  | 100,000 | 4 | 15.8 | 21 to 23 |
  | 500,000 | 4 | 78.5 | 47 to 85 |

  With four inputs and short records most of it goes into 11 to 16 separate scans. A search is worth its time only when
  a time parameter is on the screen.
- In the frames since firmware 1228-1503: WAVE_REQ_CROSS (docs/20 §2), for the time parameters (docs/24 §3). A search that
  fails costs the frame its crossings only; `cross584` prints how many did.
- **Frames on the scope [measured]** (2026-12-28, `tools/cross584.py`, all inputs searched): each of 48,040 points between two
  crossings lies on the side that they say, and the CAL period is within one sample over the record of its nominal value.
  Time of a frame without and with the crossings:

  | Samples of an input | Inputs | Without, ms | With, ms |
  |---|---|---|---|
  | 8,192 | 2 | 6.5 | 7.5 |
  | 10,240 | 4 | 8.4 | 13.3 to 14.6 |
  | 98,304 | 1 | 11.3 | 15.4 |
  | 102,400 | 4 | 24 | 41 |
  | 499,712 | 4 | 136 | 204 |
- The times of the edges (docs/24 §3) come from the samples beside those crossings: `wave_cross_find()` hands `wp_edges_find()`
  a reader for the buffer memory, 8 to 18 samples a call.
- **Edge times on the scope [measured]** (firmware 1228-1534, 2026-12-28, `tools/cross584.py`), the CAL signal on channel 1: the
  mean in frames with 8 to 40 samples a point, in brackets by a look at every sample of other frames (about 12 to 96 edges).

  | ns a sample | Inputs | Bandwidth | Rise, ns | Fall, ns | 20–80 %, ns | 80–20 %, ns |
  |---|---|---|---|---|---|---|
  | 0.5 | 4 | full | 9.83 (9.52) | 9.26 (9.29) | 3.42 (3.31) | 3.39 (3.47) |
  | 0.5 | 4 | 25 MHz | 19.30 (19.23) | 18.74 (18.78) | 12.42 (12.40) | 12.12 (12.11) |
  | 0.25 | 2 | 25 MHz | 19.51 (19.40) | 19.04 (18.65) | 12.53 (12.47) | 12.26 (12.10) |
  | 0.125 | 1 | 25 MHz | 19.51 (19.26) | 18.93 (18.63) | 12.51 (12.46) | 12.18 (12.16) |
  | 2 | 4 | 25 MHz | 19.35 (19.46) | 18.90 (18.79) | 12.40 (12.39) | 12.07 (12.08) |

  For all inputs together they add 3 to 15 ms to a frame of 32,000 to 160,000 samples that has the crossings already.

## 11.37 Many sweeps a request

- **Why:** a persistence display lives on the number of sweeps. One request a sweep gave 70 to 290 a second (docs/25 §4): about
  3.5 ms each at 5 ns/div with four channels, of which taking and reading the record should need 0.6 [calculated].
- **How** (`WAVE_REQ_BURST`, docs/20 §2; `burst_take()`, `burst_read()`): the first record is armed as always, its ring at the
  start of the MAM424s. When it ends, it is segment 0 of a sequence (§11.25): `lc584_seq_next()` takes its result and starts the
  next ring. That goes on until the number or the time asked for is reached. All of them are read afterwards, the last one first,
  since the frame's histogram and crossings are its own.
- The time counts reading: 160 ns a sample of a digitizer (§11.33), 1 µs a point and 100 µs a record.
- **Waiting for a trigger** has changed for all frames: after 300 µs of polling, the task slept until the next clock tick, up to
  1 ms. Now the MTB411's _ITMB wakes it at the record's end.
- **On the scope [measured]** (firmware 1228-1920, 2026-12-28, `tools/burst584.py`, CAL signal on channel 1, bursts of 20 ms, no
  drawing). Sweeps a second:

  | ns a sample | Samples a point | Points | CAL, Hz | 1 input, bursts | 1 input, single | 4 inputs, bursts | 4 inputs, single |
  |---|---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 3349 | 703 | 1493 | 581 |
  | 0.5 | 1 | 104 | 5,000 | 2292 | 641 | 1255 | 762 |
  | 0.5 | 1 | 104 | 1,000 | 782 | 635 | 604 | 468 |
  | 0.5 | 1 | 1024 | 1,000,000 | 684 | 444 | 202 | 166 |
  | 10 | 1 | 1072 | 20,000 | 627 | 337 | 193 | 162 |
  | 0.5 | 10 | 1072 | 100,000 | 314 | 226 | 150 | 130 |
  | 10 | 10 | 1072 | 2,000 | 278 | 219 | 141 | 125 |

  The gain is large where a record has few points, that is up to 5 ns/div. From about 1000 points on, reading them takes most of
  the time.
- The frames took 21 to 28 ms for the 20 asked for. No two sweeps were the same. Each one's edge lies at its trigger position, at
  most 0.13 points off at 0.5 ns a sample, as in frames of one sweep. The trigger level set 34 times meanwhile: 2241
  sweeps in 66 frames, all with an edge at the trigger. Firmware 1228-2036 gave the same.
- A frame of one sweep takes the AI-64 7.9 ms over USB (1024 points of 10,240 samples, four inputs); of 1800 with and without
  crossings none took more than 24.1. Through an ssh tunnel some take 40 ms more: that is the tunnel.

## 11.38 HBCKC at 32 MHz from an I²C clock generator (in use since 2026-12-29)

- **Why:** the original CPU card drives HBCKC with 32 MHz [measured by the user, 2026-12-26], the adapter with 16. HBCKC clocks
  both MTC428s and, through the fitted 0 Ω link S6502, the buffer memory and the MNX427s [schematic]. A 16-bit read takes
  1002 ns = 16 periods of HBCKC (§11.13), so it should come down to about 680 ns, and the transfer may take half the time
  [calculated].
- **BCK stays at 16 MHz.** The main board divides it by two for the PCD8584 (12 MHz at most), and U11 and U12 run from it.
- **HBCKC and the strobes must come from one source.** On the original both come from one PLL, and the strobes change just after
  an edge of HBCKC. Ours come out of U11 and U10, 22 ns after BCK's edge [simulated, typical]. At 32 MHz that is most of a period,
  so HBCKC's place against BCK has to be set and tried out.

**The chip:** a Si5351A at 0x60 on I2C2, on an Adafruit 2045 breakout (25 MHz crystal). `sw/board/clkgen.c` runs its PLL at
800 MHz and divides that for CLK1 (BCK) and CLK2 (HBCKC); CLK0 is off. HBCKC's delay after BCK goes in steps of 0.3125 ns through a whole
period.

| `clock` | 16 | 20 | 32 | 33 | 36 | 38 | 40 |
|---|---|---|---|---|---|---|---|
| HBCKC, MHz | 16 | 20 | 32 | 33.33 | 36.36 | 38.10 | 40 |
| BCK, MHz | 16 | 20 | 16 | 16.67 | 18.18 | 19.05 | 20 |

BCK is never below 16 MHz: U12's 64 periods have to end a silent access before the GPMC's own time-out (5.11 µs). Above 32 MHz
the parts run faster than LeCroy ran them.

**Wiring** (rev D; U18 and U23 are on the bottom side):

| Breakout | Adapter |
|---|---|
| VIN | U23 pin 8 or P9_3/4 (BBB 3.3 V). **Not 5 V:** the breakout's I²C pull-ups may go to VIN, and the BBB's pins take 3.3 V only |
| GND | U23 pin 4 or P9_1/2, and a ground next to the clock wires at U18 pin 7 |
| SDA, SCL | U23 pins 5, 6, or P9_20, P9_19 |
| CLK1 | U18 pin 1, lifted off its pad (X1 stays, unused) |
| CLK2 | U18 pin 5, lifted off its pad |

**Commands** (`clock`, also over the command port):

- `ad init` looks for the chip first and sets it: as saved in `/sd/clock.cfg`, else 32 MHz with 3.125 ns
  (`CLKGEN_DEF_MHZ`; up to fw 1229-1345 it was 16 MHz with 0 ns). If the chip does not lock, or a setting is saved and the chip does not answer, the bus stays off: without BCK a bus
  cycle never ends and the BBB hangs. Then it proves BCK.
- **The proof** (`adapter_silent_cycle()`, every `ad init`, with X1 too): one write cycle to page 0, where nothing answers, with
  CS0 and WE as GPIOs and BUSY read as an input. With BCK, U12 ends it after 64 periods; without, BUSY stays up, the bus is
  let go after 20 µs and stays off. The CPU never waits for the bus. The first version read through the GPMC with its
  time-out on, and the BBB hung (fw 1229-1146). The cause is not known: BCK was not measured then.
- **`rtems_counter` keeps no time on this BSP:** it goes up by one a call (`bsps/shared/dev/cpucounter/cpucounterread.c`), so a
  delay by it is longer than asked for. Fw 1229-1200 timed the proof with it: "17 ns" were 17 polls, and its limit was 20,000
  polls. Since fw 1229-1345 the proof uses the system clock.
- `clock` shows the setting and BCK measured by the length of such a read (64 BCK).
- `clock <MHz> [<ns after BCK>]` sets both. Without the ns it takes the rate's own, the middle of the good range: 51.25 ns at
  16 MHz, 3.125 at 32, 3.75 at 40; the other rates' are not measured. The clocks end with a whole cycle and stand still for some 15 ms.
- `clock test [<passes>]` writes and reads back registers of the MNX427s, the MTC428 and the MAM424s and 4096 words of each
  channel's buffer memory, and transfers one record again and again. It works with X1 as well.
- `clock scan [<MHz> [<step ns>]]` does that at every delay (32 MHz, 1.25 ns). After a bad one it goes back to the good clock,
  with `lc584 init` if the board does not work there any more. At the end it sets the middle of the widest good run and tests it
  20 times. It never writes to the front ends or to the calibrator latch, whose bit 0 switches the supply off, at a clock under test.
- `clock save` keeps the setting for the next start, `clock forget` deletes it.

**Order of the first run:**

1. Firmware on the scope, nothing changed: `clock test` at X1's 16 MHz. It has to be good.
2. The breakout's four supply and I²C wires only. `i2c scan` has to show 60. `clock 32`, then CLK1 (16 MHz) and CLK2 (32 MHz) with
   a probe, and VIN's regulator output at 3.0 V or more.
3. Power off, U18's two pins lifted and wired. After power-on the start commands run as always; `clock 20` has to measure 20 MHz.
   16 would be X1.
4. Screen stopped, `clock 16`, `clock scan 32`. The time of a read shows whether CLK2 arrives: it has to fall from about 1000 ns.
5. `clock save`, then the tools' tests and the screen.

Until the firmware sets it, a blank chip may put its crystal's 25 MHz on all outputs: the reset values of its registers say so
[AN619, not measured]. The main board is in reset then.

**On the scope, 2026-12-29** (fw 1229-1200, `clock scan`, 1.25 ns steps, two passes a delay, **no probe on the clock lines**):

| BCK/HBCKC, MHz | A buffer read | Good delays | Bad delays |
|---|---|---|---|
| 16/16 | 884 ns (834 to 1003 with the delay) | 42.5 to 58.75 ns; 0 and 1.25 ns alone | 2.5 to 41.25 and 60 to 61.25 ns: MAM424 registers |
| 16/32, two scans | 700 ns | 28.75 (= −2.2) to 8.75 ns | 10 to 12.5 ns: MNX427 registers; 13.75 to 16.25 ns: records; 17.5 to 26.25 ns: MAM424 registers; 27.5 ns: one wrong record in one of the scans |
| 20/40, two scans | 612 ns | 23.75 (= −1.25) to 8.75 ns, and 13.75 ns alone | 10 to 12.5 ns: MNX427 registers; 15 to 22.5 ns: MAM424 registers |

- **In use: 32 MHz with 3.125 ns**, the middle, saved on the card (`32 10`). 900 passes at 2.5 ns, 250 at 3.125 ns and 450 at 40 MHz with
  3.75 ns were good. The BBB and the acquisition board start with it by themselves (`lc-adapterd`), also
  from cold, at the first try (2026-12-29).
- **A probe moves the limits.** With one each on J1 C14 and B31 the scan at 32 MHz was bad from 22.5 to 25 ns only, and its middle,
  8.75 ns, is the last good delay without them. Scan without probes. The probes load U18's outputs, not the breakout's wires, so 10 to
  15 pF from B31 to ground may widen the range [not tried].
- **A wrong MAM424 register** has its two bytes changed over; there was never a bus error.
- **16 MHz with 0 ns, the setting without `/sd/clock.cfg` up to fw 1229-1345, was no good default:** it stands alone between bad delays. The first
  `lc584 init` with it found none of the 32 MAM424s (status 00).
- C14 and B31, both at 16 MHz and about 4 V: HBCKC rises some 3 ns before BCK at 0 ns and 2 ns after it at 3.125 ns [measured by the user],
  so U18's extra gate takes about 7 ns and not the 5 the driver counts with.
- The chip's outputs are at 8 mA, the strongest setting.
- **Without a saved setting** fw 1229-1811 starts at 32 MHz with 3.125 ns, also when the chip was left at 16 MHz [checked: `clock forget`,
  `clock 16`, `reboot`]. The proof's cycle by hand takes 3.6 to 4.2 µs at BCK 16 MHz, 3.25 at 20.
- **Sweeps a second** (`tools/burst584.py`, bursts of 20 ms, no drawing; 16 MHz from §11.37, fw 1228-1920). All its checks were good
  at 32 and at 40 MHz, live acquisition with them:

  | ns a sample | Samples a point | Points | CAL, Hz | Inputs | 16 MHz | 32 MHz | 40 MHz |
  |---|---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 1 | 3349 | 4070 | 4468 |
  | 0.5 | 1 | 104 | 100,000 | 4 | 1493 | 1920 | 2007 |
  | 0.5 | 1 | 104 | 5,000 | 1 | 2292 | 2392 | 2952 |
  | 0.5 | 1 | 104 | 5,000 | 4 | 1255 | 1515 | 1727 |
  | 0.5 | 1 | 1024 | 1,000,000 | 1 | 684 | 944 | 1002 |
  | 0.5 | 1 | 1024 | 1,000,000 | 4 | 202 | 284 | 313 |
  | 10 | 1 | 1072 | 20,000 | 4 | 193 | 267 | 300 |
  | 0.5 | 10 | 1072 | 100,000 | 1 | 314 | 505 | 581 |
  | 10 | 10 | 1072 | 2,000 | 4 | 141 | 202 | 234 |

- With 32 MHz a burst often ends after 14 to 18 ms and not 20: the time it counts for reading (160 ns a sample, 1 µs a point, §11.37)
  is that of 16 MHz. It stays so: a version that learned the real time (fw 1229-1846, not kept) filled the 20 ms and took no more sweeps
  a second (−0.2 % on average, single cases −6 to +6), only fewer frames.
- Not measured: a transfer by itself, and the PCD8584 with BCK at 20 MHz.
- **The CAL BNC's square wave is 35 ppm slow since then** [measured 2027-01-01, `tools/record584.py`: where the edges of 10 kHz are 1 s after the trigger].
  Until 2026-12-28 it was within 2 ppm of the sampling clock, by the periods in `tools/seq584.py`. The sampling clock has not changed: two generators agree
  with it within 1 ppm (§11.57, docs/23 §6). So the 8 MHz that the MTB411 divides for it seem to be BCK / 2, and BCK now comes from the breakout's crystal
  [inferred]. It does no harm: 10 kHz are 9999.65 Hz. Tests that compare long records with it measure the difference first (`cal_clock()`).

**Checked on the PC:** all delays of all rates against a simulated chip (frequencies and edges worked out from the registers,
no change under running outputs, outputs off after a failure), the bus test with wrong bits and bus errors in the simulated board,
and the adapter's netlist with BCK at 20 MHz (`sim.py`, three delay corners).

## 11.39 Several words an instruction, and a shorter pause (2026-12-29)

- **Why:** at 32 MHz a buffer read still takes some 700 ns (§11.38), and a sweep of four inputs and 1024 points is 4096 of them.
- **The pause alone changes nothing.** With 150, 120 and 100 ns between two cycles single reads take 691 ns each [measured]: the
  processor's own way from one read to the next is longer than that.
- **Several words an instruction** (LDR, LDM of 2, 4 or 8 registers) leave the processor out. The GPMC makes a cycle of each word,
  in the order of the addresses, and keeps the pause between them (TRM 7.1.2.3.8.3.7.2). ns a word [measured, `ad words`, 32 MHz,
  81,920 words each, none wrong]:

  | Words an instruction | Pause 150 ns | 120 ns | 100 ns |
  |---|---|---|---|
  | 1 | 691 | 691 | 691 |
  | 2 | 659 | 659 | 627 |
  | 4 | 633 | 633 | 596 |
  | 8 | 633 | 632 | 589 |
  | 16 | 632 | 632 | 585 |

  120 ns gives no more than 150: U11 starts each cycle at an edge of BCK (62.5 ns) [likely, not measured].
- **How short the pause may be** cannot be seen on the scope. When it is too short, U7/U8 drive BD while the board still does, and the data
  stay right. By the netlist (`sim.py`'s models, reads and writes in random order and phase, chips at 0.5, 1 and 1.6 times their typical
  delay) [simulated]:

  | Pause | Board off BD 20 ns after the strobes | 40 ns after |
  |---|---|---|
  | 100, 120 ns | no overlap | no overlap |
  | 80, 90 ns | no overlap | overlap with slow chips |
  | 70 ns | overlap with slow chips | overlap with typical chips |
  | 60 ns | overlap with slow chips | overlap |

  The main board's 74ABT245s let go within some 7 ns, but the time of the logic before them is not known **[verify: BD and _BDS with a
  probe]**. So 100 ns, and not the 80 that may do.
- **In use since fw 1229-1856:** 100 ns, and `bus_read16_burst()` in `lc584_buf_read()`, so for records and traces read sample by sample. It
  takes as many words, up to 16, as the address and the rest allow. Traces that skip samples, registers and the other models still read
  one word at a time (the LC584's traces by DMA since then, §11.40).
- `ad gap [<ns>]` shows or sets the pause (70 to 150 ns, until the next start), `ad words [<passes>]` measures the table above.
- **The clock's delay once more** (`clock scan 32`, no probes): good from 27.5 (= −3.75) to 8.75 ns; 27.5 was once bad in §11.38. 3.125 ns stays.
  A read in blocks takes 603 ns there, 700 before.
- **On the scope** (fw 1229-1856, 2026-12-29, `tools/burst584.py`): all checks good. Sweeps a second against fw 1229-1811, both at 32 MHz:

  | ns a sample | Samples a point | Points | CAL, Hz | Inputs | Before | Now |
  |---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 1 | 4070 | 4331 |
  | 0.5 | 1 | 104 | 100,000 | 4 | 1920 | 2148 |
  | 0.5 | 1 | 1024 | 1,000,000 | 1 | 944 | 941 |
  | 0.5 | 1 | 1024 | 1,000,000 | 4 | 284 | 318 |
  | 10 | 1 | 1072 | 20,000 | 1 | 854 | 922 |
  | 10 | 1 | 1072 | 20,000 | 4 | 267 | 303 |
  | 0.5 | 10 | 1072 | 100,000 | 4 | 221 | 220 |
  | 10 | 10 | 1072 | 2,000 | 4 | 202 | 205 |

  One run each; the same case differs by several per cent from run to run. The first case of the run (1 input, 2 MHz) gave 3205, against 4130 to
  4150 in two earlier runs that day and 3669 in a third [not looked into].

## 11.40 The samples by the DMA controller (2026-12-30)

- **Why:** §11.39's reads of several words an instruction only help where every sample is read. A trace that skips samples still took 691 ns
  each: the processor's own way from one read to the next.
- **How:** one channel of the AM335x's EDMA3 (`sw/board/edma.c`), started by hand, one transfer of n elements at a fixed distance on TPTC0.
  A sample is the high byte of its word (BD15..8), and that is the GPMC's even byte: elements of one byte come out packed, as signed
  codes. The first, stale word is read by the processor before (§11.18), the destination is uncached memory.
- **ns a sample** [measured, `ad dma`, 32 MHz, 100 ns pause, set-up included; bytes and words alike, none wrong]:

  | Samples | Which | Processor | DMA |
  |---|---|---|---|
  | 1024 | every one | 589 | 567 |
  | 1024 | every 2nd, every 10th | 691 | 567 |
  | 104 | every one | 598 | 586 |
  | 104 | every 2nd, every 10th | 697 | 586 |

  So the controller has its next read waiting before the last one ends, also for single bytes at a distance. 567 ns is 9 periods of BCK, and
  §11.39's netlist gives 558: what is left is the adapter's and the board's own time. The set-up costs 2 µs.
- **In use since fw 1229-1940:** `lc584_rec_read()`, so every trace and record of the LC584, by `bus_read_high()`: a page of 128 KB at a time,
  from 100 samples on when every one is read and from 20 when some are skipped; fewer, and all of the other models, by the processor.
  When the controller reports an error or 200 ms pass, the read is done again by the processor, and so are all after it until the
  next start. The processor waits for the transfer; it is not free for other work yet.
- `ad dma [<passes>]` measures the table above, `ad dma off` and `on` choose the way for traces. `lc584 rec` compares words with DMA on one
  record: 4000 points each of every 2nd, 7th, 10th and 100th sample, all the same. `clock test` and `clock scan` read half of their blocks by DMA.
- **The clock's delay with DMA** (`clock scan 32`): good from 27.5 (= −3.75) to 8.75 ns, as in §11.39.
- **Sweeps a second** on the scope, DMA off and on in turn, twice 0.7 s each (2026-12-30, bursts of 20 ms):

  | ns a sample | Samples a point | Points | Inputs | Processor | DMA |
  |---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 1 | 4377, 4532 | 3332, 4537 |
  | 0.5 | 1 | 104 | 4 | 2175, 2187 | 2196, 2269 |
  | 0.5 | 1 | 1024 | 1 | 1055, 1060 | 1020, 1031 |
  | 0.5 | 1 | 1024 | 4 | 317, 311 | 326, 325 |
  | 0.5 | 10 | 1072 | 1 | 505, 504 | 510, 554 |
  | 0.5 | 10 | 1072 | 4 | 192, 218 | 236, 250 |
  | 10 | 1 | 1072 | 1 | 928, 955 | 982, 929 |
  | 10 | 1 | 1072 | 4 | 309, 307 | 317, 322 |
  | 10 | 10 | 1072 | 1 | 418, 413 | 444, 443 |
  | 10 | 10 | 1072 | 4 | 202, 191 | 226, 226 |

  Four inputs with skipped samples gain some 15 %, four with every sample 2 to 4 %, one input with every sample nothing that stands out from
  the runs' own differences. The 3332 is one slow run early in the test; §11.39 had one too (3205), without DMA [not looked into].
  `tools/burst584.py`: all checks good.
