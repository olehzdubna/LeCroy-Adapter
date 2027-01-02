# Bring-up of the rev D board, December 2026

A diary of 12 to 20 December 2026: the adapter in the 9314, then in the LC584, up to real signals on the screen. What it found about the chips is in
`docs/chips/lc584/`, how the functions work today in `docs/lc584/`. Where two sections disagree the later one is right.

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.1 In the 9314 (the "9304" of docs/18)
- **Assembly faults found and fixed by the user:** three shorted address pins, and an open RN2 joint on BCK. With
  BCK missing at J1 c14, everything answered except the DACs. The MCL404 is clocked by BCK, so it never refreshed
  its sample-and-holds: writes were acknowledged and had no effect, and the zeros drifted.
- **R15 must stay off** in the 9314 (B31 = VCT). It goes back on for the LC584.
- **Works:**
  - the 4 µs time-out: unanswered cycles take about 5–6 µs each, firmware included, with the GPMC time-out off;
  - `id` (9304 class 0) and `init9304` with the saved calibration;
  - memory sizing (65,536 points per channel);
  - DAC offsets (±2 div ≈ ±50 counts);
  - the relays on all four channels, the front panel, and the DS3231 and EEPROM on the board;
  - bus throughput: 563 ns per 16-bit read, 938 ns per 8-bit read.
- **`_BWT1` delay select:** before the BCK repair, MTB411 reads with WAIT read `ff` at 1 BCK and correctly at 2 or
  3 BCK. Since the repair, memory sizing passes only at 3 BCK, matching the rev C bodge. Use 3 BCK on this
  instrument.
- **Open:**
  - With BCK at the main board, MTB411 reads are only stable around 600 ns into the cycle. Rev C was stable from
    320 ns (docs/16 §3.3a).
  - 3 BCK makes it worse than 1 BCK.
  - `acq` fails ("EA unreadable"), because `m93xx_mtb_read()` samples at 400 ns.
  - Short pulses were seen on J1 b13–b15 (BA9–BA7) during a read loop. Not yet placed against `_BAS`.

## 11.2 In the LC584 (R15 refitted)
- **R15 is required:** with B31 open, nothing in the register window answered. The MTC428 needs HBCKC.
- **Bit-serial reads answer:**

  | Device | Read |
  |---|---|
  | straps (0x3440_5000) | 00 |
  | DIP switch (0x3440_6000) | 02 |
  | overload word (0x3440_4000) | 80ff |
  | MST429A status (0x3440_1000) | 00 |
  | ADC end of conversion (0x3440_2000) | 1 |

- **PP1 = 1 (PP2 = 0) selects the register window**; PP2 alone, or neither, leaves it silent.
- **MTC428 (0x2349_0000):**
  - 8-bit on BD15..8: 16-bit reads give ff in the low byte. Odd registers read through BA0F.
  - +06 = 0x1d. Its high nibble 1 marks the later programming, for which the firmware's board detect writes 0x0A to
    +08 and reads it back instead of checking +07 = 0x96 (docs/02).
  - +08 reads back 0x0A and 0x05; +07 reads 00.
- **MCG426:** status (0x2344_0000) = 0x12.
- **PCD8584** (0x2341_0600, bus 6): the own-address register reads back 0x55 and 0x2A.
- **ID EEPROM** (bus 6, device 0x50), page 0: "9614", then "9614-3 E", with bytes 19 0a d1 07 (probably
  25-10-2001). So this is a 9614-3 acquisition board, rev E.
- **Front panel (J2):** answers version 0c, the same protocol as the 93xx panels.
- **`model_detect()`** now follows this: the 93xx probes first, then the LC584 check with PP1 = 1. The 0x0A write
  test runs only if PP1 gates the MTC428's answer, and the old value is restored. Host test `test_identify_lc584`.
- **MCG426 write/read (docs/14 §7 step 4):** control +1 (odd, BA0F) takes 30 and 08; divider +2 takes 55 and aa.
  Both were restored to 00.
- **Buffer window: PP1 = 1 and PP2 = 1.** PP = 00, 10 and 01 leave 0x2800_0000 silent.
  - All four channels (0x2800_0000 + ch × 0x80_0000) pass the firmware's 0x0000/5500/AA00/FF00 test.
  - Each channel holds its own data, at +0x10 and at +0x100000.
  - Data is in the high byte; the low byte reads 00.
  - A 16-bit read takes 955 ns with WAIT (2.1 MB/s); an 8-bit register read takes 1063 ns.
- **Buffer reads return the previous access's word:**
  - A read gives the word fetched by the previous read; after a write it gives the written word.
  - A second read of the same address is right, and a sequential block is shifted by one.
  - It is the MTC428's read latch, not adapter timing. With fixed sampling, nothing drives the bus before about
    500 ns, and at 600 ns the same shifted data comes back as with WAIT.
  - So a driver reads once more than it needs and drops the first word, or reads a random address twice.
- The original CPU board drives HBCKC with 32 MHz (measured 2026-12-26, §11.38).

## 11.3 First acquisition in the LC584 (2026-12-13)
- **Every chip in the register window is a byte port on BD15..8.**
  - A 16- or 32-bit register is 2 or 4 byte registers, most significant byte at the lower address.
  - A 16-bit write stores its upper byte only: `wh 1234` to a MAM424 SA reads back `1200`. Two byte writes store
    both: `12` to +0 and `56` to +1 read back `12 56`.
  - `_BUD`, `_BLD` and `_BDS` have no receiver on the acquisition board (docs/hw_notes.md). On the original CPU
    board the bus sizer splits a word access into byte cycles. Here the driver does it (`m93xx_write_be()`).
- **MAM424:** all 32 answer (4 channels × 4 paths × chips a and b).
  - SA and MD keep 15 bits: BE EF DE AD written to +0..+3 reads back 3e ef 5e ad.
  - The write-all address 0x2301_F300 + 0x20 × chip reaches the 16 chips of that letter. Checked by writing SA
    through it and reading every position.
- **MNX427:** byte registers; an odd address repeats the even byte. The Format test (ff 55 aa 00) passes on all
  four. Min (+8) and Max (+A) are results, as signed codes; they read 00 until a transfer has run.
- **MTB411A** (CD keeps bit 7). Its registers read with the normal WAIT cycle, unlike the MTB411 of the 9314 (§11.1).
  Status 0e idle, fa while it runs without a trigger.
- **MCG426:** status 12 idle, so the base period is 250 ps (S2EDGE = 1); 1b while it runs.
- **Overload word (0x3440_4000):** the high byte reads 80. The low byte is no status. It read ff, 60, 12, 0a, df
  and 09 in one session, and it changes with the serial frames sent before the read (§11.4). It reads ff after
  `_RESET`, which is where the firmware takes its "HSY fitted" bit 7 from.
- **Acquisition of 10,000 samples per channel at 100 MS/s**, stopped by software after 50 ms, no trigger. The
  sequence is docs/04 §6.

  | Item | Value |
  |---|---|
  | ring the MAMs record into | 160 blocks of 64 samples |
  | MTB411 PE / PO | 78 / 78 |
  | MAM EA while running | counts round the ring (0x78, then 0x99) |
  | stop block (EA) | 0x54, the same on all 16 paths |
  | readout start block / samples skipped | 0x56 / 13 |
  | MTC428 busy flag | clear at the first read after each command, and 2 ms after the count of 10,000 |
  | MTC428 BUFF add after the transfer | 0x4E20 = 2 × 10,000 |
  | buffer words changed | exactly 10,000 per channel, from word 0 |
  | MAM EA after the transfer | 0x52 = 0x56 + (13 + 10,000) / 64, modulo the ring |

