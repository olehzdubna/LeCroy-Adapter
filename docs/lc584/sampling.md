# LC584: channels and sampling rates

Which input goes to which digitizer, 2, 4 and 8 GS/s, the slow clocks, Channel Use. Code: `sw/model/lc584.c`. The chips: `docs/chips/lc584/`
(`hsy425_inputsel.md`, `mcg426.md`, `ham435_digitizer.md`, `mtb411.md`).

Section numbers are those of [docs/12 §11](../12_gpmc_board.md), where the whole list is; code and tools name them as "docs/12 §11.x".

## 11.9 Two channels and one channel: the routing of the switchyard (2026-12-13)

- **The user's explanation of the crossed records:** in the two-channel mode the memory of two adjacent buffers is
  combined for one input, and the channel 1 and 2 BNCs are the inputs that keep the first buffer of each pair.
- **Test:** the square wave on the channel 1 BNC, the CAL BNC at 10 kHz on the channel 4 BNC. Path word, select
  value and front-end outputs from the firmware tables. Table and model: docs/chips/lc584/hsy425_inputsel.md §2.5.
- **Result: an input fills two adjacent buffers with a two-channel path word, and all four with a one-channel
  word.**

  | Path word | Select | Record 1 | Record 2 | Record 3 | Record 4 |
  |---|---|---|---|---|---|
  | 0xEDEEF5F6 (four channels) | 0x66 | BNC 1 | BNC 3 | BNC 2 | BNC 4 |
  | 0xE5FFFFE6 (channels 1 and 4) | 0x5A | BNC 1 | BNC 1 | BNC 4 | BNC 4 |
  | 0xFFFFE6E6 (channel 1 alone) | 0xAA | BNC 1 | BNC 1 | BNC 1 | BNC 1 |
  | 0xE5E5FFFF (channel 4 alone) | 0x55 | BNC 4 | BNC 4 | BNC 4 | BNC 4 |

  - The path word does it. The select value alone, or both outputs of a front end, change nothing.
  - The records of one input have their edges on the same sample ±1: no interleave clock was set.
- **The four digitizers have the same gain within 0.6 %** on the same input. So the 10 % between the volt scales
  of §11.8 comes from the front ends.
- **So records 2 and 3 are not misnumbered.** The buffer order is that of the hardware. Which BNC a buffer holds
  depends on the channel mode; 1, 3, 2, 4 is the four-channel case.
- **Left on the instrument:** as §11.8 (four channels, CAL BNC back at 1 kHz).
- **Open:** the two-channel modes with a signal on the BNC of channel 2 or 3; the interleave clock (MCG ENPP)
  for 200 MS/s and more on a pair (both in §11.10); a channel-mode setting in the firmware.

## 11.10 The interleave clock: one input on two and on four digitizers (2026-12-13)

- **Set-up:** the square wave stays on the channel 1 BNC. The user moved the CAL BNC cable to the channel 2 BNC.
  All front ends ÷10 DC, calibrator latch 00, firmware 1213-1523 (no new build).
  - MCG CS is written from the host: 0x04, 0x14, 0x24 for ENPP 0, 1, 2. It reads back. `lc584 acq` does not
    write CS, so the value stays in force.
  - `lc584 acq` sets the divider code 0x72 (N = 40). For 0x30 (N = 20) and 0xEF (N = 10) the host ran the same
    register sequence itself. At N = 40 both ways give the same records.
  - The time between records comes from the phase of the 8 MHz line of the CAL BNC (DV = 0), three records for
    each case, and from the edges of its 10 kHz square wave.
- **Two more routings of the switchyard are measured** (model: docs/chips/lc584/hsy425_inputsel.md §2.5):
  - A+B (path word 0xFFFFE5E6, select 0xAA, front-end outputs 1, 2, 0, 0): the channel 1 BNC is in records 1
    and 2, the channel 2 BNC in records 3 and 4, as the model gave;
  - B alone (0xFFFFE5E5, 0xAA, outputs 0, 3, 0, 0): the channel 2 BNC is in all four records. Its 1.00 V step
    is 31.7, 31.5, 31.8, 31.3 counts there.
