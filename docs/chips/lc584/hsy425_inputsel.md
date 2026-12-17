# HSY425 switchyard and `digitizerInSel` — ADC input routing

Status: register reference, 2026-11-16; measured on the instrument 2026-12-13. Firmware 9.3.0. Tags: **[read]**,
**[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]**.

## 1. The parts

- **HSY430** "Interleaving Channel" switchyard board [manual §4.2.6]. The firmware object is named
  **HSY425** (`Hsy425_ctor` 0x9b2a8) [read]. Same function, different numbers; whether they are different
  parts is [open].
- Channel modes [manual §4.2.4]: 4-channel (one ADC pair per input), 2-channel (ch 2/3 inputs, ADCs
  combined), 1-channel (PP096 adapter, all 4 ADCs).
- **The firmware builds the HSY object only when Ser_SDROV bit 7 = 1** (`FUN_000d6ca8` → `BoardConfig_read`
  8c9bc → HA vt+0x1C → `HaChannels_ctor` c84e0) [read]. Otherwise it builds the plain input selector.

## 2. Registers

| Register | Address (strobe) | Width | Object | Tag |
|---|---|---|---|---|
| HSY425 path word | 0x3441_6000 (`_TRSY`) | 32 | `Hsy425_ctor` 9b2a8 (`hw_ser_TRSY_2`) | [read][schematic] |
| digitizerInSel | 0x3441_8000 (`_TRAD`) | 8 | `InputSel_ctor` c0624 (name "digitizerInSel") or `InputSelHsy_ctor` c017c ("fdigitizerInSel") | [read][schematic] |

Both are write-only serial registers, MSB first, flags 0x3A, write-on-change [read].

### 2.1 HSY425 path words [read: `9b2a8`, selector `9b530`]

| Mode | Channels | Path word |
|---|---|---|
| 0 | A only | 0xFFFFE6E6 |
| 1 | B only | 0xFFFFE5E5 |
| 2 | C only | 0xE6E6FFFF |
| 3 | D only | 0xE5E5FFFF |
| 4 | A+B | 0xFFFFE5E6 |
| 5 | A+C | 0xE6FFFFE6 |
| 6 | A+D | 0xE5FFFFE6 |
| 7 | B+C | 0xE6FFFFE5 |
| 8 | B+D | 0xE5FFFFE5 |
| 9 | C+D | 0xE5E6FFFF |
| 10 | A+B+C+D | 0xEDEEF5F6 |

Mode = table 0xC0590[A·8 + B·4 + C·2 + D] from the active-channel flags (`InputSel_configure` c0258); with
the external adapter (`FUN_000e5108`) it is the fixed byte at 0xC0596 [read].

### 2.2 digitizerInSel, HSY variant (`c0258`, table 0xC05CC) [read]

| Mode | 0 A | 1 B | 2 C | 3 D | 4 AB | 5 AC | 6 AD | 7 BC | 8 BD | 9 CD | 10 ABCD |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Value | AA | AA | 55 | 55 | AA | 5A | 5A | 5A | 5A | 55 | 66 |

The same call also sets each channel's FE output routing mode from table 0xC05A0 (4 bytes per mode) [read]:
3 for a channel alone; 1 for the first and 2 for the second of two channels; 1, 2, 1, 2 for four. A channel
that is not active gets 0.

### 2.3 digitizerInSel, plain variant (`c06e4`, vtable 0xC09E0) [read]

- Row = table 0xC09FC[mode] = {5, 7, 7, 8, 4, 5, 6, 7, 8, 9, 10}.
- Row table 0xC0A08, 9 bytes per row: bytes 0/2/4/6 = FE routing mode of A..D, bytes 1/3/5/7 = select bits.
  digitizerInSel = OR of the select bits of the first N channels (N = channel count `DAT_00308b48`).

| Row | FE routing A, B, C, D | digitizerInSel (4 ch) |
|---|---|---|
| 0–3, 7 | 0, 3, 3, 0 | 0xA5 |
| 4, 5, 9 | 3, 0, 3, 0 | 0xAA |
| 6 | 3, 0, 0, 3 | 0x5A |
| 8 | 0, 3, 0, 3 | 0x55 |
| 10 | 1, 2, 1, 2 | 0x66 |