- **Data:** the ADC code is in the high byte, signed (the MNX427 minimum and maximum only fit the data as
  signed numbers). The low byte reads 00.
  - Nothing sets up the front end or the digitizer trims yet, so there is no signal.
  - Each channel shows its four interleaved ADCs at four fixed levels, for example channel A: 09 e8 fd ef, repeating
    with ±1 count of noise.
- **Software:** the run above was driven write by write from a host script (`tools/lc584_proto/`). `lc584_init()`
  and `lc584_acq()` in `sw/model/lc584.c` send the same writes. Host tests `test_lc584_init` and `test_lc584_acq`
  run them against a model of the chips in `sw/host/mock9304.c`. Shell: `lc584 init`, `lc584 acq [n] [dump]`.
- **The C version on the instrument (firmware 1213-1359, the same day):**
  - `lc584 init` passes after `_RESET`. MAM status reads 08 there (type bit set), and the overload word 80ff again.
  - Records of 64, 1,000, 10,000, 40,000 and 100,000 samples. The last two need several transfer counts.
  - Each time exactly N words change per channel: markers in the 16 words after the record stay.
  - The MNX427 minimum and maximum equal those of the buffer contents on all four channels.
  - The stop block differs from run to run (77, 97, 34, 127, 62, 154 of 160). The four ADC levels come out in the
    same order every time, so the record always starts on the same ADC.
  - Moving the trigger point by 1, 2 and 3 samples (skip 12, 11, 10 instead of 13) rotates that order by 1, 2 and
    3 places. The skip count is exact to the sample.
- **Open:** the trigger. The front ends and the digitizer trims are in §11.4.

## 11.4 Front ends, digitizer trims and the calibration square wave in the LC584 (2026-12-13)
- **Result:** the internal calibration square wave shows in the records of all four channels.
  - At 4.7 MHz and 100 MS/s: 100 to 120 counts peak to peak with flat tops. The four ADCs of a channel agree
    within 1 to 3.5 counts on the top and on the base.
  - Log: `tools/lc584_proto/stageC_2026-12-13.txt`. Chip notes: docs/chips/lc584/ (front_end, precision_dac,
    ham435_digitizer, ad9850, calosc_beep).
  - The four records, the first 1.3 µs of each:

    ![The calibration square wave, 4.7 MHz, in all four records at 100 MS/s](../img/lc584_cal_square_wave.png)
- **Which frame reaches which record** (HSY path word EDEEF5F6, digitizerInSel 66):

  | Front-end frame | Gain, offset DAC | Routing bit used | Record |
  |---|---|---|---|
  | 0 (0x3441_0000) | A/B (0x3441_B000) address 1, 2 | out0 | channel 1 |
  | 1 (0x3441_1000) | A/B address 5, 6 | out2 | channel 3 |
  | 2 (0x3441_2000) | C/D (0x3441_B400) address 1, 2 | out0 | channel 2 |
  | 3 (0x3441_3000) | C/D address 5, 6 | out2 | channel 4 |

  - Digitizer trim frame k (0x3440_8000 + k × 0x1000) belongs to record channel k + 1.
  - The channel 1 BNC is on frame 0 (§11.5). The other three BNCs are open.
- **Digitizer trims** (80 bits per channel: gain and offset of the four ADCs, 10 bits each):
  - With every field at 0x200 the four ADC levels of a channel come together. Channel 1 went from 9, −24, −4, −17
    to 1.1, 0.9, 1.5, 0.4.
  - Offset: −31.3 counts at 0x000, +31.6 at 0x3FF, so 0.062 counts per step. The size fits the nominal curve of
    docs/03 §1.1; the sign in the raw record is the opposite.
  - Gain: ×0.84 at 0x000, ×0.91 at 0x100, ×1.11 at 0x300, ×1.21 at 0x3FF, measured on a level of −16 counts.
  - The fields a, b, c, d move sample 3, 0, 1, 2 of every four in an `lc584 acq` record. So the ADCs sample in
    the order a, b, c, d.
  - Delays: all 16 set to 90, the nominal middle. No effect is visible at 100 MS/s.
- **Front-end word** (24 bits; bit map in front_end.md §3.1):
  - After `_RESET` the latches hold 0 and the hybrid outputs are off: the offset DAC doesn't reach the record.
  - Normal word: 0x107600 (frames 0, 2) and 0x407600 (frames 1, 3): 1 MΩ path, DC, ÷1, ×1, full bandwidth.
  - Calibration position: 0x107402 / 0x407402 (amplifier clamped, 1 MΩ path bit off). The relay order of
    front_end.md §3.2 was used both ways on all four, with no fault.
  - The 50 Ω bit (ctrl8) was never set. It stays off until an overload watch runs.
- **Front-end DACs:**
  - Offset: −0.0228 counts per step in the normal position and +0.0227 in the calibration position. The sign
    changes with the position.
  - Gain: a higher code gives more gain. The calibrator pedestal (below) was 34 counts at code 0x0000, 45 at
    0x1000, 75 at 0x1800 and 128 at 0x2000.
  - Init values: gain 0x1000, offset 0x1FFF.
- **Calibration signal:**
  - CALOSC_BEEP (0x2346_0000) bit 4 switches it on. Every record then rises by 36 to 45 counts, with no edges.
  - The source of the edges is the AD9850 DDS at 0x3441_BC00. It holds no frequency after `_RESET`.
  - After the load of the tuning word for 1 MHz the rising edges are exactly 100.000 samples apart.
  - The signal is AC-coupled with a time constant of about 0.9 µs. The tops droop at 1 MHz and are flat from
    about 5 MHz. The original firmware runs it at 31.25 MHz (ad9850.md §5); that works too.
  - It reaches the ADCs in every relay state: the 1 MΩ attenuator (÷1, ÷10, ÷100) and AC or DC coupling change
    nothing. With the 1 MΩ path bit off it is about 6 % larger. With the front-end outputs off it is gone.
  - So it enters inside the front end, after the input relays. The exact point is open.
  - The other bits of the latch (7..5, 3, 1), the MTB411 DV divider and DAC E addresses 1 and 2 don't change the
    records. Bit 0 (power shut-down) was never written.
- **DDS load** (three write frames, as the firmware does it):
  1. 1 bit of 0, strobe before and after;
  2. 8 bits of 0, strobe after;
  3. 40 bits: the tuning word with bit 0 first, then a zero control byte; strobe after and end of frame.
  - Tuning word = (2³² − 1) × f / 125 MHz, rounded down: 0x020C49BA for 1 MHz, 0x09A02752 for 4.7 MHz,
    0x3FFFFFFF for 31.25 MHz.
- **Centring:** in the calibration position the offset DACs that centre the square wave were 0x14E5, 0x10AE, 0x136F
  and 0x1604 (frames 0 to 3).

  | Record | Front-end frame | Top | Base | Peak to peak |
  |---|---|---|---|---|
  | channel 1 | 0 | 56.4 | −63.8 | 120.2 |
  | channel 2 | 2 | 45.0 | −54.9 | 99.9 |
  | channel 3 | 1 | 50.0 | −54.2 | 104.3 |
  | channel 4 | 3 | 47.0 | −62.7 | 109.6 |

  - With no signal and all trims at the init values the records sit at −5.8, 0.4, 17.7 and −12.4 counts.