- **Result: ENPP hands the MCG clock round the digitizers.** The clock period is T0·N, with T0 = 250 ps. With
  ENPP 0 every digitizer samples on every clock, with ENPP 1 on every second clock, with ENPP 2 on every fourth.
  The digitizers take turns, so an input that is on two or on four of them is still sampled once per clock.

  | ENPP | N | Rate of a record | Record 2 | Record 3 | Record 4 | Rate of the input |
  |---|---|---|---|---|---|---|
  | 0 | 40 | 100 MS/s | −0.06 ns | +0.04 ns | −0.05 ns | 100 MS/s |
  | 0 | 10 | 400 MS/s | −0.05 ns | +0.03 ns | −0.04 ns | 400 MS/s |
  | 1 | 40 | 50 MS/s | −10.13 ns | +0.06 ns | −10.09 ns | 100 MS/s |
  | 1 | 20 | 100 MS/s | −5.02 ns | +0.01 ns | −5.01 ns | 200 MS/s |
  | 2 | 40 | 25 MS/s | −20.06 ns | +9.89 ns | −10.09 ns | 100 MS/s |
  | 2 | 20 | 50 MS/s | −9.93 ns | +5.05 ns | −5.02 ns | 200 MS/s |
  | 2 | 10 | 100 MS/s | −5.04 ns | +2.21 ns | −2.78 ns | 400 MS/s |

  - The record columns give when a record takes the sample of one index, against record 1. Minus is earlier.
    B alone, mean of three records (two in the second row).
  - **ENPP 1:** records 1 and 3 sample together. Records 2 and 4 sample together too, one clock before them. So
    each pair of a two-channel mode (1+2, 3+4) has one digitizer of each phase.
  - **ENPP 2:** four phases, one clock apart. At one index the order is record 2, 4, 1, 3. Round the cycle this
    is 1, 3, 2, 4: the order of the BNCs in the four-channel mode.
  - The 10 kHz edges give the same order: the sample on the edge has gone further in the later record.
  - The steps are right within 0.5 ns, and single records scatter by up to 0.4 ns. The method may do that:
    harmonics of the square wave fold onto the 8 MHz line, and only records of the same phase share the error
    [open].
  - **On the pair of the channel 1 BNC** (A+B, ENPP 1, N = 40) record 2 is 10.1 ± 0.7 ns before record 1. This
    is a fit over 11 edges; the edge of that source is slow (1.8 µs).
- **ENPP does not raise the rate of an input. The rate is that of the MCG clock in every mode.** It gives the
  input two or four buffers, so two or four times the record length at the same rate. One digitizer took
  400 MS/s alone here. The interleave gives a higher rate only above the 2 GS/s of one digitizer.
  - This fits the firmware, which takes ENPP from the channel mode at every rate (docs/04 §3.1) [read].
- **The acquisition runs unchanged with ENPP 1 and 2:** MCG status 0x1B while running, MTB status 0xFA, all 16
  memory paths stop on the same block, and the transfer gives the full records.
  - The block counts and the latency value 22 were those of ENPP 0. The firmware has other latency values for
    the interleaved modes (docs/04 §2.1). The trigger position was not checked here [open].
- **By-products for the CAL BNC** (docs/chips/lc584/mtb411.md §3.5):
  - its frequency follows neither the divider nor ENPP: the 10 kHz half period is 2500, 5000 and 10000 samples
    at 50, 100 and 200 MS/s. The counts are exact, so it stays locked to the sample clock;
  - DV = 0 is 8.000 MHz: 25.0000 samples per period at 200 MS/s and 50.0000 at 400 MS/s. It is no alias.
- **Left on the instrument:** four channels (0xEDEEF5F6, 0x66), CS 0x04, divider code 0x72, CAL BNC at 1 kHz.
  The square wave is in record 1, the CAL BNC (on the channel 2 BNC) in record 3.
- **Open:** B+C; one record from the buffers of an input, with settings for channel mode, rate and ENPP in the
  firmware (a new build); the firmware's latency values and the trigger position with ENPP 1 and 2; rates above
  400 MS/s, where the delay trims of the ADCs will count (done: §11.11); the 8 GS/s case
  (docs/chips/lc584/mcg426.md §6).

## 11.11 2 GS/s on four channels (2026-12-13)

- **Set-up:** four channels (path word 0xEDEEF5F6, select 0x66), MCG CS 0x04 (ENPP 0), all front ends ÷10 DC.
  Digitizer trims 0x200 and delays 90, as `lc584 init` leaves them. Firmware 1213-1523 (no new build).
  - The square wave stays on the channel 1 BNC (record 1), the CAL BNC on the channel 2 BNC (record 3). The
    channel 3 and 4 BNCs are open.
  - The host ran the register sequence of `lc584 acq` and changed one value in it: the divider code in MCG FD.
    The block counts, the latency value 22 and the stop by hand after 50 ms stayed. MTB FD was not written; the
    firmware uses it for the slow rates only (docs/chips/lc584/mcg426.md §3.4).
  - Records of 20,000 samples, and of 40,000 at 2 GS/s.
- **Result: every divider down to N = 2 works. Each of the four digitizers then runs at 2 GS/s**, the rate the
  front panel names for four channels.

  | N | FD code | Rate of a digitizer | Samples per 8 MHz period | Amplitude of the line, counts |
  |---|---|---|---|---|
  | 40 | 0x72 | 100 MS/s | 12.5000 | 19.79, 19.84 |
  | 10 | 0xEF | 400 MS/s | 50.0000 | 19.72, 19.74 |
  | 8 | 0x6C | 500 MS/s | 62.4999, 62.5002 | 19.76 |
  | 5 | 0x6D | 800 MS/s | 100.0003, 99.9999 | 19.73, 19.72 |
  | 4 | 0x6A | 1 GS/s | 125.0004, 125.0000 | 19.77 |
  | 2 | 0x28 | 2 GS/s | 249.9997 to 250.0014 (four records) | 19.69 to 19.72 |

  - The line is the CAL BNC at DV = 0 in record 3: 8.000 MHz, locked to the sample clock (§11.10). Its period
    comes from the drift of its phase along the record. All 13 records are within 6 ppm of 500 / N samples.
  - While running, MCG ST and CS read 0x1B and 0x04 and the MTB status 0xFA at every rate. All 16 memory paths
    stop on the same block. The transfer through MTC428 and MNX427 gives the full records. 23 acquisitions with
    the host sequence, 13 of them at 2 GS/s, without a fault.
  - **The gain does not change with the rate:** the amplitude of the line stays within 0.8 %.
  - **Nor does the noise:** 0.85 to 0.98 counts rms in the records without a line, at every rate, once the
    levels of the four ADCs are taken out.