- So 4-channel → 0x66 and B or B+C → 0xA5, which matches the manual figures (0x66, 0xA5) [read][manual].
- docs/00 / docs/04 give 0x66 / 0xA5; docs/01 gives 0x66 / 0xAA / 0x55 / 0x5A. Both are right: the first set is
  the plain variant, the second the HSY variant [read].
- The mode index used for the row is a byte at +0x11 of the channel-set object [read]; that it uses the same
  0..10 coding as §2.1 is [inferred].

### 2.4 Four-channel mode on the instrument [measured 2026-12-13]

Path word 0xEDEEF5F6, digitizerInSel 0x66, front-end routing 1, 2, 1, 2 (out0 on frames 0 and 2, out2 on 1 and 3).
Found by switching one front end off, and by stepping one offset DAC, with the others left alone:

| Front-end frame (`_TRFE`) | Record (MTC428 buffer, digitizer trim frame) |
|---|---|
| 0 (A) | channel 1 (`_TRAD_A`) |
| 1 (B) | channel 3 (`_TRAD_C`) |
| 2 (C) | channel 2 (`_TRAD_B`) |
| 3 (D) | channel 4 (`_TRAD_D`) |

- So in this mode the switchyard crosses the two middle channels between the front ends and the digitizers.
- A signal on the channel 1 BNC shows in record channel 1 only: that BNC is on frame 0 (front_end.md §3.4).
- A signal on the channel 2 BNC shows in record channel 3 only: that BNC is on frame 1 (docs/12 §11.6).
  - So the frames follow the BNC numbers, and the buffer that our software calls record channel 3 holds the
    channel 2 BNC.
- A signal on the channel 3 BNC shows in record channel 2 only: that BNC is on frame 2 (docs/12 §11.7).
- A signal on the channel 4 BNC shows in record channel 4 only: that BNC is on frame 3 (docs/12 §11.8).
  - The crossing belongs to the four-channel path word. The other path words give other records (§2.5).
- Our software: `LC584_FE_REC(k)` in `sw/model/model.h`.
- Other routing bits and other path words: §2.5.

### 2.5 Two channels and one channel on the instrument [measured 2026-12-13]

- **Signals:** a 1 kHz square wave on the channel 1 BNC (frame 0, "A"); the CAL BNC at 10 kHz on the channel 4
  BNC (frame 3, "D"). The BNCs of channels 2 and 3 are open. All front ends at ÷10 DC, 100 MS/s, no interleave
  clock (MCG ENPP 0). Every value written is one of the firmware tables.

  | Path word | digitizerInSel | Front-end outputs A..D | Record 1 | Record 2 | Record 3 | Record 4 |
  |---|---|---|---|---|---|---|
  | 0xEDEEF5F6 (four channels) | 0x66 | 1, 2, 1, 2 | BNC 1 | open BNC | open BNC | BNC 4 |
  | 0xEDEEF5F6 | 0x66 | 3, 2, 1, 3 | BNC 1 | open BNC | open BNC | BNC 4 |
  | 0xEDEEF5F6 | 0x5A | 3, 0, 0, 3 | BNC 1 | – | – | BNC 4 |
  | 0xE5FFFFE6 (A+D) | 0x5A | 3, 0, 0, 3 | BNC 1 | BNC 1 | BNC 4 | BNC 4 |
  | 0xE5FFFFE6 (A+D) | 0x5A | 1, 0, 0, 2 | BNC 1 | BNC 1 | BNC 4 | BNC 4 |
  | 0xFFFFE6E6 (A alone) | 0xAA | 3, 0, 0, 0 | BNC 1 | BNC 1 | BNC 1 | BNC 1 |
  | 0xE5E5FFFF (D alone) | 0x55 | 0, 0, 0, 3 | BNC 4 | BNC 4 | BNC 4 | BNC 4 |
  | 0xEDEEF5F6 | 0xA5 | 3, 0, 0, 3 | – | – | – | – |
  | 0xEDEEF5F6 | 0xAA | 3, 0, 0, 3 | BNC 1 | – | – | – |
  | 0xEDEEF5F6 | 0x55 | 3, 0, 0, 3 | – | – | – | BNC 4 |

- **With two channels, each one fills two adjacent buffers:** the first records 1 and 2, the second records 3
  and 4. With one channel it fills all four.
  - This is the user's explanation of the crossed middle channels: the memory of two adjacent buffers is
    combined, and in the four-channel mode the channel 1 and 2 BNCs keep the first buffer of each pair (1 and 3).
- **The path word does the routing.** The select value alone, with both outputs of a front end on, brings no
  second record. With the path word of A+D one output of each front end is enough.