- **Firmware 1213-1359 can't address 0x3441_B400, B800 and BC00:** its serial routine latched BA16..12 only. The
  prototype sends those frames bit by bit through `ad ctrl` (`ser_raw()` in `tools/lc584_proto/lc.py`). Fixed in
  `sw/bus/bus.c` (BA16..10), in firmware from 1213-1458 (§11.5).
- **Software** (`sw/model/lc584.c`; on the adapter as firmware 1213-1458, §11.5, and 1213-1523, §11.6):
  - `lc584_init()` now ends with: calibrator off, trims 0x200, delays 90, gain 0x1000, offset 0x1FFF, normal words.
  - `lc584_fe_set()` writes a front-end word with the relay order; it refuses the 50 Ω bit.
  - `lc584_dac()`, `lc584_di_trim()`, `lc584_di_delay()`.
  - `lc584_calosc()` refuses bit 0. `lc584_nco_load()`; `lc584_cal(hz)` sets bit 4 and loads the DDS, 0 = off
    (the order: §11.5).
  - Shell:

    | Command | Action |
    |---|---|
    | `lc584 cal <Hz>` or `off` | square wave on at that frequency (up to 31,250,000), or off |
    | `lc584 calosc <byte>` | the calibrator latch |
    | `lc584 fe` | print the four words and the latch |
    | `lc584 fe <0..3> normal`, `cal` or `<hex word>` | set one front end |
    | `lc584 gain <0..3> <code>`, `lc584 offset <0..3> <code>` | front-end DACs |
    | `lc584 dac <0..2> <1..8> <code>` | any DAC channel: 0 = A/B, 1 = C/D, 2 = E |
    | `lc584 trim <1..4> <gain> <offset>` | digitizer trims of one channel (or eight codes) |
    | `lc584 delay <1..4> <0..3> <byte>` | one digitizer delay |

  - Host tests: `test_lc584_init` checks the end state; `test_lc584_cal` checks the frame sequences, the DDS load
    and the refusals, against models of the DDS, the DACs and the latch in `sw/host/mock9304.c`.
- **Open:**
  - the BNCs of the four channels (found since: §11.5 to §11.8);
  - the bandwidth limit with a fast edge;
  - the trigger, other sample rates and interleaving;
  - the overload inputs: OVFEOR reads all ones.

## 11.5 Firmware 1213-1458 and a signal on the channel 1 BNC of the LC584 (2026-12-13)
- **Firmware 1213-1458** (the software of §11.4) runs on the adapter. `lc584 init` passes.
  - The serial address fix works. `lc584 offset <k> 1bff` moves one record and leaves the others:

    | Front end k | DAC | Record that moves | By (counts) |
    |---|---|---|---|
    | 2 | C/D (0x3441_B400) | channel 2 | +19.3 |
    | 3 | C/D | channel 4 | +21.5 |
    | 1 | A/B | channel 3 | +19.9 |

  - `lc584 trim 2 200 180` moves record channel 2 by −7.8 counts. `lc584 delay` returns without error.
  - `lc584 fe 0 cal` and `lc584 fe 0 normal` run the relay order; the levels come back.
  - Not sent to the instrument: a calibrator byte with bit 0, and a front-end word with the 50 Ω bit. The host
    tests cover both refusals.
- **Signal:** a square wave of about 3 V and 1 kHz from a generator on the channel 1 BNC. Gain DAC 0x1000, offset
  DAC 0x1FFF, 100 MS/s.
- **Result: the channel 1 BNC is on front-end frame 0 and record channel 1, and the normal word connects it.**
  Records 2 to 4 don't change.

  | Word, frame 0 | Setting | Low | High | Step (counts) |
  |---|---|---|---|---|
  | 0x107600 | ÷1, DC | −6 | over range (+127) | – |
  | 0x107E00 | ÷10, DC | −5.81 | 101.69 | 107.50 |
  | 0x106E00 | ÷100, DC | −5.72 | 5.08 | 10.80 |
  | 0x146E00 | ÷100, ×2 | −11.75 | 10.59 | 22.35 |
  | 0x186E00 | ÷100, ×5 | −38.85 | 17.47 | 56.32 |
  | 0x107A00 | ÷10, AC | −59.62 | 48.29 | 107.91 |

  - Attenuator ÷10 to ÷100: 9.95. Gain steps: ×2 gives 2.07, ×5 gives 5.21.
  - Sensitivity at ÷1, ×1: about 2.8 mV per count, if the source gives 3.0 V. (About 3.0 to 3.3 mV with the
    scale of §11.8.)
  - Gain DAC at ÷100: 8.23, 10.79, 18.31 and 29.67 counts at codes 0x0800, 0x1000, 0x1800 and 0x2000.
  - AC coupling centres the square wave on the idle level (mean −5.74).
  - Offset DAC 0x2833 at ÷10: low −53.62, high 53.92. That is −0.0228 counts per step, as at ÷1.
  - Calibration position: the BNC signal is gone from the record. The normal word brings it back.
  - A record of 100,000 samples reads in 0.7 s. Low time 500.73 µs; high for 49.92 % of the record.
  - The 200 MHz and 25 MHz limits show no difference: the edges of this source take several µs.
  - Details: front_end.md §3.4, precision_dac.md §6.
- **The DDS needs calibrator bit 4 before its word.** `lc584 cal` of 1213-1458 loads the word first and sets the
  bit after it. After a pause with the bit clear the records then show the DC level and no edges.

  | Test | Records |
  |---|---|
  | bit clear for 0.1 s or 0.2 s, set again, no new load | square wave (3 of 3 each) |
  | bit clear for 0.3 s | square wave in 1 of 3 |
  | bit clear for 0.5 s to 20 s | DC level only |
  | bit clear for 5 s, word loaded, bit set | DC level only |
  | bit clear for 3 s, bit set, word loaded 0.4 ms to 300 ms later | square wave (3 of 3 each) |

  - So the DDS loses its word about 0.3 s after the bit is cleared, and takes no word while it is in that state.
  - An acquisition, a front-end frame or a register read with the bit clear has no part in it.
  - What the bit switches at the DDS is open (calosc_beep.md §5).
  - Fixed in `lc584_cal()`: bit 4, 10 ms wait if it was clear, then the word. The mock's DDS takes nothing with
    the bit clear, so the host tests fail with the old order. On the adapter as firmware 1213-1523 (§11.6).
  - With 1213-1458: `lc584 calosc 10` first, then `lc584 cal <Hz>`.
- **Left on the instrument:** front end 0 at ÷10 DC (0x107E00), because 3 V is over range at ÷1; the other three
  at the normal word; calibrator off.
- **Open:** the bandwidth limit with a fast edge (the other BNCs: §11.6 to §11.8);
  calibrated gain and offset.

## 11.6 Firmware 1213-1523 and the CAL BNC on the channel 2 BNC of the LC584 (2026-12-13)
- **Firmware 1213-1523** (the `lc584_cal()` order of §11.5) runs on the adapter. `lc584 init` passes.
- **`lc584 cal` gives the square wave after a pause.** Front ends 1 and 3 in the normal position, no BNC signal:

  | Step | Record 3 | Record 4 |
  |---|---|---|
  | first `lc584 cal 4700000` after `_RESET` | −20..127 | −58..118 |
  | `lc584 cal off` | 14..21 | −17..−8 |
  | off for 3 s, then `lc584 cal 10000000` | 0..115 | −26..83 |
  | off for 10 s, then `lc584 cal 4700000` | −17..127 | −62..118 |