- **The four ADCs of a digitizer get an alternating offset at 2 GS/s.** Level of sample 0, 1, 2, 3 of every
  four against the mean of the record, counts:

  | Record | 100 MS/s | 2 GS/s | 2 GS/s less 100 MS/s |
  |---|---|---|---|
  | 1 | +0.04 +0.02 +0.48 −0.53 | +1.37 −1.46 +1.89 −1.80 | +1.33 −1.48 +1.41 −1.27 |
  | 2 | +1.27 −0.05 −0.05 −1.17 | −0.01 +1.08 −1.30 +0.23 | −1.28 +1.13 −1.25 +1.40 |
  | 3 | −0.91 −0.19 +0.39 +0.71 | +0.54 −1.73 +1.83 −0.65 | +1.45 −1.54 +1.44 −1.36 |
  | 4 | −0.90 −0.67 +1.77 −0.20 | −2.16 +0.41 +0.59 +1.16 | −1.26 +1.08 −1.18 +1.36 |

  - Up to 1 GS/s the levels stay as at 100 MS/s within 0.3 counts. In record 1 the alternating part is 0.07,
    0.13, 0.18 and 0.22 counts at 400, 500 and 800 MS/s and 1 GS/s. At 2 GS/s it is 1.1 to 1.5 counts in every
    record.
  - Its sign is one way in records 1 and 3 and the other way in records 2 and 4. These are the two pairs of
    the interleave clock (§11.10). The cause is [open].
  - It is the same with the front ends in the calibration position (fit below), so it comes from the
    digitizers.
  - So the offset fields of the trims (docs/chips/lc584/ham435_digitizer.md §2) need their own values at
    2 GS/s. The step of 0.062 counts is fine enough.
- **The internal calibration square wave at 2 GS/s.** Front ends in the calibration position (offset DACs
  0x14E5, 0x10AE, 0x136F, 0x1604, gain 0x1000), then `lc584 cal`.
  - **Frequencies with a whole odd number of samples per period** put every point of the waveform on all
    four ADCs in turn:

    | Command | Tuning word | Samples per period at 2 GS/s |
    |---|---|---|
    | `lc584 cal 4705882` | 0x09A33CCA | 425 |
    | `lc584 cal 30769231` | 0x3F03F046 | 65 (32.5 at 1 GS/s) |
    | `lc584 cal 31250000` | 0x3FFFFFFF | 64: every point is on one ADC only |

    The records give 424.9997, 65.0000 and 64.0000 samples, so the DDS clock is locked to the sample clock.
  - **Step:** 119 to 120, 99.3 to 99.7, 103.7 to 104.3 and 109.3 to 109.7 counts in records 1 to 4. The
    amplitude of the 4.7 MHz line is the same as at 100 MS/s within 0.3 %.
  - **Edges:** the rising edge takes 0.55 to 0.93 ns (10 to 90 %), one to two samples. The falling edge takes
    1.5 to 2.0 ns.
  - **Each ADC against the mean waveform of its digitizer** (fit of offset, gain and delay; three records at
    30.8 MHz):

    | Record | Offset of sample 0, 1, 2, 3, counts | Later by, ps |
    |---|---|---|
    | 1 | +1.53 −1.52 +2.06 −2.07 | +11 −15 +10 −6 |
    | 2 | +0.14 +0.95 −1.33 +0.25 | +21 −22 +27 −26 |
    | 3 | +0.93 −1.80 +1.73 −0.86 | +29 −24 +19 −25 |
    | 4 | −2.16 +0.42 +0.54 +1.20 | +38 −29 +23 −31 |

    - The offsets agree with the table above within 0.4 counts. The gains agree within ±1.4 %.
    - **Samples 0 and 2 are late and samples 1 and 3 early, by 10 to 40 ps**, in all four records. By the field
      order of the trims these are ADCs b, d and c, a (the order was measured at 100 MS/s). The three records
      agree within 10 ps, and the records at 4.7 MHz give the same within 10 ps.
    - The fit is of first order (the slope of the mean waveform), and the edge is one to two samples long. So
      the times are rough. At 1 GS/s the same fit gives ±20 to ±65 ps from one record [open].
    - The delay DACs reach −150 to +300 ps, so they can take this out. They were not moved here.