- **The two records of a pair are sampled at the same instants:** their edges are on the same sample ±1.
- **The four digitizers have the same gain within 0.6 %.** Steps of the four records with the same input: 106.61,
  106.05, 106.68, 106.14 counts (BNC 1); 33.70, 33.56, 33.47, 33.58 (BNC 4). Offsets differ by up to 2.3 counts.
  - So the 10 % between the volt scales of the channels (docs/12 §11.8) comes from the front ends.
- **Both outputs of a front end on** lower its level by 0.3 % (106.96 → 106.62 and 33.68 → 33.58 counts).

**A model that fits every row [inferred]:**

- The path word has one byte for each of four switch units: unit 0 in bits 7..0, unit 3 in bits 31..24. 0xFF is
  a unit that is off.
- Units 0 and 1 take front end A or B (low bits 10 or 01). Units 2 and 3 take C or D (10 or 01).
- Unit 0 gets the out0 of A or B, unit 1 their out2. Unit 2 gets the out0 of C or D, unit 3 their out2. (This is
  from the routing values of the tables; one output alone was tried only for A+D.)
- The digitizers of records 1 and 2 choose between units 0 and 2. Those of records 3 and 4 choose between units
  1 and 3.
- digitizerInSel has two bits for each record: record 1 in bits 1:0, record 4 in bits 7:6. 10 takes the unit of
  A or B, 01 the unit of C or D.
- With the bytes 0xE6 and 0xE5 a unit drives both of its digitizers. With the bytes of the four-channel word it
  drives one: unit 0 (0xF6) record 1, unit 1 (0xF5) record 3, unit 2 (0xEE) record 2, unit 3 (0xED) record 4.
  The bytes differ in bit 4 (units 0, 1) and bit 3 (units 2, 3).
- **Two more modes were measured afterwards and fit the model** [measured 2026-12-13, docs/12 §11.10]. The
  square wave was on the channel 1 BNC, the CAL BNC on the channel 2 BNC:
  - A+B (0xFFFFE5E6, select 0xAA, front-end outputs 1, 2, 0, 0): the channel 1 BNC in records 1 and 2, the
    channel 2 BNC in records 3 and 4. The model gave this before the test;
  - B alone (0xFFFFE5E5, select 0xAA, outputs 0, 3, 0, 0): the channel 2 BNC in all four records.
- Not measured: B+C (0xE6FFFFE5, select 0x5A; the two-channel mode of the manual). The model gives the channel 2
  BNC in records 1 and 2, the channel 3 BNC in records 3 and 4.

### 2.6 The interleave clock with these modes [measured 2026-12-13]

- MCG CS.ENPP spreads the sample clock over the digitizers (mcg426.md §3.3, docs/12 §11.10).
- **ENPP 0:** all records of an input hold the same samples (within 0.1 ns).
- **ENPP 1 with a two-channel word:** the two records of an input are sampled in turn, each at half the clock
  rate. Record 2 takes the sample of an index one clock before record 1, record 4 one clock before record 3.
- **ENPP 2 with a one-channel word:** the four records are sampled in turn, each at a quarter of the clock rate.
  At one index the order is record 2, 4, 1, 3.
- **ENPP 1 with a one-channel word** (the 8 GS/s case, docs/12 §11.12): records 1 and 3 are sampled together,
  records 2 and 4 one clock before. At N = 1 the clock period is 250 ps. With digitizers 3 and 4 set 125 ps
  late by their delay DACs the order at one index is again record 2, 4, 1, 3, now 125 ps apart.
- So one record of an input is the buffers merged in this order: 2, 1 (or 4, 3) for two channels and 2, 4, 1, 3
  for one channel [inferred from the sample times; the firmware's merge was not read].

## 3. Defaults

No value is written at construction; the first `configure` call sets both registers [read].

## 4. Open questions

- HSY430 vs HSY425 naming; what SDROV bit 7 physically reports (an HSY board present?) [open].
- The path words and digitizerInSel: §2.5 has a model for the low bits of each byte and for the select bits.
  The upper bits of the path bytes, and the modes with a signal on the channel 3 BNC (B+C, C alone), are [open].
- The 8 GS/s case: measured with A, B and D alone (docs/12 §11.12). The clock gives two phases and the delay
  DACs of the digitizers the 125 ps (§2.6). Which digitizers the firmware delays is [open].