- **Signal:** a cable from the CAL BNC to the channel 2 BNC. The 3 V square wave stays on channel 1.
- **Result: the channel 2 BNC is on front-end frame 1.** Its samples are in the buffer at 0x2900_0000, which our
  software calls record channel 3 (§11.4). Record channel 2 shows nothing.
  - So frames 0 and 1 are the BNCs of channels 1 and 2. Frame 2 is channel 3 (§11.7) and frame 3 is
    channel 4 (§11.8).
  - The record numbers 2 and 3 of our software are swapped against the BNC numbers (channel 3: §11.7).
- **The CAL BNC square wave comes from the MTB411 divider DV (+0x2C), not from the DDS.** Calibrator latch 0x00,
  amplitude code 0x3FFF, front end 1 at ÷10 (0x407E00), records of 100,000 samples at 100 MS/s:

  | DV | Period, samples | Frequency |
  |---|---|---|
  | 0x3E | one edge in the record | 500 Hz [inferred] |
  | 0x3A | 100,000 | 1 kHz |
  | 0x38 | 50,000 | 2 kHz |
  | 0x2E | 20,000 | 5 kHz |
  | 0x2A | 10,000 | 10 kHz |
  | 0x28 | 5,000 | 20 kHz |
  | 0x1E | 2,000 | 50 kHz |
  | 0x1A | 1,000 | 100 kHz |
  | 0x18 | 500 | 200 kHz |
  | 0x0E | 200 | 500 kHz |
  | 0x0A | 100 | 1 MHz |
  | 0x08 | 50 | 2 MHz |
  | 0x00 | 12.5 | 8 MHz |

  - Every period is a whole number of samples (12.5 at DV = 0).
  - **The square wave is locked to the sample clock.** Ten records each at 8 MHz and at 2 MHz: in 15 of the 20
    the phase of the square wave falls on one point of the sample grid, within 1.5°. A free source would give
    any phase. Inside one record the phase moves by less than 0.5°.
  - Which clock DV divides was open here. The 9374 manual gives BCK, the 16 MHz bus clock; here BCK comes from X1 on
    the adapter. DV = 0 would be BCK ÷ 2. But then the sample clock would be locked to BCK as well.
    **Since 2027-01-01:** it is not locked. With BCK from the clock breakout the output is 35 ppm slow against the
    sample clock (§11.38), so DV seems to divide BCK ÷ 2 after all. The 15 records are not explained.
  - High for 50.00 % of the record. The step is 32 counts at every code (30 at 8 MHz).
  - `lc584 init` writes DV = 0, so the BNC gives 8 MHz after it. At 100 MS/s an alias of a higher frequency is
    not ruled out for this one code.
  - Bit 4 of the latch and the DDS are not needed.
- **Modes** (latch bits 7..5), with DV 0x3A and amplitude code 0x3FFF, bit 4 clear:

  | Code | Latch | Name in the firmware | At the BNC |
  |---|---|---|---|
  | 0 | 0x00 | square wave | 1 kHz square wave, low 17.7, high 49.7 counts |
  | 1 | 0x20 | 25 ns pulse | one pulse in the 1 ms record, 3 samples wide, up to the high level |
  | 2 | 0x40 | trigger out | low level (no trigger runs) |
  | 3 | 0x60 | ground level | low level |
  | 4 | 0x80 | vcc level | high level |
  | 5 | 0xA0 | test trigger | high level |
  | 6 | 0xC0 | trigger enable | high level |

  - The low level is the idle level of the record: 0 V.
- **Amplitude: DAC E address 1** (`lc584 dac 2 1 <code>`). High level above the low level, front end 1 at ÷10:

  | Code | 0x0000 to 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3800 | 0x3FFF |
  |---|---|---|---|---|---|---|---|
  | Counts | 0 | 3.80 | 7.88 | 11.81 | 15.98 | 23.75 | 31.92 |

  - 0.0039 counts per step above 0x2000. Codes below 0x2000 give no negative level.
  - The square wave and the "vcc level" have the same high level.
  - 0x3FFF is about 0.89 V into 1 MΩ, with the sensitivity of channel 1 (27.9 mV per count at ÷10, §11.5).
    The firmware's nominal value is +1 V. The user's second scope gives 1.00 V; the scale was 12 % off (§11.8).
  - After `_RESET` and `lc584 init` the BNC stays at 0 V in every mode: nothing writes this DAC.
  - So the frames to DAC E arrive. Address 2 at 0x0000, 0x2000 and 0x3FFF changes no record.
- **With bit 4 set and the DDS not loaded** the BNC signals shrink in the records:

  | Record | Bit 4 clear: low, high | Bit 4 set: low, high |
  |---|---|---|
  | channel 1 (3 V square wave, ÷10) | −5.6, 101.3 | 38.2, 102.1 |
  | channel 3 (CAL BNC, ÷10) | 17.7, 49.7 | 55.9, 69.3 |

  - The low levels rise by about 40 counts, as every idle level does (§11.4). The high levels rise less.
  - The cause is open. A BNC signal should be measured with the calibrator off.
- **Left on the instrument:** the CAL BNC gives a 1 kHz square wave of about 0.9 V (latch 0x00, DV 0x3A, DAC E
  address 1 = 0x3FFF, address 2 = 0x2000). Front ends 0, 1 and 2 at ÷10 DC, front end 3 at the normal word.
- **Open:** the record numbers in the software (channels 3 and 4: §11.7, §11.8); the clock that DV
  divides; a CAL BNC command in the firmware; the trigger modes of the BNC; the bandwidth limit, now with the
  25 ns pulse.

## 11.7 The CAL BNC on the channel 3 BNC, and the ripple on its signal (2026-12-13)

- **Signal:** the same cable, moved from the channel 2 BNC to the channel 3 BNC. CAL BNC as §11.6 left it: 1 kHz
  square wave, amplitude code 0x3FFF. 100000-sample records at 100 MS/s.
- **Result: the channel 3 BNC is on front-end frame 2. Its samples are in record channel 2.**
  - Record channel 2, front end 2 at ÷10: low 0.45, high 31.13, step 30.68 counts, high for 50.00 %.
  - Record channel 3 (the channel 2 BNC, now open): 16.8 to 18.4, no signal.
  - So frames 0, 1 and 2 are the BNCs of channels 1, 2 and 3, and the record numbers 2 and 3 of our software
    are swapped against the BNC numbers. Frame 3 is channel 4 (§11.8).
- **The level:** 30.68 counts on frame 2, 31.92 on frame 1 (§11.6), with both gain DACs at 0x1000.
  - With 27.9 mV per count (§11.5) that is 0.86 V and 0.89 V. This scale assumes that the source on channel 1
    gives 3.0 V. With 3.3 V the two values are 0.94 V and 0.98 V.
  - The user's second scope gives 1.00 V for this level. §11.8 has the scale that follows from it.
  - Nothing calibrates the gains or the amplitude DAC yet.
- **The edge:** the level is 0.88 counts above its final value 40 to 200 ns after the rising edge, 0.38 counts
  from 0.2 to 1 µs, and within 0.1 count after that.