- **The internal square wave reaches the four records at different times.** Edge at half level against
  record 1, at 30.8 MHz and 2 GS/s:

  | Edge | Record 2 (frame 2) | Record 3 (frame 1) | Record 4 (frame 3) |
  |---|---|---|---|
  | Rising | −0.78 ns | −0.44 ns | −1.25 ns |
  | Falling | −0.73 ns | −0.47 ns | −1.11 ns |

  - Minus is earlier. At 4.7 and 31.25 MHz and at 1 GS/s the values are the same within 0.15 ns.
  - In the order of the front ends: frame 3 first, then frames 2, 1 and 0, about 0.4 ns apart.
  - The four digitizers sample together within 0.1 ns (§11.10, ENPP 0). So the difference is on the way of the
    signal, probably the run of the calibration line along the front ends [inferred].
  - It does not disturb the trim of the four ADCs of one digitizer. For the time between channels the signal
    needs these values as a correction.
- **The CAL BNC has a slow edge.** At 2 GS/s its 8 MHz square wave rises in about 7.8 ns and falls in about
  6.0 ns (10 to 90 %, with the cable and the ÷10 front end). For a fast edge the internal square wave is the
  one to use.
- **Left on the instrument:** as before the test. Four channels, CS 0x04, divider code 0x72, front ends ÷10 DC
  (offset DACs 0x1FFF, gain 0x1000), calibrator off, CAL BNC at 1 kHz and 1.00 V.
- **Open:** offset, gain and delay trims of the 16 ADCs for each rate (the frames of the delay DACs are still
  not confirmed); the cause of the alternating offset; the latency value and the trigger position at each rate;
  N = 16; N = 1 with ENPP 1 or 2 (4 GS/s, and the 8 GS/s case); a rate setting in the firmware (a new build).

## 11.12 8 GS/s on one channel (2026-12-13)

- **Set-up:** one input in all four records: path word 0xFFFFE6E6, select 0xAA, front end A with both outputs
  (§11.9). Firmware 1213-1523 (no new build); the host ran the register sequence of `lc584 acq`.
  - **Rate:** MCG FD code 0x01 (N = 1, a 4 GHz clock) with ENPP 1 or 2 in MCG CS (0x14, 0x24).
  - **Order of the writes:** ENPP first, then FD (0xEE, 0x01). On the way back FD (0xEE, 0x72) first, then
    ENPP 0. So N = 1 never runs with ENPP 0, where one digitizer would get 4 GS/s. The firmware refuses that
    setting ("Sample period too fast for the ADCs", docs/04 §3.1). It was not tried.
  - The block counts, the latency value 22 and the stop by hand stayed as at 100 MS/s. Records of 40,000
    samples per buffer.
  - **Signal for the timing:** the internal square wave of the DDS, front end A in the calibration position
    (0x507402, offset DAC 0x14E5). `lc584 cal 30651341` gives the word 0x3EC62159: a period of 32,625.00 ps,
    261 points of 125 ps. With this odd number every point of the waveform falls on all 16 ADCs in turn.
  - **Method:** the phase of the 30.65 MHz line, taken for each ADC alone (every fourth sample of a record,
    Hann window), gives the sampling time of that ADC. Three records agree within 3 to 6 ps.
- **Result: N = 1 works.** The MCG runs (ST 0x1B, CS reads 0x14 or 0x24; MTB ST 0xFA), and the stop and the
  transfer are as at the lower rates. More than 110 acquisitions at N = 1 ran without a fault.
  - With ENPP 1 each digitizer samples at 2 GS/s, with ENPP 2 at 1 GS/s.
  - The DDS line is within 0.2 ppm of its tuning word at every setting.
- **Sampling time of records 2, 3 and 4 against record 1** (one buffer index, all delay DACs at 90; minus is
  earlier):

  | N | ENPP | Clock period | Record 2 | Record 3 | Record 4 |
  |---|---|---|---|---|---|
  | 2 | 0 | 500 ps | −31 ps | +46 ps | −21 ps |
  | 2 | 1 | 500 ps | −511 ps | +47 ps | −482 ps |
  | 2 | 2 | 500 ps | −1018 ps | +469 ps | −514 ps |
  | 1 | 1 | 250 ps | −268 ps | +39 ps | −252 ps |
  | 1 | 2 | 250 ps | −513 ps | +227 ps | −256 ps |

  - These are the steps of §11.10 in clock periods: −1, 0, −1 for ENPP 1 and −2, +1, −1 for ENPP 2. On top the
    digitizers differ by 20 to 50 ps (the line N = 2, ENPP 0).
  - **So at N = 1 with ENPP 1 the clock gives two sampling phases only, 250 ps apart:** records 1 and 3
    together, records 2 and 4 one clock before. That is 4 GS/s for the input. The 125 ps for 8 GS/s have to
    come from the delay DACs of the digitizers.
  - Inside a record the four ADCs alternate by ±8 to ±30 ps round their mean (N = 1, ENPP 1).
  - At N = 2 with ENPP 2 the ADCs of a record lie −97 to +76 ps from their mean, in another pattern. Measured
    once [open].
  - For two inputs at 4 GS/s (ENPP 1, records 1 + 2 and 3 + 4) the table gives: record 2 is 268 ps before
    record 1 and record 4 is 291 ps before record 3. That is 18 and 41 ps from the 250 ps wanted. A
    two-channel word was not tried at N = 1.
- **The delay DACs** (`lc584 delay <channel> <ADC> <code>`, 8 bits, all at 90 after `lc584 init`). Each of the
  16 was moved from 90 to 160 alone, at N = 1 with ENPP 1:
  - Channel N of the command is record N (digitizer N), as for the trim frames. ADC 0, 1, 2, 3 of the command
    is sample 3, 0, 1, 2 of every four in the record. These are the ADCs a, b, c, d of the gain and offset
    trims (§11.4).
  - **One DAC moves one ADC**, by +158 to +169 ps. All other ADCs stay within 6.4 ps, the noise of the
    measurement. A larger code samples later. Back at 90 the times return within 6 ps.
  - **Curve**, mean of the 16 DACs against code 90:

    | Code | 0 | 30 | 60 | 90 | 114 | 137 | 160 | 190 | 222 | 255 |
    |---|---|---|---|---|---|---|---|---|---|---|
    | Measured, ps | −112 | −101 | −66 | 0 | +56 | +111 | +164 | +222 | +274 | +305 |
    | Lowest to highest of the 16, ps | 14 | 14 | 8 | – | 8 | 12 | 11 | 9 | 8 | 13 |
    | Nominal curve of the firmware, ps | −150 | −100 | −50 | 0 | +41 | +83.5 | +125 | +180 | +240 | +300 |

    - The slope is 2.2 to 2.4 ps per code from 60 to 160 and 1.6 to 1.9 up to 222. It falls to 0.35 at the low
      end and to 0.95 at the high end. The whole range is 417 ps.
    - Against the nominal curve (docs/03 §1.1) the middle is a third steeper and the low end is shorter.
- **8 GS/s: N = 1, ENPP 1, and digitizers 3 and 4 set 125 ps late.** The targets for records 1 to 4 at one
  index are 0, −250, +125, −125 ps. The order of the samples is then record 2, 4, 1, 3, as for ENPP 2
  (§11.10), now 125 ps apart.
  - **All delays at 90:** the 16 ADCs are 55 ps rms from these targets, 97 ps at most. The records are +58,
    +39, −28, −69 ps off (mean taken out), the ADCs inside a record ±6 to ±29 ps.
  - **Codes from the curves of the single DACs:** 2.9 ps rms, 6.2 ps at most. Five more passes (measure, then
    correct each DAC by its error) stay at 0.8 to 1.7 ps rms and 1.8 to 4.1 ps at most. That is the noise of
    the measurement.
  - **The set of the last pass** (1.3 ps rms, 2.9 ps at most; records at −250.3, +124.4, −125.4 ps), codes in
    decimal (the command takes hex):

    | `lc584 delay` channel | ADC 0 | ADC 1 | ADC 2 | ADC 3 |
    |---|---|---|---|---|
    | 1 | 62 | 49 | 61 | 45 |
    | 2 | 77 | 56 | 74 | 49 |
    | 3 | 104 | 85 | 103 | 87 |
    | 4 | 126 | 101 | 122 | 102 |

    - Only the differences count. The codes 45 to 62 lie where the curve gets flat; all 16 could go up by
      about 30 [not tried].
  - **The same codes with another input** (calibration position; B alone 0xFFFFE5E5 + 0xAA, D alone
    0xE5E5FFFF + 0x55): B 2.0 ps rms and 4.2 ps at most; D 5.8 ps rms and 10.4 ps at most (records −2, +2,
    −6, +6 ps); A again 1.3 ps rms. So one set serves every input within about 10 ps.
- **4 GS/s on one input: N = 1, ENPP 2.** This is the regular fastest setting of the firmware's one-channel
  mode; 8 GS/s is its special case (docs/04 §3.1). The clock gives the four phases: targets 0, −500, +250,
  −250 ps.
  - All delays at 90: 26 ps rms, 41 ps at most. The records are within 12 ps; the ADCs inside a record
    alternate by ±13 to ±36 ps.
  - Calibrated the same way: 1.3 to 1.7 ps rms, 2.7 to 3.8 ps at most (records at −499.5, +250.0, −249.4 ps):

    | `lc584 delay` channel | ADC 0 | ADC 1 | ADC 2 | ADC 3 |
    |---|---|---|---|---|
    | 1 | 93 | 75 | 92 | 74 |
    | 2 | 103 | 78 | 104 | 75 |
    | 3 | 103 | 81 | 105 | 85 |
    | 4 | 93 | 80 | 91 | 81 |

  - The two sets differ, so each interleave mode needs its own. The firmware keeps one set of curves per mode
    ("no", "2c", "4c", docs/03 §1.1).