- **A raw record looks rough, with or without a signal:**

  | Record | rms, level of each ADC taken out | Raw rms | Raw peak to peak | Levels of the four ADCs |
  |---|---|---|---|---|
  | channel 2, high level, ÷10 | 0.96 | 1.22 | 10 | 31.85, 31.29, 31.38, 29.87 |
  | channel 2, low level, ÷10 | 0.96 | 1.30 | 9 | 1.67, 0.35, 0.31, −0.77 |
  | channel 3, no signal, ÷10 | 0.85 | | 7 | |
  | channel 4, no signal, ÷1 | 0.88 | | 9 | |

  - The noise is about 1 count rms in every record. The four ADCs of a channel differ by 2 to 2.4 counts: the
    digitizer trims are at mid-scale (§11.4).
  - At ÷10 one count is about 28 mV. So a 0.9 V step shows a band about 170 mV wide (6 counts hold 99 % of the
    samples). This is the digitizer, not the signal.
- **Ripple on the CAL line: about 2.3 mV peak to peak at 32.06 kHz.** Front end 2 at ÷1 AC (0x107200, about
  2.8 mV per count), steady levels of the BNC (codes 3 and 4 of §11.6), spectra of 6 to 12 records averaged:

  | Line | 32 kHz | 64 kHz | 96 kHz | 128 kHz | 160 kHz | 192 kHz | 12.0 MHz | 40.0 MHz |
  |---|---|---|---|---|---|---|---|---|
  | Counts peak to peak | 0.44 | 0.27 | 0.17 | 0.11 | 0.07 | 0.05 | 0.19 | 0.10 |

  - One period of 32 kHz, averaged over a record: 0.81 counts peak to peak. The same figure for an open channel
    is 0.20 (noise).
  - **The same at every level:** high level with codes 0x3FFF, 0x3000 and 0x2000, and ground level. So it does
    not come from the amplitude DAC or its reference.
  - The same with DV = 0x3A, 0x2A and 0x00, and with DC coupling.
  - **Only in the channel with the cable:** the open channels 2 and 4 at ÷1 AC, in the same records, have 0.02
    counts at 32 kHz.
  - **The frequency is 32 000 Hz + 52 to 65 Hz** in four runs (from the phase step inside the records, the same
    from the fourth harmonic). 100 MHz ÷ 3125 would give 0 ± 5 Hz. So the line is not derived from the sample
    clock.
  - Nothing at the mains rate: the means of 12 records spread by 0.06 to 0.09 counts (below 0.3 mV).
  - **Shape** (12 harmonics fitted to one record): a pulse once per 31.2 µs. It rises in 2 to 5 µs (10 to
    90 %), falls back in about 10 µs and stays flat for the rest of the period. About 2 mV peak to peak.
  - **Another scope on the CAL signal shows more** (the user's reading): about 40 mV, period about 33 µs,
    triangular, with a rising front of 3 to 5 µs. So it is the same waveform, 20 times larger than at the
    channel 3 input. Most of it is then not between the centre pin and the shell of the BNC, but between the
    grounds of the two instruments or picked up by the probe [inferred]. Test: the probe tip on its own ground
    clip at the BNC shell.
  - The user checked it: the 40 mV was grounding noise of that measurement.
  - **Source: the colour CRT of the LC584** (the user, later the same day). With the CRT disabled the second
    scope shows no ripple at all on the CAL signal. So the 32 kHz is noise of the line deflection and the
    high-voltage circuit of the display, not of a supply regulator.
  - The 2 mV in our record follows the cable (§11.8).
  - **Our record with the CRT disabled: the line is gone** [measured]. Cable on the channel 2 BNC, front end 1
    at ÷1 AC, ground level (8 records) and high level (6 records) of the BNC:
    - 0.01 to 0.02 counts peak to peak at 32, 64, 96 and 128 kHz, the same as in the open channels. That is
      below 0.06 mV. Before: 0.44, 0.27, 0.17, 0.11 on the channel 3 BNC, 0.18, 0.19, 0.17, 0.16 on channel 4.
    - One period of 32 kHz, averaged: 0.19 counts, as in the open channels (0.20 and 0.22). Before: 0.81.
    - The lines at 12.0 and 40.0 MHz are still in the cable channel: 0.08 and 0.05 counts (0.19 and 0.10 before,
      on the channel 3 BNC). So they do not come from the CRT [inferred].
    - The channel 2 BNC was not measured with the CRT on. The comparison is with the two other inputs.
- **Left on the instrument:** as §11.6, with the cable on the channel 3 BNC.
- **Open:** the BNC of channel 4 (found in §11.8); the digitizer trims of each ADC, which would
  take the four-ADC pattern out; a finer range for the CAL signal (÷10 with ×5 and an offset).

## 11.8 The CAL BNC on the channel 4 BNC, and the volt scale from its 1.00 V (2026-12-13)

- **From the user's second scope:** the CAL signal is 1.00 V. The 40 mV ripple of §11.7 was grounding noise of
  that measurement; its source is the CRT (§11.7).
  - A later reading on a 12-bit scope: 0.998 to 1.002 V (the user). So the level at code 0x3FFF is 1.000 V
    within 0.2 %.
- **Signal:** the same cable, moved to the channel 4 BNC. CAL BNC unchanged: 1 kHz square wave, code 0x3FFF.
- **Result: the channel 4 BNC is on front-end frame 3. Its samples are in record channel 4.** Front end 3 at ÷10
  (0x407E00): low −12.44, high 21.21, step 33.65 counts (33.64 to 33.65 in three records), high for 50.00 %.
  At ÷1 the record goes over range (−20 to 127).
- **All four BNCs are found:**

  | BNC | Front-end frame | Record channel of our software | Buffer | Seen in |
  |---|---|---|---|---|
  | 1 | 0 | 1 | 0x2800_0000 | §11.5 |
  | 2 | 1 | 3 | 0x2900_0000 | §11.6 |
  | 3 | 2 | 2 | 0x2880_0000 | §11.7 |
  | 4 | 3 | 4 | 0x2980_0000 | here |

- **Volt scale at ÷10, ×1, gain DAC 0x1000**, from the 1.00 V of the CAL signal:

  | BNC | Counts for 1.00 V | mV per count |
  |---|---|---|
  | 2 | 31.92 | 31.3 |
  | 3 | 30.68 | 32.6 |
  | 4 | 33.65 | 29.7 |

  - The three channels differ by up to 10 %: nothing calibrates the gains yet.
  - This replaces the 27.9 mV per count of §11.5, which assumed 3.0 V for the source on channel 1. That source
    gives 107.4 counts, so it is 3.2 to 3.5 V with the scales above. Channel 1 has no scale of its own yet.
  - At ÷1 one count is then about 3.0 to 3.3 mV [inferred from the ÷10 step]. The millivolt figures of §11.7
    used 2.8 and are 6 to 16 % low.
  - Amplitude DAC (DAC E address 1): 0 V at 0x2000, 1.00 V at 0x3FFF, so 0.122 mV per step. That is the
    nominal value of the firmware.
- **The 32 kHz line follows the cable.** Ground level on the BNC, front ends 2 and 3 at ÷1 AC, 8 records:

  | Record | 32 kHz | 64 kHz | 96 kHz | 128 kHz |
  |---|---|---|---|---|
  | channel 4 (has the cable now) | 0.18 | 0.19 | 0.17 | 0.16 |
  | channel 2 (had it in §11.7, open now) | 0.01 | 0.02 | 0.01 | 0.01 |

  - Counts peak to peak; each line is about 0.5 mV. Smaller at 32 kHz than in §11.7 (0.44), with flatter
    harmonics. It fits a ground noise that depends on what is connected.
- **Left on the instrument:** the CAL BNC gives the 1 kHz square wave of 1.00 V (latch 0x00, DV 0x3A, DAC E
  address 1 = 0x3FFF). All four front ends at ÷10 DC. The cable is on the channel 4 BNC.
- **Open:** the record numbers in the software (2 and 3 are crossed against the BNCs: §11.9); the scale of channel 1
  (the CAL cable on its BNC would give it); gain calibration with the CAL signal; the digitizer trims of each
  ADC; a CAL BNC command in the firmware.

## 11.13 A BeagleBone Black with eMMC on the adapter (2026-12-13)

- **Question:** does the eMMC disturb the GPMC bus? The first BBB has no eMMC (the user). The second one has:
  192.168.1.43. It runs the same µSD image, firmware 1213-1523, on the adapter in the
  LC584.
  - The eMMC hangs on gpmc_ad0..7 (data), gpmc_csn1 (clock, P8_21) and gpmc_csn2 (command, P8_20) (docs/12 §5).
  - On the adapter AD0..7 carry BA1..8 at ALE, PAGE, CTRL, STATUS (SDRA on AD0) and the byte data of the
    acquisition board, BD15..8 (docs/12 §3, §4). So every bus cycle uses these eight lines.
- **Result: no interference found.** Every result below is that of the first BBB.
- **Boot [measured: registers and RAM read, nothing written]:**
  - CONTROL_STATUS (0x44E1_0040) = 0x0040033C: SYSBOOT[4:0] = 11100. The ROM tries MMC1 (the eMMC) first, then
    MMC0 (µSD), UART0, USB0. S2 was not held.
  - The loader in the internal RAM (0x402F_0400) is the `MLO` of our µSD card: of 109,056 bytes 19 differ, all
    near the end (its variables [inferred]). So the ROM got no boot image from the eMMC and went on to the
    µSD. What the eMMC holds was not read.
  - The image header at 0x8200_0000 names "RTEMS adaptertest 1213-1523".
- **The eMMC port as the loader leaves it [measured before `ad init`]:**
  - Pads: gpmc_ad0..7 = 0x31 (mmc1_dat, pull-up, receiver on), gpmc_csn1 and gpmc_csn2 = 0x32 (mmc1_clk,
    mmc1_cmd). The loader sets these on every BBB [read: U-Boot `board/ti/am335x/mux.c`].
  - Controller MMCHS1 (0x481D_8000): module clock on, bus power on (HCTL 0x0B00), and the **card clock on at
    400 kHz** (SYSCTL 0x000E3C07: CEN = 1, divider 240). The command, argument and response registers are 0:
    no command with an answer since the controller reset. PSTATE 0x01F70000: CMD and DAT3..0 are high.
  - BUSEN is 0 until `ad init`, so the adapter drives nothing to the instrument while the ROM and the loader
    use AD0..7 as MMC lines (docs/12 §2) [not measured].
- **After `ad init` [measured]:**
  - gpmc_ad0..15 are on the GPMC (0x28, pull off). The pads of P8_20/P8_21 stay on the MMC function, and the
    card clock runs on (SYSCTL unchanged after all tests).
  - The RTEMS device tree disables mmc2 (docs/12 §5). That keeps the RTEMS driver away; it does not undo the loader's
    set-up.
- **So the eMMC gets a 400 kHz clock all the time, which docs/12 §5 wanted to avoid.** It still can't answer
  [inferred]: an eMMC acts on its command line only, and CMD stays high. With no command it stays idle and
  leaves its data lines released, whatever the AD bus does on them.
- **Bus tests with the eMMC present [measured]:**

  | Test | Result | First BBB |
  |---|---|---|
  | STATUS after `ad init`, `ad reset 0` (50 reads) | ae / be (LINE toggles) | the same |
  | `id` | MTC428 +06 = 0x1d, +08 takes 0x0A: "LC584 9614-3 board" | the same (§11.2) |
  | Bit-serial reads, 200 each | straps 00, DIP 02, overload 80ff, MST429A 00: 200 of 200 | the same (§11.2) |
  | ADC end of conversion, 2000 reads | 2000 ones | 1 (§11.2) |
  | Buffer: 0000/5500/AA00/FF00 and a walking one on BD15..8 (= AD7..0), 4 channels | 48 of 48 | passes (§11.2) |
  | Buffer: address walk BA1..BA20, 4 channels | 84 of 84 | – |
  | Buffer: random addresses and data | 26,624 words, 0 wrong, 0 BERR | – |
  | `lc584 init` | all eight steps, 11 runs (4 after `_RESET`) | passes |
  | `lc584 acq`, no signal: mean of records 2, 3, 4 | 0.3..0.65, 17.9..18.1, −12.5..−12.25 | 0.34, 17.66, −12.43 |
  | Calibration square wave 4.7 MHz (§11.4), records 1, 2 | −74..73, −68..66 | −71..73, −66..67 |
  | The same, records 3, 4 | −65..67, −74..79 | −63..67, −76..76 |
  | 8-bit register read, 256 at the MCG426 | 1063 ns, 1074 ns | 1063 ns (§11.2) |
  | 16-bit buffer read, 4096 words | 1001 to 1002 ns | 955 ns (§11.2) |
  | 16-bit buffer write, 65,536 words | 966 ns | – |

  - The no-signal means cover about 1400 acquisitions. One record taken straight after the front ends came
    back from the calibration position was 0.6 lower in records 2 and 4.
  - The square-wave figures are the minimum and maximum of two records each.
- **The buffer read is 47 ns slower than the one figure of §11.2.** Not an eMMC effect [inferred]:
  - 1002 ns is 16 periods of HBCKC (62.5 ns, from X1 on the adapter). 1063 ns is 17 periods. 955 ns is a mix
    of 15 and 16.
  - So the MTC428 seems to time its answer on HBCKC, and a few ns of loop time choose between two grid values.
    The 955 ns came from an earlier firmware build.
  - The GPMC counts its own clock and waits for WAIT (P9_11). The eMMC lines take no part in that.
  - A figure from the first BBB with firmware 1213-1523 would settle it [open].
- **Record 1 is no reference here:** the generator of §11.5 is still on the channel 1 BNC (about 3 V, 1 kHz).
  - At ÷1 the record reads −6 (low) or over range (high). At ÷10 the high level is 98..106, as in §11.5. In the
    calibration position (BNC off) the record is quiet, −13..−4.
  - A record of 100 µs holds one level, or one edge. Over 100 s (1347 acquisitions) it was low for about 13 s,
    then high for 13 s, with 3 s of edges between: a beat of 34 s. The acquisitions run on the 1 ms tick of the
    firmware, and the generator is 29 ppm away from it [inferred].
- **Other findings [measured before `ad init`]:**
  - P9_24 and P9_26 (`_ITMB`, `_INT4`) are DCAN1 pins from boot until `ad init` (pads 0x32, 0x12). The RTEMS
    BSP sets them for its CAN driver [read: `bsps/arm/beagle/can/dcan_am335x.c`]. P9_26 is then an output
    against U20. `ad init` makes both GPIO inputs (0x2F). This is the same on any BBB.
  - P9_41 is 0x27: the clkout2 hog is off, so the adapter device tree is in use.
  - GPMC CS0 before `ad init` holds the reset values (CONFIG7 0xF48).
- **Slip:** `bench 23490006 10000 b` read 65,536 bytes upward from the MTC428 and ended with BERR (the count is
  hex). Reads only; the flag was clear afterwards, and `lc584 init` passed after it.
- **State left:** as `lc584 init` leaves it (front ends ÷1 DC, calibrator off, PP1 = 1).
- **Open:**
  - A firmware change in `adapter_init()`: stop the card clock (CEN, or the module clock of MMCHS1) and make
    P8_20/P8_21 GPIO inputs with pull-up. Another one keeps P9_24/P9_26 off DCAN1 from the start. Both need a
    new build.
  - A boot image on the eMMC would start before the µSD, unless S2 is held. Keep the eMMC without one.
  - Long runs with a warm instrument; the 9314; a BBB with another eMMC type.

## 11.18 Real signals on the wave port: first run with the screen (2026-12-20)

- **Set-up:** the BBB on the adapter in the LC584, on the USB link to the AI-64 only (docs/17). All four BNCs open,
  nothing connected.
  - Firmware 1220-1415, then 1220-1424 (the trigger search at the frame's point spacing, strided reads by default,
    two clients on the command port), 1220-1438 (the ADC trims in the calibration file), 1220-1457 and 1220-1501
    (the trigger tries out of step with the clock tick). All went over the USB link (FTP to `/sd/rtems.new`, `update`, `reboot`)
    with the cable in; the BBB came back each time in about 6 s with a cold reset cause.
  - Each time: `ad init`, `ad reset 0`, `id` (LC584 9614-3 board), `lc584 init` (MTC428 rev 0x1D, MCG status
    12 = 250 ps).
- **The V/div table:** `vcal584.py` sent the 44 entries from the four calibrations (§11.14 to §11.17) and `cal save`
  wrote them to `/sd/cal584.bin` (540 bytes). `lc584 init` in 1220-1424 loaded the file by itself.
  - `vert all 500m dc 0 full`: front-end words 0x107E00 (BNC 1 and 3) and 0x407E00 (BNC 2 and 4); gain codes
    0x1884, 0x195A, 0x19C4, 0x18AE; offset codes 0x1E82, 0x22CF, 0x1FE1, 0x1D8B.
  - With the inputs open every channel reads −6 to +4 counts, mean about −1 (a 20,000-sample record at 100 MS/s):
    0 V lands within 1/32 division of the centre line.
- **Strided reads [measured]:** `lc584 rec` reads the same points both ways and compares them. All agreed:

  | Channel | Points | Every | By blocks | Strided |
  |---|---|---|---|---|
  | 1 | 1000 | 1st | 980 µs | 980 µs |
  | 1 | 1000 | 7th | 6733 µs | 965 µs |
  | 2 | 1000 | 19th | 18,241 µs | 963 µs |
  | 3 | 4096 | 4th | 15,784 µs | 3943 µs |
  | 4 | 1000 | 64th | 63,457 µs | 965 µs |

  - So the buffer's read latch hands back the word of the previous address for any address, not only the next
    one. A bus read takes about 0.97 µs either way: about a million samples per second.
- **Frames per second, four channels [measured]:**

  | Time/div | Sample rate, every | Record | AUTO on noise, 1220-1415 | Forced, 1220-1424 |
  |---|---|---|---|---|
  | 5 ns | 2 GS/s, 1st | 96 | 238 | 247 |
  | 200 ns | 500 MS/s, 1st | 1072 | 110 | 111 |
  | 1 µs | 100 MS/s, 1st | 1072 | 113 | 112 |
  | 10 µs | 100 MS/s, 10th | 10,720 | 33 | 83 |
  | 50 µs | 100 MS/s, 50th | 53,600 | 8 | 40 |
  | 100 µs | 100 MS/s, 92nd | 98,976 | | 42 |

  - With the inputs open the trigger (level 0, hysteresis 4 counts) fires on noise when it happens to: AUTO rates
    measure that luck as much as the firmware. 1220-1424 in AUTO gave 89, 78 and 30 frames/s at 1, 0.2 and
    10 µs/div. The forced rates are the throughput.
  - At the slow time bases the rest is the MTC428 transfer of the whole acquisition, record and search margin,
    into the buffer memory: 0.158 µs per sample [measured 2026-12-28, §11.33].
- **The screen on the AI-64 (`sw/scopegui`, docs/20 §7):** connected at start, sent its settings, drew the four
  traces at about 15 % of one A72 core.
  - After the BBB rebooted the screen stayed frozen: its connections never got a close from the rebooted BBB,
    and the wave link waited for its frame for ever. Fixed in the app (TCP keepalive, and a frame that does not
    come within its trigger wait plus 3 s drops the link), r0.9.
  - With r0.9 the 1220-1438 reboot dropped the link 3.1 s after the BBB went, and the app was back 30 s after the
    BBB: its first connect went out while the BBB was still booting, and the kernel's SYN retries back off (1, 2,
    4, 8, 16 s). Its settings failed until `lc584 init`, then went in by themselves.
  - Scripts on the command port waited behind the screen's connection: one client at a time. 1220-1424 serves
    two.