- **The merged record** (four buffers of 40,000 in the order 2, 4, 1, 3; 158,688 samples = 608 periods of the
  square wave):
  - Internal square wave at 8 GS/s: step 117 counts, rising edge 0.64 ns (10 to 90 %), falling edge 1.41 ns.
    At 2 GS/s the rising edge read 0.55 to 0.93 ns, by where the samples fell (§11.11).
  - Edge time of each ADC against the mean (fit on the edges): −95 to +70 ps with the delays at 90, −10 to
    +13 ps with the codes. The ADC of sample 3 in record 1 stays 12 ps late in every record taken. Probably
    its response differs a little, which the line phase does not see [inferred].
  - Single shots of the merged record. Top: one rising edge of the internal square wave, with the delays at 90
    and with the codes above. Bottom: the CAL BNC's 25 ns pulse through the channel 2 BNC (÷10, ×2), with the
    codes:

    ![8 GS/s, one input: edges before and after the delay calibration; the CAL BNC pulse](../img/lc584_8gs_one_channel.png)
  - **Images.** A mismatch between the 16 ADCs puts copies of every harmonic of the signal at multiples of a
    sixteenth of the sample rate from it. Sum of the 15 images of a harmonic against that harmonic:

    | Harmonic of 30.65 MHz | 1 | 3 | 5 | 7 | 9 |
    |---|---|---|---|---|---|
    | 8 GS/s, delays 90 | −38.4 dB | −29.3 dB | −25.5 dB | −22.5 dB | −20.3 dB |
    | 8 GS/s, codes | −45.1 dB | −42.3 dB | −40.2 dB | −39.1 to −40.0 dB | −36.8 to −39.7 dB |
    | 4 GS/s, delays 90 | −41.9 dB | −35.8 dB | −32.1 dB | −29.4 dB | −27.3 dB |
    | 4 GS/s, codes | −44.0 dB | −41.8 dB | −40.9 dB | −40.5 dB | −39 dB |

    - With the delays at 90 the images grow with the frequency, as a timing error makes them. With the codes
      they are flat near −40 dB. What is left is mostly the gain of the 16 ADCs, which differs by −1.3 to
      +1.0 %. Their offsets (−2.6 to +3.2 counts) add fixed lines. The gain and offset trims were all at 0x200.
  - Noise on the flat parts, with the offsets and gains taken out: 0.95 to 1.0 counts rms, as at the lower
    rates.
  - On the edges the samples scatter by 6.4 to 7.5 counts rms round the mean waveform. One record of one
    digitizer shows the same, and neighbouring samples move together (correlation +0.93). So it is jitter of
    the DDS square wave against the sample clock, about 70 ps rms, and not of the sampling [inferred].
- **A signal through a BNC at 8 GS/s.** B alone (0xFFFFE5E5, 0xAA), front end B at ÷10 DC ×2 (0x547E00), offset
  DAC 0x1FFF, the cable from the CAL BNC on the channel 2 BNC. Taken with the 8 GS/s codes, which were made
  with front end A and the internal signal, and with all delays at 90.
  - The calibrator has to be off (latch 0x00 and `lc584 cal off`): its signal reaches the ADCs in every relay
    state (§11.4). A first try with it on was of no use. With it off no DDS line is left (0.05 counts at
    most).
  - The CAL BNC signal is locked to the sample clock (§11.6): 8 MHz is 1000 points per period and 2 MHz is
    4000. So the periods of one record laid over each other give the waveform at 125 ps per point, with a
    noise of 0.1 to 0.3 counts. A point then comes from the same one or two ADCs every time, and the ADC
    offsets make a pattern of 16 or 8 points (up to 3.4 counts). It was taken from the flat parts and
    subtracted.
  - **Record timing from this signal.** On an edge a wrong record time shows as a ripple of four points (0.03
    counts per ps). Each record against its target:

    | Delays | Record 1 | Record 2 | Record 3 | Record 4 |
    |---|---|---|---|---|
    | all 90 | +66 ps | +38 ps | −31 ps | −73 ps |
    | 8 GS/s codes | +4 ps | −6 ps | −2 ps | +4 ps |

    - Mean of four signals (the square wave at 8 and 2 MHz, the pulse at both). A single record is within
      12 ps of it.
    - With all at 90 this is the error that the DDS line gave (+58, +39, −28, −69 ps). **So the codes made
      with the internal signal through front end A hold for a BNC signal through front end B:** 55 ps rms
      becomes 4 ps.
    - The largest step between neighbouring points on the edge is 4.3 to 4.5 counts with the codes and 8.9 to
      9.1 counts with all at 90. The step of the signal is 64 counts.
  - **The CAL BNC edge at 125 ps per point** (÷10 ×2, with the cable), in % of the step against the time after
    half level:

    | Time, ns | −1 | −0.5 | 0 | 0.5 | 1 | 2 | 3 | 5 | 10 | 20 | 30 |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Rising, % | 8 | 27 | 50 | 66 | 71 | 72 | 76 | 85 | 91 | 97 | 100 |
    | Falling, % left | 92 | 72 | 48 | 32 | 28 | 29 | 23 | 15 | 9 | 3 | 1 |

    - A fast part of about 70 % of the step (10 to 60 % in 1.1 to 1.2 ns), a flat stretch from 1 to 2 ns, then
      a slow part of 20 to 30 ns. Both edges, both frequencies and the pulse show the same.
    - 10 to 90 % is 10.3 to 10.7 ns. §11.11 gave 7.8 and 6.0 ns at 2 GS/s; the value depends on where the top
      is taken on the slow part.
    - The internal square wave has no slow part, and it does not pass the ÷10 attenuator. Whether the slow
      part comes from the CAL driver, the cable or the compensation of the attenuator is [open]. The same
      signal through ÷1 with a lower CAL level would tell [not done].
  - **Square wave:** step 64.3 to 64.4 counts for 1.00 V; high for 251.0 of 500 ns at 2 MHz and for 63.8 of
    125 ns at 8 MHz.
  - **25 ns pulse** (latch 0x20): with DV 0x08 (2 MHz) it is 26.4 ns wide at half level and reaches the level
    of the square wave. With DV 0x00 (8 MHz) it is 11.05 ns wide and reaches 88 % of it. Why the width
    follows DV is [open].
  - Noise of single samples against the mean waveform at this gain: 1.3 counts rms.
- **Left on the instrument:** as before the test. Four channels (0xEDEEF5F6, 0x66), CS 0x04, divider code
  0x72, front ends ÷10 DC (offset DACs 0x1FFF, gain 0x1000), trims 0x200, all 16 delays at 90, calibrator off,
  CAL BNC at 1 kHz and 1.00 V. `lc584 acq` runs as before.
- **Open:**
  - Which digitizers the firmware delays for 8 GS/s, and its targets for each mode [not read]. The choice
    here (digitizers 3 and 4 late) keeps the order 2, 4, 1, 3 of ENPP 2.
  - The codes are in a host script only. A channel mode with its rate, the merge of the buffers and a delay
    calibration in the firmware need a new build.
  - How the codes hold over time and temperature: they were checked on the same day only.
  - Gain and offset trims of the 16 ADCs at these rates; they set the −40 dB of the images.
  - The latency value and the trigger position at N = 1.
  - N = 16; the ADC pattern at N = 2 with ENPP 2; a two-channel word at N = 1 (4 GS/s on two inputs).
  - The slow part of the CAL BNC edge; the width of the pulse against DV.

## 11.19 The slow time bases: the MCG426's ÷80 and ÷160 and the MTB411 divider (2026-12-20)

- **Before:** the clock never ran slower than 100 MS/s (MCG426 ÷40, the slowest divider measured in §11.10). A
  slower time base read every n-th sample of a 100 MS/s record, the screen said 100 MS/s at every setting, and the
  record (at most 98,976 samples) ended short of the screen above 100 µs/div.
- **Now (firmware 1220-1830, deployed over the USB link, cold reset, `ad init`, `ad reset 0`, `id`, `lc584 init`):**
  - `lc584_rate_best()` knows the MCG426's ÷80 (code 0x74, 20 ns) and ÷160 (0xF6, 40 ns) of 9.3.0's table, and
    from 50 ns on every period of 25 ns × M through the MTB411: MCG426 code 0x7D (÷100), CS.ENMTB (bit 3) and the
    MTB411's FD (+0x28, 32 bits) = M − 1 (docs/04 §3.1, docs/chips/lc584/mtb411.md §3.4).
  - `lc584_acq_arm()` writes them in 9.3.0's order (docs/04 §3.3): FD 0xEE, the code, CS with ENMTB set or clear
    (read back first, so that ENPP stays), then the MTB411's FD. CS keeps ENMTB clear for the MCG426's own codes.
  - `tb584` takes the longest period that divides the one asked for and is no longer than 10 ns, or than a record of
    10,000 samples allows: 100 MS/s up to 10 µs/div at the screen's 100 points a division, then 50 MS/s at 20 µs/div,
    20 MS/s at 50 µs/div, 1 MS/s at 1 ms/div (an LC584 set to a 10 k record does the same, docs/04 §3.1). The
    record is ten times the screen's points; the frame is every tenth sample.