- **The ADC trims:** the V/div table holds with the trims of the four ADCs each input was calibrated with
  (§11.16: the trims make the ADCs equal only on the step size they were found on). `lc584 init` sets every trim
  to mid-scale, so the table and the ADCs did not match after a power-up.
  - Fixed in 1220-1438: `lc584 trim` remembers the trims, `cal save` keeps them with the table (file version 2,
    612 bytes), `lc584 init` sets them again. `vcal584.py` sends the trims from `cal_frame0..3.json`. The
    version-1 file loaded first, with the trims at mid-scale, as it should.
  - The ground level of each input's four ADCs (ADC a to d, every fourth sample of 100,000 at 100 MS/s; BNC 1 at
    200 mV/div with 0 V at −2.5 divisions, the others at 500 mV/div with 0 V at the centre) [measured]. Records
    2 and 3 are BNC 3 and BNC 2 (§11.8):

    | Record (BNC) | Trims at mid-scale | The calibration's trims | Spread before, after |
    |---|---|---|---|
    | 1 (1) | −81.46, −81.58, −81.03, −82.47 | −81.63, −81.64, −81.62, −81.58 | 1.44, 0.06 counts |
    | 2 (3) | 0.38, −0.91, −0.92, −1.98 | −1.09, −0.79, −0.80, −0.84 | 2.36, 0.30 |
    | 3 (2) | −0.79, −0.60, −0.17, −0.16 | −0.24, −0.34, −0.69, −0.61 | 0.63, 0.45 |
    | 4 (4) | −1.92, −1.32, 1.18, −0.76 | −0.89, −0.72, −0.57, −0.52 | 3.10, 0.37 |

    - A second `lc584 init` gave the same pattern again (record 1 −81.49, −81.48, −81.43, −81.48): the trims come
      back from the file.
    - BNC 1, the only input whose trims were found on a step of 160 counts (§11.17), matches best. The others
      were found on other steps (§11.16).
    - The ground of BNC 1 sits at −81.5 to −81.6 counts against the −80 the table aims for: 0.05 division.
- **The CAL BNC on the channel 1 BNC (cable put on by the user):** the steady levels gave no step on any input
  (latch 0x60 and 0x80, DAC E address 1 at 0x3FFF: −81.6 counts both). The square wave at DV 0 (8 MHz) gave
  −94 to −62 counts on input 1 with the mean unmoved, and nothing with DAC E at 0. So the edges get across and
  the level does not, as through a capacitance: the centre pin is probably not making contact [inferred]. The
  same set-up gave 160 counts in §11.17.
  - **The user reseated the cable**, and the 1 kHz square wave (DV 0x3A, `wb 2343002c 3a`, latch 0, DAC E
    address 1 at 0x3FFF) read −85 to +82 counts at 200 mV/div.
- **The levels in volts through the firmware's table (`vert 1 <range> dc -2.5 full`) [measured]:** BNC 1 on the
  steady levels of the CAL BNC (latch 0x60 and 0x80), three records of 100,000 samples on each, 100 MS/s. The CAL
  levels are those of §11.14 against the 1.000 V of code 0x3FFF (precision_dac.md §6):

  | Range | CAL code | CAL level, mV | Ground, counts | Step, counts | Read, mV | Error |
  |---|---|---|---|---|---|---|
  | 5 V | 0x3FFF | 1000.0 | −80.07 | 6.27 | 980.2 | −1.98 % |
  | 2 V | 0x3FFF | 1000.0 | −80.81 | 15.77 | 985.8 | −1.42 % |
  | 1 V | 0x3FFF | 1000.0 | −82.31 | 32.04 | 1001.1 | +0.11 % |
  | 500 mV | 0x3FFF | 1000.0 | −80.10 | 63.69 | 995.1 | −0.49 % |
  | 200 mV | 0x3FFF | 1000.0 | −81.26 | 160.04 | 1000.25 | +0.03 % |
  | 100 mV | 0x2FFF | 500.86 | −82.21 | 160.31 | 500.97 | +0.02 % |
  | 50 mV | 0x2800 | 250.55 | −80.61 | 160.35 | 250.54 | −0.00 % |
  | 20 mV | 0x2333 | 100.206 | −81.46 | 160.43 | 100.27 | +0.06 % |
  | 10 mV | 0x2199 | 49.965 | −82.67 | 160.05 | 50.02 | +0.10 % |
  | 5 mV | 0x20CD | 25.098 | −84.50 | 160.71 | 25.11 | +0.05 % |
  | 2 mV | 0x2052 | 10.130 | −99.30 | 161.41 | 10.09 | −0.42 % |

  - Where the step is about 160 counts (5 divisions, 5 mV to 200 mV per division) the table reads the CAL level
    to 0.1 %, as the calibration aimed for (§11.17). 1 V per division too, on 32 counts.
  - At 5 V, 2 V and 500 mV per division the 1 V step is 6, 16 and 64 counts: a count is 1.6 to 0.16 % of it, and
    the ADC's own steps there are not the 160-count steps the trims were found on (§11.16).
  - The ground is meant to sit at −80 counts (−2.5 divisions). It is within 2.7 counts from 5 V to 10 mV, 4.5
    counts low at 5 mV and 19.3 low at 2 mV: the 2 mV entry borrows its zero code from 5 mV (§2 of docs/20,
    `vcal584`), and that borrowing is 0.6 division off.
  - `tools/lc584_proto/gaincal/vcheck584.py` did the run; the CAL BNC was left at 1 kHz, 0x3FFF, latch 0.