- **On the instrument [measured]:** the CAL BNC cabled to BNC 1, 1 V square, 200 mV/div, trigger on BNC 1 at
  0 div; `tools/slowtb584.py` asks for each time/div as the screen does (`tb584 <tdiv / 100> 1072`) and times
  the CAL wave's edges, about five periods on the screen:

  | Time/div | Rate (divider) | Frame | CAL | Measured |
  |---|---|---|---|---|
  | 10 µs | 100 MS/s (40) | 15 ms | 50 kHz | −0.000 % |
  | 20 µs | 50 MS/s (80) | 12 ms | 20 kHz | −0.001 % |
  | 50 µs | 20 MS/s (MTB, M = 2) | 15 ms | 10 kHz | +0.000 % |
  | 100 µs | 10 MS/s (M = 4) | 17 ms | 5 kHz | +0.000 % |
  | 200 µs | 5 MS/s (M = 8) | 14 ms | 2 kHz | +0.000 % |
  | 500 µs | 2 MS/s (M = 20) | 25 ms | 1 kHz | +0.000 % |
  | 1 ms | 1 MS/s (M = 40) | 34 ms | 500 Hz | +0.000 % |
  | 2 ms | 500 kS/s (M = 80) | 54 ms | 500 Hz | −0.000 % |
  | 5 ms | 200 kS/s (M = 200) | 120 ms | 500 Hz | +0.001 % |
  | 10 ms | 100 kS/s (M = 400) | 229 ms | 500 Hz | +0.000 % |
  | 20 ms | 50 kS/s (M = 800) | 447 ms | – | – |
  | 50 ms | 20 kS/s (M = 2000) | 1.10 s | – | – |
  | 100 ms | 10 kS/s (M = 4000) | 2.18 s | – | – |

  - Every frame triggered, 1072 points = 10.72 divisions: the trace fills the screen at every setting.
  - ÷160 alone (`tb584 400 1072`, 40 ns, 10 kHz CAL): 9999.9 Hz.
  - A frame is the record and as much again for the trigger search, then the transfer: from 1 ms/div up the
    fill time sets it (2 × 10.72 divisions).
  - So the MTB411's divider, its FD and ENMTB work as read from 9.3.0, from M = 2 to 4000; the trigger position
    and the readout needed no change.
- **Open:** slower than 100 ms/div (`tb584` takes 1 ms a point at most; a frame there would take 4 s and more:
  roll mode, docs/20 §6 item 2); the faster settings still read 100 points a division of their own rate (an LC584
  with a 10 k record would sample at up to 2 GS/s from 5 µs/div down).

## 11.24 Channel Use: two inputs at 4 GS/s, one at 8 GS/s, 8 M records (2026-12-24)

Firmware 1224-1426, `lc584_use()`; the CAL output on BNC 1, the other inputs open. `tools/use584.py`: 0 bad.

- **Routing:** all eleven choices (each input alone, each pair, all four) at every rate they have bring the right input
  to the right record: the square wave on input 1 only, the open inputs flat at the offsets set for them. That settles
  the pairs not tried in §11.9 and **a two-channel path word at N = 1 (4 GS/s on two inputs)**.
- **The trigger's place** (edge less trigger, 30 records each) with 9.3.0's latencies 30, 46 and 60:

  | Inputs | 8 GS/s | 4 GS/s | 2 GS/s | 1 GS/s |
  |---|---|---|---|---|
  | four | – | – | +125 ps, sd 18 | +217 ps, sd 53 |
  | two | – | −95 ps, sd 20 | −13 ps, sd 24 | +16 ps, sd 52 |
  | one | +30 ps, sd 16 | +3 ps, sd 18 | −18 ps, sd 23 | +1 ps, sd 55 |

- **Records** of 1 M to 8.16 M on one and two inputs, trigger at 10, 50 and 90 %: every edge in its place. A frame of
  1024 points from 2 M × 4, 4 M × 2 or 8 M × 1 takes 0.33 s, a short one at 8 GS/s 3 ms.
- **The ADCs** (`tools/ilvcal584.py`, the internal 30.65 MHz square wave, §11.12's method), before and after the
  corrections; rms over the 16 ADCs:

  | Set | Time, ps | Gain, % | Offset, counts |
  |---|---|---|---|
  | 4f: four inputs, 2 GS/s | 22.6 → 1.4 | 0.20 → 0.03 | 1.25 → 0.06 |
  | 2f: two inputs, 4 GS/s | 4.3 → 1.1 | 0.24 → 0.02 | 1.67 → 0.05 |
  | 1f: one input, 4 GS/s | 3.0 → 1.4 | 0.21 → 0.03 | 0.69 → 0.05 |
  | 1ff: one input, 8 GS/s | 3.7 → 1.8 | 0.27 → 0.03 | 1.40 → 0.03 |
  | 2: two inputs, up to 2 GS/s | about 26, left | 0.20 → 0.03 | 0.99 → 0.07 |
  | 1: one input, up to 2 GS/s | about 30, left | 0.23 → 0.03 | 0.70 → 0.06 |

  - Times of 2f are inside each pair of digitizers. The time between the two pairs is not measured.
  - **At N = 2 with ENPP 2 the ADCs' times are not constant:** a pattern of ±40 to ±100 ps over four samples, which
    moves by two samples from one acquisition to the next (the open point of §11.12). At N = 1 there is none. So no
    delay setting removes it, and the sets 1 and 2 keep the nominal delays.
- **The internal calibration signal reaches the inputs one after the other:** input 2, 3 and 4 see it 0.42 to 0.47,
  0.79 and 1.23 ns after input 1, in every mode. It cannot align inputs with each other.
- **The calibration oscillator (CALOSC bit 4) has to be off for normal use:** left on, its signal reaches every input
  in the normal front-end position, over the whole ADC range at 200 mV/div. `calbnc` leaves the bit alone, as the CAL
  BNC has another source; `lc584 cal off` clears it.
- **Saved** on the BBB's card (`cal save`, file version 4). Firmware up to 1224-1401 reads version 3 at most: for it
  the file from before is `/sd/cal584_v3.bin`, to be copied back over `cal584.bin`.