- **The software trigger on the 1 kHz square wave [measured]:** BNC 1 at 200 mV/div, 0 V at −2.5 divisions, so
  the wave runs from −81.5 to +78.7 counts; the screen stopped so that `tools/wavetrig584.py` had the wave port;
  NORM frames of 1072 points, trigger at 50 %:

  | Time/div, edge, level | Frames | Triggered | Time-outs (2 or 3 s) | Points a frame |
  |---|---|---|---|---|
  | 50 µs, rising, 0 div | 20 | 13 | 7 | every 50th sample |
  | 20 µs, rising, 0 div | 20 | 13 | 7 | every 20th |
  | 20 µs, falling, 0 div | 20 | 12 | 8 | every 20th |
  | 20 µs, rising, +1.5 div | 20 | 11 | 9 | every 20th |
  | 20 µs, rising, −1.5 div | 20 | 20 (in 0.4 s) | 0 | every 20th |
  | 1 µs, rising, 0 div | 10 | 7 | 3 | every sample |
  | 100 µs, rising, 0 div | 5 | 0 | 5 | every 92nd |
  | 20 µs, rising, +3 div (above the wave) | 3 | 0 | 3 | every 20th |

  - Every triggered frame is right: the trace passes through the level at `trig_pos` (0.00 counts off), the
    slope is right in 76 of 76, and across frames the trace at 3, 20 and 200 points before and after the trigger
    spreads by 1.0 to 4.2 counts peak to peak, the noise. So the trace stands still on the screen.
  - Above the wave nothing triggers, as it should.
  - The time-outs come in runs: −1.5 div got 20 frames in 0.4 s between cases that lost half. At 50 µs/div the
    search window holds 464 µs of the 1 ms period, so nearly half of all tries should find an edge.
  - **Cause [measured]:** `lc584_acq()` waits from arm to stop with `rtems_task_wake_after()`, so every record
    ends on a clock tick of the BBB. The wave comes from the scope's own clock at 1 kHz, so the edge stays at
    about the same place in record after record and drifts only with the difference of the two crystals. While
    it lies outside the window every try misses. Twelve records of 300 µs with `lc584 acq 30000` all held the
    edge near their middle (means −1 to +14 counts); records at random phases would hold no edge in 2 of 5.
  - 1220-1457 moved the start of each try off the tick by a pseudo-random 0 to 1 ms: no change (6, 10 and 9 of 20
    lost at 20 µs/div), as the end of the record stays on the tick.
  - **1220-1501 puts the pseudo-random 0 to 1 ms between the tick and the stop** (`l584_delay()`,
    `L584_DEPHASE_US`), the same cases again:

    | Time/div, edge, level | Triggered | Time-outs | 20 frames in |
    |---|---|---|---|
    | 50 µs, rising, 0 div | 20 of 20 | 0 | 1.2 s |
    | 20 µs, rising, 0 div | 20 of 20 | 0 | 1.3 s |
    | 20 µs, falling, 0 div | 20 of 20 | 0 | 0.9 s |
    | 20 µs, rising, +1.5 div | 20 of 20 | 0 | 1.4 s |
    | 20 µs, rising, −1.5 div | 20 of 20 | 0 | 1.3 s |
    | 1 µs, rising, 0 div | 8 of 10 | 2 (3 s) | |
    | 100 µs, rising, 0 div | 3 of 5 | 2 (3 s) | |
    | 20 µs, +3 div (above the wave) | 0 of 3 | 3 | |

    - Every triggered frame is right again: 0.00 counts off the level at `trig_pos`, slope right in 111 of 111,
      the trace still to within the noise (0.5 to 3.6 counts peak to peak).
    - At 1 µs and 100 µs/div the window holds 10 µs of the 1 ms period, about 1 % of the tries: about a second a
      frame, and some frames run past 3 s. That is what a software trigger on a slow signal costs; the hardware
      trigger takes it away.
    - The random wait costs 0.5 ms a try on average.
- **Open:** a signal on a BNC (the CAL output or a generator) for the trigger and the levels in volts; a forced or
  AUTO frame without the search margin; a connect timeout in the app, so that it comes back within a few seconds
  of the BBB; the hardware trigger; the slow time bases through the MTB411 (docs/20 §6
  item 6; done in §11.19).
