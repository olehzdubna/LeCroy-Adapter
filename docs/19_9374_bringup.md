# 19 — 9374 bring-up with the rev C adapter

The user's 9374 is fitted with the same rev C adapter as the 9304: C21 is cut and `_BWT1..4` are driven. The
firmware reference is the CPU3 build 8.2.2 (`extracted/9374/app_decompiled.c`), which also runs the user's 9304.
The schematic reference is docs/09.

## 1. First power-up (2026-11-18), C21 floating

- **Adapter.** `ad init` and `ad reset 0` give STATUS `ae`, the same idle value as on the 9304.
- **Address map.** Read-only probes, 16-bit unless noted:

  | Range | Result | Reading |
  |---|---|---|
  | 0x0200–0x02FF | answers | buffer memory, ch 1–4 at +0x40_0000 |
  | 0x0300_0000 (and 0x0308_0000, byte or word) | silent | MCL404 DAC write-only, as on the 9304; no PCD8584 answer at 0x0308 |
  | 0x0310 | answers | firmware pointer 0x0310_0000 |
  | 0x0320_0000 / **0x0320_0006 (byte)** | silent / **answers** | `_SWREG` → A708 time-base mode register |
  | 0x0330–0x037F | answers | firmware literals 0x0330_0000 and 0x0370_0000 (probe); 0x0340–0x0360 possibly aliases |
  | 0x0380–0x03FF | silent | |

  AVENUE-A decodes even though `_CCPU` (C21) floats. A wire from U5 pin 13 (PP1) to C21 should still go back
  before anything depends on it; it is harmless on the 9304, where C21 is not connected.
- **`id`.** 0x02C0 answers, 0x0310 answers and 0x0370 answers, which gives class 8 ("935x", the 9350/9370
  family). There is no 9374-specific branch yet.
- **Front panel.** `fp init` returns version 0c with no errors, the same as the 9304 (J2 is identical).
- **Writes.** `beep` (0x0320_0006 bit 2, A708 D2 BUZZER) is heard.
- **Buffer memory is read-only from the CPU in this state.**
  - 0x0200_0000..0E read 8000.
  - From +0x10 the data alternates 2500/3200; channels 2 and 4 start with ab00. These look like two interleaved
    ADC codes (MDX416 demux) left from the last capture.
  - The 9304 sizing writes (`mem n`) are ignored, so `mem` reports a "wrap" at +0x200. That is not a real size.
  - CPU writes need the 9374's write control (MTB411/MDX416, docs/09 §3.5), so the memory option (9374 vs 9374L)
    has to come from the 8.2.2 firmware's method.

## 2. 8.2.2 firmware: identification and pointers

- **Identification** (`FUN_10037bd8`):
  - 0x02C0_0000 must answer; otherwise option NO_3 (no acquisition card) is set.
  - Then `FUN_10037a7c`:
    - 0x0370_0000 silent → class 7, plus a write of 55aa to 0x02D0_0000.
    - Otherwise the firmware reads 8 bits from serial device **0x0140_1000**, mode 0x39 (`_STRA` before,
      deselect after, MSB first; our `ser` defaults). Bit 7 = 1 → class 10. Otherwise it reads **0x0140_3000**:
      bit 7 = 0 → class 8, 1 → class 9.
  - Class to model, from the string table: 5 9310, 6 9320, 7 9360, 8 9350, **9 9370**, 10 9380.
  - **Measured on the user's 9374:** 0x0140_1000 = 00, 0x0140_3000 = ff, 0x0140_4000 (16 bits) = 8000. This gives
    **class 9 = 9370 family**. 0x0140_4000 is not ff, so the firmware's error 0x20 is not raised.
- **Hardware options** are a 50-entry table at 0x10184ce4 (0x1c bytes each: flag, ..., name, text). `FUN_100ce596(n)`
  sets entry n. The probe can set:
  - 0x05 CKIO (external clock + trigger out);
  - 0x1B CLBZ (CAL options + buzzer);
  - 0x20 CKTR (9350A rear-panel BNCs);
  - 0x24 I2C (I2C + 8-channel watchdog DAC);
  - 0x25 NO_3 (no acquisition card).

  None of these is the memory length. "Acquisition Memory size: %s" comes from configuration variable 0x13
  [open].
- **Main-board pointers** (`FUN_100367xx`, when no PowerPC option): 0x0330_0000 (two pointers) is the MTB411
  register block (status byte at +1, words at +0x0A/+0x0C/+0x1A/+0x1C, longs at +0x20/+0x24). 0x0320_0000 is
  6 bytes written in a row (`FUN_1000b2e4`, timing words). 0x0310_0000 gets one 16-bit write of `x | 0x43e`,
  then +2 = 0, at acquisition start (`FUN_1002edb4`). The 8-bit control register is 0x0320_0006, and the DAC is
  0x0300_0010..1E and 0x0300_0056.

- **Buffer sizing** (`FUN_100363xx` → `FUN_10035f6c`): the same pattern method as 6.7.0. The pattern is at
  0x10161350 and the step is 512 bytes. The size table (0x101619ec) runs 2 K … 2 M points. For class 9 the search
  starts at index 0x0C (64 K), or 0x11 (2 M) when config field +0x2c of `FUN_1003818c()` is set; that field
  also turns on a 10-word pattern and a byte 0x04 write to each channel's control register first.
- **Per-channel tables** (0x101613c4 / d4 / e4):
  - buffers 0x0200/0240/0280/02C0_0000;
  - control registers **0x0310/0314/0318/031C_0000** (= `M93_ACQCTL`);
  - DAC gains 0x0300_0000/4/8/C.

### 2.1 Buffer reads on the 9374 (2026-11-18, measured)

- MTB411 registers read correctly with normal reads (the 9304 needed the fixed-time read). Status +0x01 = `0a` (idle).
- 0x0310_0000 reads 0000 0000 8000 8000; `wb 3100000 4` makes it 0400 0400. Restored to 0 afterwards.
- **The buffer does not behave like addressed SRAM:**
  - Channel 1 reads 8000 at +0x00..0F and at 0x023F_FFF0. Everywhere else (+0x10, +0x400, +0x1000, +0x10000,
    +0x100000) it reads 2500 3200 alternating by word.
  - Channel 2 reads ab00/da00 alternating, also at +0.
  - Byte reads give the same byte on both lanes.
  - Writes (with and without the 0x04 control byte) change nothing.

  So the CPU probably reaches the SRAM through the MDX416, with the high address coming from the MTB411 MEMADD
  counter (MA6..MA21), not from the CPU address. Read-out would then go block by block through the time base.
  **Next:** 9374 manual 4-13..4-15 and the memory/MDX416 sheets (7-79 …) for the CPU read/write path.

### 2.2 Memory path from the 9374 manual (4-13..4-15, 7-51..7-53, 7-79..7-85) [schematic]

- **Two memories per channel.**
  - **ADC memory** is on the RAM board at J500/J501: 50 K points (9374), 250 K (M), 500 K (TM), 2 M (L). It is
    written 64 bits wide from the MDX416. Its address MA5..21 comes from the MTB411 (MEMADD), or from the CPU's
    DA5..21 when BMAOE is active. Bank WE/OE come from ARTERE-B and the write control (MACQ, CK8).
  - **Buffer memory** is 128 KB per channel: A1900/A1901 128K×8 SRAMs on ADCD0..15, addressed by BUFA1..17,
    WE = `_WBUFH/L_x`, OE = `_REBUF_AB`. 74BCT623s A1902/A1903 connect ADCD to DD (enables `_EADRL/H_x`,
    direction BEAR_AB).
- **MDX416 per channel** (A505 A, A506 B, sheets 37/38):
  - CSR = `_SMDX_x`, CSM = `_SADCM`, A0..2 = DA1..3, MME = MNXE, DS = `_DAS`, R/W = DR_W, ACO = BMAOE_MD;
  - DBIO0..15 = ADCD0..15 (the same bus as the buffer SRAM); DIO0..77 = the 64-bit ADC memory bus.
- **Decode, uP control 4/5 (7-52):**
  - A36 74F139: `_SMDX` × DA22/DA23 → `_SMDX_A..D`. So **0x0310/0314/0318/031C_0000 are the MDX416 register
    blocks**, and 8.2.2's 0x043e "mode word" goes to the MDX416.
  - **A16 CHEMIN-A** (GAL; DA1, DA23, SPER0/1, `_BAS`, BR_W, `_EBA`, **MDINC, MDCPL**) → `_BUFCKE`, `_BUFCLD`,
    `_WEBUFL/H`, `_BUWALL`, `_REBUF`, `_EADR_AB/CD`, DIOE.
  - **A19 ARTERE-B** (GAL; DA1..4, DA23, SPER0/1, `_BAS`, BR_W, `_EBA`) → EADCW, `_SADCM`, `_ADCOE1/2`,
    `_WE_AB/CD`, BMADE.
  - **A44 74HCT273 on `_SVCON`** (DD8..15, cleared by `_RESET`): Q0/Q1 → **MDINC/MDCPL**, then TYP0..2, EN_AC,
    EN_BD, EN_PP. On the 9374 MDINC/MDCPL are **register bits**; on the 9304, RESINE made them from the address.
  - A41/A40/A39: per-channel buffer write enables `_WBUFH/L_A..D` from DA22/23 and `_WEBUFH/L`, plus `_BUWALL`.
- **Decode, uP control 3/5 (7-51):** A36 74F139 (PS22/PS23, EN = RUELLE `_SPERF`) → `_SDAC`, `_SIIC`, `_SVCON`,
  `_STMB`. The address of `_SVCON` is open.
- **8.2.2 reads the buffer as a plain array** from the channel base (`FUN_1000cc..`, a word loop over
  `DAT_1018ae10[ch]`), so the BUFA counter is presumably loaded at the base (`_BUFCLD`) and steps on every
  `_DAS` (`_BUFCKE`). That fits our reads, which depend only on the order of the accesses.
  - Classes 10/12 (9380 family) first write a byte to **0x0320_0007** (shadow `DAT_10178b5c`, value from bits
    26..28 of `DAT_1018ed28`). Class 9 does not.
- **Open, and the quickest way to settle it:** CHEMIN-A, ARTERE-B, AVENUE-A and RUELLE-A have no printed
  equations. Read on the T48 (tools/pal_learn.py, as for PERSIL), they would give the exact buffer/ADC-memory
  access rules.

### 2.3 Acquisition test (2026-11-18, measured)

- Our 9304 path works on the MTB411 unchanged: `tb 99`, `rec 128`, `acq 10` arm, force, stop and read EA.
  Status returns to `0a`.
- **Reads made within microseconds of the stop (inside `acq`) return live-looking data:**
  - ch1 a constant 48;
  - ch2/ch3 38/39/40/39, a 4-sample pattern;
  - the values change between acquisitions (ch2 went from ab/da to 38..40 after the first acquisition).
- **Reads a few milliseconds later** (`rh`, single or block) return the old static pattern again: 8000 in the first
  and last 16 bytes of the window, 2500/3200 (ch1/3) and ab00/da00 (ch2/4) elsewhere, with occasional noise
  (0x0203_FFF6 = 3600).
- In one run ch4 still read the old pattern inside `acq`. So the fresh data is visible only for a short time after
  the stop, and the slower readers miss it.
- Neither CPU writes nor, apparently, the acquisition update the static pattern. It looks like buffer SRAM
  contents that nothing writes, while the fresh data comes through the MDX416 (DBIO → ADCD → DD) while a
  readout state lasts [inferred].
- Timing (`ad rdfix 400/600`) and block versus single reads (`rh addr n b`) make no difference.
- **Next:** 8.2.2's readout right after the stop (`FUN_1000cc..`: checks MTB ST bit 5, then copies
  `DAT_1018ac30` words per channel from the base), and the MDX416 registers 0x0310.. (mode 0x043e, then +2).

### 2.4 ADC-BUF / `_SVCON` (0x0320_0007) and CPU writes (2026-11-18, measured)

- **0x0320_0007 is the `_SVCON` register A44** (6.7.0's "ADC-BUF control"; 8.2.2 shadow `DAT_10178b5c`). It is
  written in the apply (`FUN_1000c448(&DAT_1018ed28)`) whenever `_DAT_1018ab90` is set (classes 8, 9, 10, 12),
  with the top byte of the state word `DAT_1018ed28`:
  - bit 0 MDINC, bit 1 MDCPL;
  - bits 2..4 TYP: 1 normally; 2..6 when channels are combined (`FUN_1000e8e0`, `_DAT_1018ea88` = 2/4);
  - bit 5 EN_AC, bit 6 EN_BD (set together at init, `| 0x60000000`), bit 7 EN_PP.
- After reset it is 0, and the buffer windows show a scrambled static view (§2.3). **With `wb 3200007 64` (TYP 1,
  EN_AC, EN_BD) the data of an acquisition stays readable**: ch1 3000/3100, ch2 2700, ch3 2600/2700, the same as
  `acq` prints, stable on repeated reads. The window is the ADC memory itself: 8.2.2 `FUN_10010566` indexes
  samples 0..0x1FFFFF, with a bank flag above that.
- **The class-9 descriptor** (0x10161538, chosen in `FUN_10038100`): +0x00 0x0100_0000, +0x2c = 1, +0x30 = 0x0008_0400
  (first byte 0, so `DAT_1018ed44` = 0). With +0x2c set, the sizing:
  - writes byte 0x04 to every channel's MDX416 register (0x0310 + 0x40000·ch);
  - searches up to table index 0x11 (2 M points);
  - writes 10 words at 0xF0 + n·0x200 of **channel 4**.
- **CPU writes do reach the ADC memory**, through the MDX416, with a lane mapping not yet understood:
  - 10 words written at +0xF0 of ch4 with `_SVCON` = 01..03 read back as `9900 2a00 3600 4a00 5500 6300 7500 aa00`
    (the 8-byte row, with the last two words wrapped in), and +0x100 reads `1500 2a00`.
  - With `_SVCON` = 01 on each channel, the odd word positions keep the written data (2a00, 4a00, 6300) and the even
    ones do not. The MDX416 byte 0x04 decides whether +0x100 holds the pattern.
  - Single-word writes never showed up.
- **Next:** the in-row lane mapping (A1..A3 versus TYP and the MDX416 byte), then 8.2.2's sizing on ch4, which gives
  the memory option (9374 = 50 K … 9374L = 2 M).

### 2.5 Write pipeline and memory size (2026-11-18, measured)

- **The MDX416 commits each 16-byte row one row late.** With `_SVCON` = 0 (its boot value), 10 words written from
  row R land as words 0..7 exactly in row R+1. With 18 words, words 8..15 land in row R+2. Row R itself gets odd
  leftovers.
  - This is why 8.2.2's sizing (`FUN_10035f6c`) writes 10 words at +0xF0 and checks for `1500` at +0x100.
  - With `_SVCON` = 0x64 the read view is de-interleaved (TYP 1). Sizing and pattern tests use `_SVCON` = 0.
- **Sizing on ch4**, using 8.2.2's method with power-of-two steps:
  - setup: `_SVCON` 0, MDX416 ch4 byte 0x04, pattern `1500 … aa00` at row +0x100;
  - then a distinct marker at +0x100 + 2·S for S = 2 K … 1 M points.
  - Row 0 never changed, and all markers stayed distinct on re-read.
  - So **channel 4 holds at least 1 M points with full address decoding**. The 4 MB window (2 M samples) is the
    limit, so 8.2.2 would size it at table index 0x11 = **2 M points: a 9374L, confirmed by the user** (manual 4-13: 9374 50 K, M 250 K,
    TM 500 K, L 2 M).
- Afterwards the registers were restored: `_SVCON` 0x64, MDX416 bytes 0.

### 2.6 In the adapter firmware (2026-11-18)

- `m93xx_identify()`: when 0x0370 answers, it reads serial devices 27 and 25 as 8.2.2 does (class 8 935x, 9 937x,
  10 938x), then sets ADC-BUF (`M93_SVCON`) to `SVCON_NORMAL` (0x64).
- `m93xx_mem_size_9370()`: 8.2.2's sizing, with the one-row-late 10-word writes, `_SVCON` 0 and MDX416 byte 0x04
  during the test, both restored afterwards. `mem n` uses it on classes 8–10.
- Measured on the user's 9374L: `id` gives **937x, class 9** and sets ADC-BUF; `mem 4` and `mem 1` give
  **2,097,152 points**.

### 2.7 First signal attempt, CAL → CH1 (2026-11-18, measured)

- **8.2.2 writes the front end in two ways.**
  - `FUN_10011c5a` ("WA_lo_felogic") sends **16 bits**, for the low-end boards (and 0x0141_4000/5000).
  - `FUN_100200fa` sends **24 bits** (mode 0x3a: strobe after, deselect, MSB first) from a 32-bit per-channel shadow
    at 0x1018b890: the first three bytes are HFE419, relays, VOFF. A change in the relay byte gets a settle delay.
    The values come from per-channel setting tables (`FUN_1001f82a`), not from constants.
- **Setup tried:**
  - `ser 1410000 18 105eXX a`: HFE419 0x10 (ENA, gain 2.5, full bandwidth); relays 0x5E (HiZ ÷10 DC, manual 4-9,
    no 50 Ω); byte 3 = 00/01/02/03.
  - `_SWREG` 0x00 (CAL mux → square wave).
  - `tb 499` (5 µs/sample; `tb 4999` timed out in `acq` because each memory address holds 8 samples, so the
    pre-trigger fill is 8× longer than our 9304 timeout assumes).
- **Result:** ch1 stays at 48/49 for every byte-3 value, and earlier offset-DAC writes (0x0300_0002) did not move it
  either. So the ADC is not seeing the front end at all. The likely cause is the ADC control chain, which is still in
  its reset state:
  - `_TRAD_AB` (0x0141_9000, A503/A502 74HC594 → DAC8800 A504: DLY0..6, HOLD, OFS, GAIN of the HSH423/TDA8718,
    sheet 33);
  - the TDA8718 gain/offset at 0 would give a constant code [inferred].
- **Repeated with a known signal** (user, 2026-11-18): ch1 = 3 V 1 kHz from another scope, ch2 = the 9374's own CAL,
  both front ends HiZ ÷10 DC. Still flat: ch1 48/48/49/48 and ch2 39/39/40/39, **repeating exactly every 4
  samples**. That is a fixed per-phase code, not an input, so the S/H / ADC chain is not converting the front end:
  the ADC control has to be loaded first.
- Afterwards `_SWREG` is back at 0x60 (CAL = ground). The ch1 front end is left at HiZ ÷10 DC.
- **Next:** 8.2.2's init and apply for the ADC control (`_TRAD_AB`/`_TRAD_CD` frames) and the HFE419 defaults,
  i.e. a docs/18-style init sequence for class 9. The readout sample order follows once a signal reaches the ADC.

### 2.8 Calibration EEPROM, ADC trims, `_TRIB` (2026-11-18, measured and read)

- **PCD8584 at 0x0308_0000 + 0x100·bus answers only after its first write**, which selects its bus interface (the
  datasheet's auto-detection). 8.2.2's probe `FUN_1003838a` (bus 6: S1 ← 0x80, S0 ← 0x55, read back, S1 ← 0xA0,
  S0 ← 0x18) works: S0 reads back 0x55.
- New in the adapter firmware: `m93xx_iic_init()` and `m93xx_iic_read()` (`sw/model/m93xx_iic.c`), shell
  `iic init` / `iic rd bus dev off n`.
- **Calibration EEPROM** (bus 6, 24LC16 at 0x50..0x57): all 2 KB read and saved as
  `results/9374L/cal_eeprom_24lc16_2026-11-18.bin` (git-ignored; sha256 7887fe59…). Image version byte +1 = 0x14
  (8.2.2 accepts 10..0x3c, `CL_i2c_init` `FUN_1001cef6`). The layout is two global blocks, then four channel blocks
  0x120 apart, mostly little-endian floats. Each channel block ends with three clock-rate entries (rate in ps,
  LE short, then two trim bytes):

  | ch | 2000 ps (500 MHz) | 2500 ps (400 MHz) | 5000 ps (200 MHz) |
  |---|---|---|---|
  | 1 | 77 7e | 7e 7f | 63 58 |
  | 2 | 7e 7d | 7a 7d | 6c 56 |
  | 3 | 77 79 | 7a 7c | 6b 54 |
  | 4 | 78 76 | 7c 7b | 67 81 |
- **`_TRAD_AB`/`_TRAD_CD`** (0x0141_9000/A000; `FUN_10020d9e`, `FUN_10020e4e`):
  - 24-bit frames **[DAC8800 address][value][pair byte]**, MSB first, mode 0x3a;
  - the pair byte is initialised to 0x51 (A/B) and 0xd1 (C/D) (`FUN_10010740`) and later carries option bits
    (`FUN_100109c8`);
  - per channel index i (0..3, plus 4..7 for the second ADC): type 0 = (i&1)·2 + (i>3), type 1 = type 0 + 4,
    type 2 = (i&3)·2 + (i>3) + 8. Addresses of 8 and up go as 16-bit [addr][value] frames to 0x0140_B000, which
    docs/09 lists as not connected on the 9374-31;
  - the EEPROM rate bytes feed types 0/1 (`FUN_10020ea4`); 7-entry tables default to 0x80.
- **`_TRIB`** (0x0141_8000) = the top 16 bits of `DAT_1018ac38` (`FUN_1000cfxx`). PLL bits from the ADC clock
  period: 5 ns → 0x10 (SF400, ÷2), 2.5 ns → 0x50, otherwise 0x60 (SF500, `_SF200`). DIV = (16 − n) & 0xF, plus
  DISFD, SEXTREF, EN_1G and SECK500 from the time base and options.
- **Tried, with ch1 = external 3 V 1 kHz and ch2 = own CAL:** ch1/ch2 trims loaded from the 5000-ps entries
  (`ser 1419000 18 006351 a` …), and `_TRIB` = 0x0060. The levels moved (ch2 39 → 41.5, ch4 36 → 41), but every
  channel still reads a fixed 4-sample pattern: no signal yet.
- Restored: `_SWREG` 0x60. Left: trims as loaded, `_TRIB` 0x0060, ch1/ch2 front ends HiZ ÷10 DC.

### 2.9 8.2.2 start-up/apply trace, and the first response (2026-11-18)

Call graph from `extracted/9374/func_index.tsv`, upwards from the hardware writers:

- **`FUN_1000bfee`, the acquisition apply hub** (called from `FUN_1002e9c6` ← `FUN_1003db8c`, `FUN_1004c4a2`,
  `FUN_10050a78`). In order:
  1. `FUN_1000b8cc` when the settings changed. This does the time-base arithmetic (`FUN_1000bbe4`, `FUN_1000cee0`),
     `_SWREG` bits from 0x1015e22c[mode], and `_TRIB` through `FUN_1000d0fc` (§2.8); on the 938x also the `_TRAD`
     pair bytes (`FUN_1001083a`).
  2. For classes 8/9/10/12: the MTB411 +0x0c/+0x0d = 0, the **MDX416 byte for each channel** (0x1018ed30+ch:
     bit 2 = 8-sample rows, set for class 9), then **ADC-BUF** (`FUN_1000c448`, top byte of `DAT_1018ed28`).
  3. MTB411: +0x0e = 0, +8 = 0, +0 mode (shadow | 8), +6, +4, +0x28 FD, +2, +0x10, +0x20, +0x24; then `_SWREG`.
  4. `FUN_1000c24e` picks the readout routine (`FUN_1000ccfc` normal, `FUN_1000cbd2` roll, `FUN_1000c9e8` RIS,
     `FUN_1000c728`/`c97a` sequence), and `FUN_1000cf88` waits (44 ms when the relays changed, 200/800 ms in
     some modes).
- **Front end: `FUN_1001fb38` builds the 24-bit words; `FUN_1001f82a` → `FUN_100200fa` sends them** (§2.7). The
  default word (0x1015f170) is 0. For a high-impedance input: HZ 0x20000, `:1LZ`+`:10LZ` 0x600000, attenuation
  (table & 3) << 19, DC per coupling, gain (table & 3) << 26, `:1VOFF` << 8. **Output enable: with more than 2
  channels, channels 1/2 get ENC (S/H 2, 0x40000000) and channels 3/4 get ENA (0x10000000)**; ENB (comparator)
  is added for the trigger source.
- ADC trims: `FUN_1001c67c` → `FUN_10020ea4` (EEPROM rates → DAC8800 types 0/1, §2.8).
- **Measured:** with ch1/ch2 words 0x40 7E xx (ENC, ÷10 DC), the ADC codes follow the front end for the first
  time (ch1 45 / −45 / 5.75 / −119 for byte 2 = 00/01/02/03, ch2 saturated at 127, because its offset DAC was 0).
  - With ÷100 (0x40 6E 02/03), offsets at 0x7FFF, `rec 1024` and `tb 499`, the 4-word group means show structure:
    - ch1 (external 3 V 1 kHz) steps 54 → 55 → 62;
    - ch2 (9374 CAL) varies periodically, 47..60, with a period of about 8–9 groups.
  - Amplitude and time scale are not yet right: gain, the VOFF bits, the in-row order and the time per group are open.
- `acq` waits for the pre-trigger fill with a 9304 timeout. On the 9374 the fill takes more than 11× longer
  (`tb 999`/`rec 1024` failed, `tb 499` worked).
- Restored: `_SWREG` 0x60, `rec 128`.

### 2.10 Time base, sample order and `init9374` (2026-11-18, measured)

- **Sample order:** with ADC-BUF 0x64 the channel window holds **one sample per word, in time order**. With
  ch1 = 3 V 1 kHz the high/low runs are 8/8 words at the first setting, and the period matches the time base once
  the FD clock is known.
- **FD clock = f_PLL / (4·(16 − DIV))** from `_TRIB`, measured after the PLL settled (0.5 s and one dummy
  acquisition): 0x0060 128 ns, 0x006B 40 ns, 0x0050 162 ns, 0x005B 50 ns; also DIV 1/2/4/8/12. The sample period
  is (FD + 1) × that. So `acq`'s "slow fill" was this clock, not 8 samples per address. The ring is still
  (MTB +4 + 1) × 16 words. 0x005F (400 MHz, ÷4 = 100 MHz) and 0x006F (125 MHz) give no usable record.
- **`_TRAD` pair byte:** 8.2.2's initial 0xd1 for C/D stops acquisitions ("not ready"): bit 7 halts channel C's
  MDX416, whose DCK clocks the time base. 0x51 on both pairs works. 8.2.2 later rewrites these bytes
  (`FUN_100109c8`).
- **`_RESET` clears the trims** (A502/A503 RCLR/SRCLR, DAC8800 CLR, sheet 33), so they must be reloaded after it.
- **New firmware** (`sw/model/m937x.c`, shell `init9374`):
  - `_RESET`, identification (ADC-BUF 0x64), time base stopped, `_SWREG` 0x60;
  - MDX416 bytes 0x04;
  - `_TRIB` 0x006B (25 MHz FD clock, `regs.fd_clk_ns` = 40, which `m93xx_sample_ns()` now uses);
  - offsets 0x7FFF;
  - front ends 1 MΩ DC ÷100 (`m937x_fe_word()`: ENC on ch1/2, ENA on ch3/4);
  - trims from the EEPROM's 2000-ps entries with pair byte 0x51;
  - 0.5 s settle.
- **After `init9374`, `rec 1024`, `tb 74` (3.000 µs/sample):**
  - ch1 (3 V 1 kHz): period **1000 µs**, levels about 53 → 63 (10 counts; with the 5000-ps trims and `_TRIB`
    0x0060 it was 47 counts);
  - ch2 and ch3: **identical data** (63 µs square, presumably the 9374 CAL, although `_SWREG` 0x60 should select
    ground), so ch3's window seems to show ch2's memory;
  - ch4: noise 43..47.
- **Open:** gain and amplitude (trims per clock rate, HFE419 gain, VOFF bits); the ch2/ch3 duplication; what CAL
  outputs at `_SWREG` 0x60.

### 2.11 Channel mapping, gain bits, VOFF (2026-11-18, measured)

All runs: `init9374`, `rec 1024`, `tb 74`; ch1 = external 3 V 1 kHz (0 V low), ch2 = 9374 CAL.

- **Each window follows its own front end.** Turning off one channel's HFE419 outputs (byte 0 = 0) flattens only
  that window (ch1 49..50, ch2 41, ch3 40..41, ch4 41). So ch3's 63-µs square comes from its own path, although
  **nothing is connected to ch3/ch4** [user].
- **The ch2/ch3 63-µs square is not from ch2's BNC through its attenuator:**
  - ch2's amplitude is the same at ÷100, ÷10 and 0x5E;
  - ch2's offset DAC (0x0300_0006) moves the whole level (−23..2 at 0x6000, 78..96 at 0x9000), but the square
    stays;
  - its gain DAC (0x0300_0004) changes the amplitude (60..127 at 0x4000, 44..70 at 0xC000);
  - ch3 is unaffected by any ch2 setting.

  So it enters between the attenuator and the gain stage, in both ch2 and ch3 [inferred]. Next check: unplug the
  CAL cable from ch2 and see whether it disappears.
- **Gain bits G1G0** (ch1, ÷100): step 9.8 / 18.7 / 46.9 counts for 00 / 01 / 10, a ratio of 1 : 1.91 : 4.79 (the
  manual says ×2.5 / ×5 / ×12.5); 11 behaves like 10. The 0 V level moves with gain (52.9 / 58.6 / 65.6) because
  the offset DAC is at mid-scale, not at the calibrated zero.
- **Scale:** ÷100 at gain 2.5 is about 3.3 counts/V, and ÷10 is ten times that (3 V clips at 127). This is
  ordinary range scaling: a V/div table (attenuator × G × gain DAC 0x0300_0000 + 4·ch) still has to be calibrated,
  as `vcal` does for the 9304.
- **VOFF3 / `:1VOFF` scale the offset DAC's contribution**, not the input path:
  - with offsets at 0x7FFF, byte 2 = 00..03 changes nothing (all four channels, ÷100);
  - with ch1's offset at 0xC000 and ÷10 it moved the level a lot (45 / −45 / 6 / −119, §2.9).

### 2.12 The calibration EEPROM decoded (2026-11-18)

Layout from 8.2.2's class-9 descriptor (0x1015ebb8: three groups of {default template, field layout, size,
display handler}) and the display handlers 0x1001db14 / 0x1001dbc4 / 0x1001dde6. Ghidra left those handlers
undefined; they were disassembled with capstone. Little-endian in the EEPROM. `tools/cal9374_dump.py` prints it.

- **Group 0, header** (20 bytes):
  - lengths 20/32/255; test version u16 +4; channels +6; revision +7 (char); ECO u16 +8; work order u16 +0x0A /
    +0x0C; test date: year u16 +0x12, month +0x11, day +0x10, hour +0x0F, minute +0x0E.
  - User's board: **rev D, ECO 1108, WO 9621-0055, tested 1996-06-14 14:19, 4 channels, test version 196.**
- **Group 1, board-wide** (32 bytes): memory size u16 +0, options u16 +2, CAL levels, EXT trigger pos/neg (+0x0C,
  +0x14), EXT/10 attenuator (+0x1C), delay correction (+0x1E). On this board the first 12 bytes are 0.
- **Group 2, per channel** (0x120 bytes from 0x34, stride 0x120):

  | Offset | Content |
  |---|---|
  | 0x00 | 3 × {u16 clock period ps, u8 **gain DAC**, u8 **offset DAC**} (the `_TRAD` trims: type 0 = gain, type 1 = offset) |
  | 0x0C | s16 inter-channel delay, ps (ch2: 354; others 0) |
  | 0x10..0x1C | float attenuator ratios 50 Ω ÷10, 1 MΩ ÷1, ÷10, ÷100 (ch1: 9.733, 1.0427, 10.250, 100.88) |
  | 0x20 / 0x28 | bias pairs (u32 DAC code, float) for direct 50 Ω high / low (VOFF3) |
  | 0x30 / 0x58 | 5 pairs each: direct 50 Ω high / low (VOFF3), ±0.437 / ±0.136 |
  | 0x80 / 0xA8 | 5 pairs each: 1 MΩ to 50 Ω high / low (VOFF2), ±1.04 / ±0.47 |
  | 0xD0 / 0xF8 | 5 pairs each: direct 1 MΩ high / low (VOFF1), ±1.10 / ±0.50 |

  Each pair maps an offset DAC code to an offset value (volts at the amplifier input [inferred]); the zero code is
  near 0x8000 (ch1 direct 1 MΩ high: 0x8012).
- **What it does not hold:** a gain per V/div range. The EEPROM gives the attenuator ratios, the offset-DAC scales per
  path and the ADC trims. The volts-per-count of each range must come from a run-time calibration against a known
  level, as the 9304's `vcal` does with VCAL (candidates: the VOFF3 "DC calibration" path and the CAL levels).

### 2.13 The ch2/ch3 square was `_TRCAL` (2026-11-18, measured)

- The 63-µs square on ch2 and ch3 stays with the CAL cable unplugged from ch2 [user], so it is internal.
- The ch2/ch3 relays do switch: with all relay bits 0, ch1 shows −32..127, ch2 50..127, ch3 43..77. But the square's
  amplitude does not depend on the attenuator.
- **`_TRCAL` (0x0141_6000, 8 bits, never written so far) bit 0 = 1 removes it**: ch2 48..50, ch3 43..45. Values 00
  and 02 bring it back. 8.2.2 keeps `_TRCAL` in the top byte of `DAT_1018add4` and sets bits 0..1 at start-up
  (bit 1 from a mode, `DAT_1017abdc == 2`).
- `init9374` now writes `_TRCAL` = 0x01 (`TRCAL_NORMAL`).

### 2.14 Toward a 9374 vcal: calibration outputs and the offset stimulus (2026-11-18)

- **8.2.2's calibration** (strings `CL_measure_gain_and_offset`, `CL_match_gains_or_offsets`,
  `CL_HFE419_allocate_path_attenuations`, `CL_dac_allocate_ranges`):
  - The HFE419 family is `FUN_10020874` → `FUN_1001a972` (measure) and `FUN_10021da6` → `FUN_1001b170` (match).
  - The work goes through calibration-curve objects (points set through vtable +0x24), with acquisitions
    (`FUN_10023ab6`) measured by `FUN_10023fbc` in 1/256-count units (limits ±0x7D00). `FUN_100204dc` only batches
    the settling delays.
- **Calibration outputs:**
  - `FUN_10012040` writes `_TRCAL` (8 bits) and then the **CAL DAC 0x0300_0014** (16 bits) together.
  - 0x0300_0056 is a separate level DAC, written as (1 − x)·32767 (`FUN_1003e792`, CAL BNC setup).
  - With ch1 in the manual's "HiZ, cal 50 Ω" row (relay byte 0x0A, no LZ) the BNC is cut off (flat 53.6), but
    neither the CAL DAC (0x2000..0xE000) nor `_TRCAL` 00/01 reaches it.
- **The offset DAC as a stimulus** (ch4, open input):
  - stepping 0x0300_000E moves the ADC the same at ÷1, ÷10 and ÷100, so the offset is injected after the
    attenuator, at the amplifier;
  - counts per offset-DAC code (×10⁻³) for byte 2 = 00 / 01 / 02 / 03: **5.89 / 11.64 / 8.32 / 16.56**
    (`:1VOFF` ×1.98, VOFF3 ×1.41);
  - the EEPROM tables (§2.12) give volts per code for each path and scale (ch4 VOFF1 high −40.8 µV/code, low
    −20.2; VOFF2 high +78.4, low +39.1).
  - The ADC sensitivity from the external 3 V step (ch1, ÷100, G 2.5) is about 330 counts/V at the amplifier input
    (3.27 counts/V × 100.88).
  - **Open:** which EEPROM table belongs to which relay path and byte-2 state, so the offset step gives volts per
    count directly. `CL_HFE419_allocate_path_attenuations` and the curve setup in `FUN_1001fb38`/`FUN_10020ea4`
    should say.

### 2.15 8.2.2's calibration objects and the volts-per-count method (2026-11-18)

`FUN_1001ef80` (from `FUN_1001c67c`) builds a per-channel object at 0x1018b8c0 + 0x2A0·ch; `FUN_1001f216`,
`FUN_1001f292` and `FUN_1001f362` fill it from the EEPROM block (§2.12):

- **Attenuator lists** (`FUN_1001f216`; codes = the `:100HZ`/`:10HZ` bits):
  - 50 Ω input (+0x14/+0x18): {2 → 1.0, 1 → EEPROM +0x10};
  - 1 MΩ input (+0x1C/+0x20): {2 ÷1 → +0x14, 3 ÷10 → +0x18, 1 ÷100 → +0x1C}.
- **"FE n GAIN"** (+0x24..; `FUN_1001f292`): 3 ranges, gain codes {2, 1, 0} (G1G0) with factors {5.0, 2.0, 1.0}
  (ROM 0x1015f160/164), each a 17-point curve from gain-DAC code to relative gain (ROM 0x1015f014):
  0xFFFF 8.40, 0xEFFF 8.45, 0xDFFF 8.55, 0xCFFF 8.80, 0xBFFF 10.0, 0xAFFF 13.33, 0x9FFF 18.45, 0x8FFF 25.53,
  **0x8000 35.33**, 0x7000 48.89, 0x6000 67.66, 0x5000 93.64, 0x4000 110, 0x3000 117, 0x2000 117.5,
  0x1000 117.8, 0x0000 118. A higher code means less gain; the range is about 14:1.
- **"FE n OFFS"**: three curve sets, each with range 0 = low and range 1 = high, 5 points:
  - set +0x0F ← VOFF2 (EEPROM 0xA8/0x80), for the 50 Ω input;
  - set +0x15 ← **VOFF1 direct 1 MΩ** (0xF8/0xD0, with the bias pairs 0x20..0x2C), for the 1 MΩ inputs;
  - set +0x1B ← VOFF3 (0x58/0x30), used when the object's +0x90 flag is set.
- `FUN_1001fb38` writes the chosen offset range into shadow bit 8 = byte 2 bit 0 (`:1VOFF`): **1 = high table,
  0 = low**.
- **Check on ch4** (÷10, G 2.5, gain DAC 0x7FFF, VOFF3 = 0): offset slope / VOFF1 table = 11.64×10⁻³ / 40.8 µV
  = **285 counts/V** (high) and 5.89×10⁻³ / 20.2 µV = **292 counts/V** (low), at the amplifier input. The two
  tables agree within 2.5 %. ch1's external 3 V step gave about 330 counts/V (other channel, nominal source).
- **vcal plan for the 1 MΩ ranges:** per channel and G code, measure counts per offset-DAC code with `:1VOFF` = 1
  and convert with the VOFF1 high table to counts/V. Then pick the gain-DAC code from the curve for the target
  counts/div at each V/div (with the EEPROM attenuator ratio), and refine by measuring again. Find the zero (offset
  code for 0 counts) with the BNC cut off (relay byte 0x0A, "HiZ, cal 50 Ω", §2.14).

### 2.16 `vcal9374` (2026-11-18, measured on ch4, open input)

`sw/model/m937x_vcal.c`, shell `vcal9374 [ch|all] [V/div|all]` after `init9374`. `init9374` now also sets the gain
DACs to mid-scale and loads each channel's attenuator ratios, VOFF1 and VOFF3 high tables (`m937x_eeprom_load()`).
`m937x_fe_word()` now takes the G code and sets `:1VOFF` = 1, VOFF3 = 0.

- **Ranges:** 2..50 mV/div at ÷1, 100..500 mV at ÷10, 1..5 V at ÷100. The smallest G whose gain-DAC value stays on
  the usable part of the ROM curve (relative gain 9..100).
- **Gain:**
  - counts per volt at the amplifier from offset steps (±80 expected counts around the zero-count code, recentred
    first because the old zero clips at high gain), converted with the EEPROM's VOFF1 high table;
  - the gain DAC is moved along the ROM curve until it is within 0.7 % of M93_COUNTS_PER_DIV (25) at the BNC,
    using the EEPROM attenuator ratio. This takes 2..4 iterations.
- **Offset and the BNC cut off:**
  - with the BNC cut off ("HiZ, cal 50 Ω", relay byte 0x0A) the offset DAC is disconnected too, unless VOFF3 is
    set (then it acts on the VOFF3 scale, about 1.42× VOFF1);
  - the VOFF3 table's fitted 0 V code is not where it injects nothing.
- **Zero:**
  - once per channel at ×2.5 (`cut_null()`): the cut-off baseline without VOFF3 and, with VOFF3, the zero-count
    code, which gives the VOFF3 null code (ch4: 32801);
  - per range, with VOFF3 in the cut-off position, the zero-count code gives the baseline even when it is off
    scale; zero = VOFF1 0 V code − baseline / slope.
- **ch4, all 11 ranges calibrate.** The reading at the zero with the input open:

  | Range | G | Gain DAC | Zero | Codes/div | Counts at zero |
  |---|---|---|---|---|---|
  | 2 mV | 2 | 5671 | 7E54 | 47.7 | 19.3 |
  | 5 mV | 1 | 5528 | 7DE0 | 118.1 | 8.7 |
  | 10 mV | 0 | 555B | 7D1B | 237.2 | 4.8 |
  | 20 mV | 0 | 7921 | 7B91 | 472.4 | 2.6 |
  | 50 mV | 0 | AABF | 76F0 | 1185.3 | 0.8 |
  | 100 mV | 0 | 553A | 7D14 | 239.0 | 3.9 |
  | 200 mV | 0 | 7970 | 7B82 | 479.4 | 2.2 |
  | 500 mV | 0 | AAF4 | 76D3 | 1198.1 | 0.8 |
  | 1 V | 0 | 5631 | 7D0B | 244.0 | 4.0 |
  | 2 V | 0 | 7A15 | 7B7C | 486.2 | 2.4 |
  | 5 V | 0 | ABC4 | 76B4 | 1214.6 | 0.7 |

  The residual follows the amplifier gain, not the attenuator: about **1.5–1.8 mV at the amplifier input**, a fixed
  offset between the cut-off and the normal path (an input bias on the open BNC would scale with the attenuator).
  8.2.2 applies EEPROM "bias" pairs (+0x20..0x2C, `FUN_1001f362` → `FUN_10023438`) to its offset curves; that
  correction is still to be decoded.
- Not yet: storing the 937x calibration (the 9304 `cal save` format packs only `vcal`, not `vcal_g937` or the
  EEPROM data); a 937x `vert` command; checking the gain against a known external amplitude.

### 2.17 The zero offset was the table's "0 V" point (2026-11-18, measured)

- `m937x_eeprom_load()` took the VOFF1 table's middle point as its 0 V code, but that point is about −2 mV (ch4:
  0x8021 → −0.002 V). 8.2.2 evaluates its fitted curves (`FUN_10023438`), so the 0 V code is now where the least-
  squares line crosses 0 V (ch4: 0x7FF4).
- **ch4, open input, counts at the zero after `vcal9374 4 all`:** 2 mV −12.9; 5 mV −1.8; 10 mV −0.3; 20 mV −0.5;
  50 mV −0.4; 100 mV −0.9; 200 mV −0.5; 500 mV −0.2; 1 V −1.4; 2 V −0.5; 5 V −0.3 (before: +0.7..+19). The gains
  are unchanged.
- 2 mV/div is still 0.5 div (about 1 mV at the BNC) with the input open. Check with the input shorted to tell the
  calibration from the floating input [open].
- **With ch4 shorted** [user]: 2 mV/div did not converge (gain scatter ±4 % between iterations, 128 samples at
  3 µs). **With the 25 MHz limiter on while calibrating** (`cal_word()`, BWL1; the range is left at full bandwidth)
  it converges in 3 iterations. Counts at the zero, shorted: 2 mV −8.5 (0.34 div), 5 mV −2.0, 10 mV −0.6,
  50 mV −0.6. So the 2/5 mV residual is calibration, not the floating input. It grows with the G code (×12.5, ×5),
  presumably because the VOFF3 null is measured only at G ×2.5. Fix: a null per G code, or the bias pairs below.
- **A null per G code does not help** (tried and reverted): measured at each G with the gain DAC lowered to keep the
  baseline on scale, the nulls are equal within 14 codes (32804 / 32807 / 32818). The shorted residual stays: 2 mV
  −14.3, 5 mV −2.6, 10 mV −1.4, 50 mV −0.6. The 2 mV value also moves between runs (−8.5, −14.3; one count is
  77 µV at the amplifier there). Left: the EEPROM bias pairs (8.2.2's own correction for the cut-off/normal path),
  or a zero measured with the inputs shorted.
- **The EEPROM bias pairs** (+0x20/+0x28, `FUN_1001f362`): for each VOFF1 range 8.2.2 adds a second curve point
  (bias code, bias volts minus the VOFF3 curve at that code). This is a refinement of a fraction of a count at these
  residuals; not used yet.
- **Temperature:** the ADC0858 (A6) has an NTC 47 kΩ / 22 kΩ divider on IN7 (sheet 3/5; docs/chips/93xx/adc0858.md).
  Not read yet; 8.2.2 probably recalibrates on temperature drift [inferred].

### 2.18 The bias pairs are the factory VOFF3 null (2026-11-18, measured on ch4 shorted)

- **8.2.2:**
  - `FUN_10023438(curve, code)` interpolates a curve's points {code, value, original value} piecewise-linearly;
    `FUN_1001f4a0` loads 5 EEPROM pairs into a curve, negating the volts (all offset curves are loaded that way).
  - `FUN_1001f362` gives each VOFF1 range a second curve at range +0xC: the point (VOFF3 bias code, bias volts
    minus the VOFF3 curve at that code), from EEPROM +0x20/+0x24 (high) and +0x28/+0x2C (low).
  - `FUN_1001f82a` writes a channel's DACs: the gain code from inverting the gain range's curve (`FUN_100232f4`),
    then the offset target plus the gain range's second curve (+8) at that gain code, a run-time measured
    offset-versus-gain correction that `FUN_1001f292` starts at 0. Then the offset code from inverting the offset
    range's curve.
- **The bias code is the VOFF3 code that injects nothing.** Our measured null (cut-off baseline without VOFF3 versus
  with it) was 34 codes off (ch4 32801 against the EEPROM's 0x7FFF): the cut-off path without VOFF3 is not exactly
  zero injection.
- `m937x_eeprom_load()` now reads the VOFF3 high bias code (+0x20) as `voff3_null`; the measured null is gone.
- **ch4 shorted, `vcal9374 4 all`, counts at the zero:** 2 mV −1.40; 5 mV 1.43; 10 mV 0.96; 20 mV 0.66; 50 mV −0.17;
  100 mV 0.81; 200 mV 0.85; 500 mV 0.08; 1 V 0.42; 2 V 0.81; 5 V −0.03. **All within 0.06 div** (2 mV was 0.34..0.57
  div with the measured null).

### 2.19 Saved calibration and `vert` (2026-11-18, measured)

- **`vcal9374` gain loop:** the first step goes along the ROM curve, then a secant in log(counts/V) through the last
  two measurements (at most 8 iterations). ch3's curve near 0x4C00..0x5400 is steeper than the nominal one, so the
  curve step alone overshot (−10, +5, −3, +1.4 %) and failed 2/5/10/100 mV; now 3..4 iterations.
- **ch2..ch4 calibrated, all 11 ranges** (ch2/ch3 open, ch4 shorted). Counts at the zero:
  - ch2: 3.2 1.7 1.3 0.6 0.7 1.0 0.6 0.4 1.2 0.5 0.4;
  - ch3: −5.5 0.5 0.5 0.3 0.5 −0.1 −0.1 0.0 −0.1 −0.4 −0.1;
  - ch4: −3.6 1.5 1.0 0.1 0.0 0.5 0.2 −0.5 0.5 0.7 −0.1 (2 mV … 5 V/div).

  ch1 is not calibrated yet (a 3 V 1 kHz square was connected).
- **All four channels, after the ÷1-relative attenuator fix (§2.20), saved in `/sd/cal9374.bin`:** ch1 (open) counts
  at the zero: −3.3 1.4 1.8 0.9 1.0 1.1 0.4 0.5 1.1 0.7 0.6 (2 mV … 5 V/div). ch2 carried the CAL "0 V" level
  (2.5 mV by meter) and read it on every range: 28.5 / 11.5 / 6.2 / 3.3 / 1.5 counts at 2 / 5 / 10 / 20 / 50 mV,
  against 31 / 12.5 / 6.3 / 3.1 / 1.25 expected.
- **Saving:** `cal save` writes `/sd/cal9374.bin` on a 937x (`m937x_cal_pack()`: "C937", version 1, `vcal` plus the G
  codes, byte sum; 584 bytes); `init9374` loads it, as `init9304` loads `/sd/cal93.bin`. `cal show` lists the G code,
  gain and zero per range.
- **`vert <1..4|all> <V/div> [dc|ac] [offset div]`** (9304: `m93xx_vert_set()`; 937x: `m937x_vert_set()`): front-end
  word from the range's attenuator and G code, gain DAC, offset = zero + div × codes/div. It refuses an uncalibrated
  range. A relay change needs time: 2 mV → 1 V/div read −19.5 counts at once and −0.2 after 0.2 s, so
  `m937x_vert_set()` waits 100 ms after a relay change.
- **After a reboot** (`init9374` loads the file), ch4 shorted, read at once after `vert`: 1 V −0.26, 50 mV −0.40,
  200 mV −0.26, 5 V −0.44, 2 mV −6.6 (0.27 div); `vert 4 1 dc 2` reads 51.3 counts (50 nominal).

### 2.20 CAL BNC control, and the gain checked against a meter (2026-11-18, measured)

- **CAL BNC setup in 8.2.2** (`FUN_1003e0a4`, needs hard option 0x1B CLBZ):
  - **mode** → the 74HCT251 mux through `_SWREG` bits 7..5 (`FUN_1003e7f4`):
    - CAL signal: 000 square (I0), 001 25 ns pulse (I1);
    - modes 1/2: 011 (I3, flat here: our 0x60);
    - mode 3: 010 (I2, flat);
    - mode 4: 110 (I6, intermittent);
    - mode 5: **100 (I4) = DC level**.

    The menu: CAL signal, Pass/Fail, Trigger Out, Trigger Rdy, DC Level; shapes Square / Pulse (25 ns).
  - **frequency** → MTB411 +0x2C (DV) from the table at 0x10162770: 500 Hz 0x3E, 1 kHz 0x3A, 2 kHz 0x38,
    5 kHz 0x2E, 10 kHz 0x2A, 20 kHz 0x28, 50 kHz 0x1E, 100 kHz 0x1A, 200 kHz 0x18, 500 kHz 0x0E, 1 MHz 0x0A,
    2 MHz 0x08 (`FUN_1003e7d8`). Our MTB411 held 0x40 before, not in the table.
  - **amplitude / level** ("into 1 MΩ", default "1 V SQUARE") → DAC **0x0300_0056 = (1 − V)·32767**
    (`FUN_1003e792`, then 84 µs).
- **Measured on ch2:**
  - square 0..1.08 V with a period of 1000.5 µs (1 kHz) and 99.9 µs (10 kHz);
  - the level scales (0.5 V setting: 0.558 V);
  - the DC level reads the same as the square's top.
- **CAL DC level against a meter** [user]: settings 1 V / 0.2 V / 0 V measure 0.993 / 0.197 / 0.0025 V.
- **Attenuator referral:** with the absolute EEPROM ratios, the ÷10 ranges read 1.0455 (= ch2's ÷1 ratio) higher
  than ÷1 on the same level. The VOFF1 table volts are referred to the BNC through the ÷1 path, so `vcal9374` now
  uses att / att(÷1) (1 on ÷1). This made every range read 4.5 % lower. Afterwards ÷1 and ÷10 agree within 1.2 %
  (0.2085 / 0.2110 V on one level).
- **After the fix, ch2 at 500 mV/div:** 0.0186 / 0.2241 / 1.0264 V for the meter's 0.0025 / 0.197 / 0.993 V. The
  0.2 → 1 V slope is 1.008, and the errors are +16 / +27 / +33 mV = 0.8 / 1.35 / 1.7 counts. At 100 mV/div the
  0 V setting is +3.3 mV = 0.8 counts off. **Gain within about 1–2 %, zero within about one count:** the 8-bit ADC's
  resolution (1 count = 20 mV at 500 mV/div).

### 2.21 Board temperature: the ADC0858 (2026-11-18, measured)

The main-board ADC0858 works through `m93xx_wdadc_scan()` / shell `wdadc` (docs/chips/93xx/adc0858.md §5): mode
change within 32 µs of the status read, Auto A/D mode 0xE000, an EOC low-then-high wait per channel. Probe-sense
inputs 249..253 (pull-ups), CALMON 126, **NTC 89 ≈ 28 °C** (nominal NTC).

### 2.22 Edge trigger (2026-11-18, measured on ch2 with the CAL square)

- **8.2.2:** `FUN_100123ac` applies the trigger.
  - Thresholds: 5 words from `DAT_1018ad70` to 0x0300_0018/1A/1C/1E (ch1..4) and 0x0300_0010 (EXT), through
    pointers `DAT_1018ad7c..8c` (`FUN_100120b2`).
  - Coupling: 5 bytes from `DAT_1018ad6a` (A, B, C, D, EXT, A first) to 0x0141_4000, 40 bits, strobe after
    (`FUN_10011f7a`). Each byte (`FUN_100128ee`) is the coupling code from ROM 0x1015e4ac
    (01 03 05 04 03 00 / 08 0a 0c 04 03 00) << 3, plus slope bits 1..0 (01 or 10, from the slope XOR the
    channel's inversion).
  - The TV/MST412 word (16 bits) to 0x0141_5000 and **`_TRIB_T` as 32 bits** to 0x0141_B000 (`FUN_100123e2`,
    `FUN_10012136`; docs/09's 16 bits are the low half, shifted last). Single-source edge on class 9 with 4
    channels: **`_TRIB_T` = (source & 7) << 11 | 0x60** (`FUN_10012d9a`; EXT 0x2060).
  - The MST412 rows are at ROM 0x1015e0f8 (row 0 = `bf ff ff ff ff 00`, the 9304 pass-through).
- **Setup that triggers:**
  - ch2 front end with **ENB** (`ser 1411000 18 607e01 a`);
  - coupling `ser 1414000 28 0009000000 a` (ch B DC, rising);
  - `ser 141b000 20 00000860 a`;
  - `ser 1415000 10 00f0 a`;
  - MST412 row 0;
  - **MTB411 +0x00 = 0x08** (`init9374` leaves it at 0, and then nothing triggers; 8.2.2 writes mode | 8).

  Then `acqt` triggers on the CAL square: the reported position is within 0..3 samples (3 µs) of the rising edge.
  The ACQ_TRIG_LAT measured on the 9304 is probably a little off here.
- **Threshold DAC (0x0300_001A), ch2 at 200 mV/div:**
  - window 0x59A2..0x9132 for the 1 V square, 0x7716..0x90F6 for 0.5 V;
  - **a higher code is a lower level**; 0 V at about 0x9130;
  - about 13 700..14 200 codes per volt at the BNC (≈ 110 codes per ADC count).
  - At 500 mV/div nothing triggered at 0x7800 (not mapped further). The comparator probably follows the gain
    stage [inferred], so the threshold needs a per-range calibration in counts, like the 9304's `tcal`.
- **Found on the way:** after a `_RESET` without `init9374`, `vert` fell back to the 9304 path and wrote a 16-bit
  9304 front-end word into the 9374's 24-bit register. `vert` now refuses an unidentified board.
- **Firmware** (`m937x_trig_edge()` in `sw/model/m937x.c`, shell `trig9374 <1..4> <pos|neg> <level hex>
  [dc|ac|lfrej|hfrej|hf]`):
  - `init9374` step 2b writes MTB411 +0x00 = 0x08 and MST412 row 0;
  - `m937x_fe_write()` sets ENB on the trigger source and clears it on the others, so `vert` / `vcal9374` keep it;
  - coupling byte = ROM code << 3 (TBWL row with the channel's bandwidth limit) | slope, TV word 0x00F0,
    `_TRIB_T` = source << 11 | 0x60, then the threshold DAC.
  - Checked on ch2 with the 1 kHz CAL square at 200 mV/div, threshold 0x7800: `pos` fires on the rising edge
    (0..1 samples), `neg` on the falling edge, `hf` on either, `ac` as DC; 0x5000 and 0x9800 (outside the
    square) never fire. The level is a raw DAC code: a threshold calibration per range is still to do.

### 2.23 Trigger threshold calibration (2026-11-18, measured)

`m937x_tcal_run()` (`sw/model/m937x_tcal.c`), shell `tcal9374 [ch|all] [V/div] [settle ms]`, after the 9304's
`tcal` (docs/18 part 5):

- **Method.**
  - The BNC is cut off with VOFF3 on, so the offset DAC sets the level whatever is plugged in.
  - The level starts from the vertical calibration's estimate and walks to 0 counts (at ×12.5 the estimate clips).
  - Five levels about 30 counts apart. At each: the ADC mean of a forced acquisition, then binary searches for
    the threshold codes at which a rising and a falling edge trigger fire, with the trigger as the detector.
  - One least-squares line per edge with a common slope; the shared fit is now `m93xx_tcal_fit()`.
- **One line per G1G0 code, not per range.** On ch2, every G0 range from 10 mV to 5 V/div gave the same line:
  0-count code within ±10 codes (0.1 count), slope −118.2 … −119.2 codes/count. The midpoint between the rise and
  fall lines moves with the HFE419 gain: about −2.3 counts at ×5, −5.6 at ×12.5. So `r->tcal937[ch][G]`, and
  `tcal9374` without a range does 200 mV/div, 2 mV/div and 5 mV/div.
- **At ×12.5 (2 mV/div) the noise (≈ ±10 counts) is wider than the hysteresis.** The rise line comes out *below*
  the fall line (−3.1 … −3.8 counts): these are where a noisy DC level actually fires, so the fit accepts down to
  −15 counts there (`hyst_min`; the 9304 keeps 0).
- **Result, all channels, 7..20 s per channel:**

| ch | G | rise (0 counts) | fall | slope (codes/count) | hysteresis (counts) |
|---|---|---|---|---|---|
| 1 | 0 / 1 / 2 | 38905 / 38820 / 37214 | 38034 / 38211 / 37591 | −122.7 / −123.2 / −122.6 | 7.1 / 4.9 / −3.1 |
| 2 | 0 / 1 / 2 | 37948 / 37530 / 36660 | 37079 / 36926 / 37101 | −118.4 / −118.3 / −117.4 | 7.3 / 5.1 / −3.8 |
| 3 | 0 / 1 / 2 | 38001 / 37951 / 37316 | 37163 / 37370 / 37726 | −118.0 / −118.7 / −117.4 | 7.1 / 4.9 / −3.5 |
| 4 | 0 / 1 / 2 | 37905 / 37606 / 37055 | 37043 / 37018 / 37493 | −117.8 / −116.8 / −117.2 | 7.3 / 5.0 / −3.7 |

- **The cal file** (`/sd/cal9374.bin`) is now version 2 with the lines (776 bytes); version 1 files still load.
- **`trig9374 <ch> <pos|neg> 25c`** takes the level in ADC counts through the line of the channel's current range.
  Check with the CAL square (1 kHz, 0..1 V) on ch2, levels stepped by 4 counts:

| range | square (counts) | `pos` fires | `neg` fires |
|---|---|---|---|
| 500 mV/div | 0 … 51 | 10 … 50 | 2 … 42 |
| 200 mV/div | −1 … 127 (clipped) | 10 … 120 | 0 … 110 |
| 1 V/div | −1 … 26 | 10 … 22 | 2 … 18 |

  Each window reaches the square's far level (top for `pos`, bottom for `neg`) within the 4-count step. The other
  end is short by the 7.3-count hysteresis: a rising trigger needs the signal to go below level − hysteresis first.

### 2.24 Time base: `_TRIB` and the MTB411 divider (2026-11-18, measured)

- **8.2.2 `FUN_1000d0fc`** builds `_TRIB` from the sample interval: PLL select from the base period (5 ns 0x10,
  2.5 ns 0x50, else 0x60), DIV = 16 − n with n the ratio to the base (≤ 16, else its largest even divisor), and
  **bit 7 DISFD** when no further division is left; the MTB411 FD gets the rest. EN_1G (bit 9) only when channels
  are combined. The trigger time is `base × RT + (a + b × IT)` (`FUN_1000c602`), RT 0 … samples per address
  unit − 1.
- **Measured** with the CAL square (2 MHz … 1 kHz, the 1 kHz checked against another scope earlier) on ch2:
  - with the fine divider: FD clock = **4n / f_PLL**, sample = FD clock × (FD + 1). FD clocks of 16, 20, 30, 32,
    40, 50, 56, 80, 90 ns work. **500 MHz with n = 3 counts a 12 ns clock** (fd 1 → 24 ns, fd 2 → 36 ns), so it
    is not used;
  - with **DISFD, or n = 1: sample = 2n / f_PLL**, and the MTB411 FD is ignored. 500 MHz: 4, 8, 12, 20, 36, 64 ns;
    400 MHz: 5, 10, 80 ns. The 25 ns CAL pulse is 7 samples wide at 4 ns, 6 at 5 ns and 4 at 8 ns, so 4 ns is
    absolute: **250 MS/s per channel** with one channel per ADC. EN_1G changes nothing there. Faster rates
    presumably need combined channels [open];
  - the memory words hold one sample each (low byte 0); `_SVCON` TYP 2..5 interleave other channels' data.
- **ADC trims are per clock rate** (EEPROM entries 2000 / 2500 / 5000 ps). 400 MHz with its 2500 ps trims reads
  like 500 MHz (square −0.5 … 26.2 counts at every rate). **200 MHz with its 5000 ps trims gives no acquisition**
  ("not ready"); with the 500 MHz trims it reads ×0.8 and 6 counts low. 200 MHz is not used.
- **Firmware:** `m937x_timebase()` (`sw/model/m937x.c`), shell `tb9374 <period>` (4n … seconds):
  1. DISFD when 2n / f_PLL is the period (500 MHz first, then 400);
  2. else the fine divider on the largest FD clock that divides the period, 500 MHz first;
  3. the trims are reloaded on a PLL change, then 0.5 s for the PLL.

  `m93xx_sample_ns()` knows DISFD. Checked at 23 periods from 4 ns to 100 µs: all measure exact (90 ns:
  89.99 ns), with the same levels.
- **Open: the trigger position at fast rates.** `acqt` uses the 9304 formula (n − 5.25 − 16 × post − RT / (FD + 1)).
  At 250 ns per sample it is within 1–3 samples of the crossing. At 4 ns and 20 ns the crossing spreads over
  25 samples between shots with no clear relation to RT or IT, so the 937x needs its own model of EA / RT / IT
  (8-sample rows, RT in base periods).

### 2.25 Trigger position in the record (2026-11-18, measured)

*Superseded by §2.26: these RT-only results were taken without the ITTEP clear, which is why RT looked like it
counted to the end of the block with ±1 tick of jitter and IT seemed unrelated.*

- **Method:** CAL square on ch2 (0.5 V, 500 mV/div), `trig9374 2 pos 13c`, `acqt 3`, and the 13-count crossing in
  the record against the MTB411's EA, RT and IT, 25..60 shots per setting.
- **RT counts ticks of 16 / f_PLL**, from the trigger to the end of its 16-sample block: −31.5 … −32.2 ns per
  RT at 500 MHz (20 ns, 40 ns, 200 ns, 1 µs per sample), −39.6 … −41.7 ns at 400 MHz (25 ns, 80 ns). At 1 µs per
  sample RT runs 90..468, at 4 ns only 0..2.
- **The 9304 formula** (RT / (FD + 1) samples) fits the fine-divider rates only by chance, and it is wrong with
  DISFD (FD is not in the path).
- **IT does not follow the trigger time**, not even within one RT value. EA, the MDX416 registers (min/max
  data) and the other MTB411 bytes do not either. So at fast rates the hardware places the trigger only within
  one RT tick: ±4 samples at 4 ns.
- **Firmware:**
  - `m937x_acq_trig_pos()`: n − 9.1 − 16 × post − (RT + 0.5) × tick / sample. The latency of 9.1 samples is
    the same from 4 ns to 1 µs per sample within the scatter;
  - `m937x_trig_refine()`: then the level crossing with the trigger slope on the source channel's record,
    nearest that estimate within ±(half a tick + 4.5 samples), linear between samples. The level in counts comes
    from the `tcal9374` line of the source's range (`m937x_trig_level()`); without a line, the RT estimate
    stays;
  - `acqt` prints the refined position and the RT estimate.
- **Result** (crossing found by the scripts independently of the firmware):

| sample period | RT estimate − crossing: mean / rms / max (samples) | refined on the crossing |
|---|---|---|
| 4 ns | +0.47 / 3.09 / 7.25 | 60/60 (window 8.5) |
| 5 ns | −0.52 / 3.28 / 6.98 | 50/50 |
| 8 ns | +0.17 / 1.82 / 3.69 | 30/30 |
| 20 ns | −0.04 / 0.72 / 1.40 | 30/30 |
| 40 ns | −0.02 / 0.37 / 0.73 | 20/20 |
| 80 ns | −0.11 / 0.28 / 0.60 | 20/20 |
| 200 ns | −0.36 / 0.10 / 0.58 | 15/15 |
| 1 µs | −0.57 / 0.03 / 0.64 | 15/15 |

  The RT estimate's spread is the RT tick (uniform, ±4 samples at 4 ns). Its mean at the slow rates moves by
  ±0.4 samples between runs (1 µs: +0.17, −0.13, −0.57) [open]. With a 3-sample margin one shot of 50 at 4 ns
  fell outside (7.33 samples), hence 4.5.

### 2.26 The time-to-digital converter: RT, DRT and IT (2026-11-19, measured)

- **8.2.2, class 9** (`_DAT_1018ab90` = 1 for classes 8, 9, 10, 12):
  - TBData `FUN_1000c7fc` reads EA, the 48-bit timestamp (+0x1A/+0x1C, used only for sequence time
    differences, `FUN_1000c5c2`), RT, then **DRT = 0x0320_0006 & 0x0F** (pointer `DAT_1015e260`), and forms
    **16 × RT + DRT − 1**; the −1 is skipped when both are 0. It then waits for ST bit 0 (ITBUSY) to clear,
    for at most 10000 polls ("WA_Enter_TBData: IT busy"), and reads **IT**.
  - `FUN_1000c474`: interpolation = T × (IT − 300) / 200, with T the base period (`_DAT_1018abfc`, at most
    2.5 ns); 0 when IT is 0. (Classes 0..7: (IT − 1300) / 1000.)
  - `FUN_1000c602`: trigger to the end of the block = base × (16 × RT + DRT − 1) + interpolation.
    `FUN_1000ede2` turns it into a sample position with the offset `_DAT_1018eaf8`.
  - The apply (`FUN_1000bfee`) writes **MTB411 +0x0C/+0x0D ← 0** before +0x0E, +0x08 and the mode, and
    `FUN_1000c8fa` does it again after every TBData read.
- **Measured** (CAL square → ch2, 1 MHz at 4 ns, `trig9374 2 pos 13c`, the crossing found by the scripts):
  - DRT reads `fX`: 0..15, latched per acquisition. IT is 316..512.
  - **Without the +0x0C/+0x0D clear, RT/DRT/IT are wrong by up to one RT tick, at random.** At 4 ns DRT
    still had the right weight (−0.46 samples per count), but there was 1.9 samples rms left over. Reading DRT
    before the stop changed nothing. +0x08 ← 0 alone changed nothing. One clear doesn't last: it is needed
    **before every arm**, and **ahead of +0x0E** (written after +0x0E, it zeroes RT, DRT and IT).
  - **With the clear, at 4 ns per sample:**

    | quantity | weight | expected |
    |---|---|---|
    | RT | −7.99 samples | 16 base periods = 32 ns = −8 |
    | DRT | −0.50 samples | 2 ns = −0.5 |
    | IT | +0.0024 samples per count = 208 counts per 2 ns | 200 |

    The residual is 0.09 samples (0.36 ns) rms with the edge slowed to 4 samples (`bwl9374 2 25m`). With the
    fast edge it is 0.2 samples, the quantization of the crossing. IT adds: −(IT − 300) / 200 gives 0.28.
  - **Latency** (n − 16 × post − crossing − TDC time / sample), 25..40 shots per rate:

    | sample | 4 ns | 5 ns | 8 ns | 20 ns | 25 ns | 40 ns | 80 ns | 200 ns | 1 µs |
    |---|---|---|---|---|---|---|---|---|---|
    | samples | 13.83 | 12.94 | 11.39 | 9.94 | 9.73 | 9.43 | 9.21 | 9.12 | 9.30 |

    That is **8.97 samples + 19.5 ns** (residuals ≤ 0.06 samples from 4 ns to 200 ns). The falling slope
    gives the same (19.6 / 19.2 ns at 4 / 20 ns).

    At 1 µs the 1 kHz CAL is locked to the sample clock. A one-sample edge then crosses the level at a fixed
    phase, and the crossing is off by up to ±0.5 samples. That is also the ±0.4-sample "drift between runs"
    at slow rates in §2.25.
  - **Bandwidth limits.** With a front-end limit, `m937x_trig_words()` takes the trigger coupling code from
    the second row (TBWL, 8/a/c). That trigger filter adds 11 ns:
    - 200 MHz: 30.6 ns (4, 8, 20 ns per sample);
    - 25 MHz: 31.5 ns.

    The 200 MHz edge is still one sample fast, so the extra delay is in the trigger path. Not measured: HF
    reject, LF reject, AC, and the other channels.
- **Firmware:**
  - `m93xx_acq_arm()` writes `MTB_ITTEP` ← 0 ahead of +0x0E when `_TRIB` is set (937x).
  - `m937x_acq_info()` adds DRT.
  - `m937x_acq_trig_pos()` uses the base period of the PLL (2 / 2.5 ns), 16 × RT + DRT − 1 + (IT − 300) / 200,
    8.97 samples, and the delay from the trigger coupling byte (TBWL) and the front end's 25 MHz bit.
  - `acqt` prints this as the trigger position, plus the level crossing within 1.5 samples as a check
    (`m937x_trig_window()`).
  - `bwl9374 <ch> <full|200m|25m>` (`m937x_bwl_set()`) sets the limit. On the trigger source it also moves
    the coupling code to the other row and re-applies the trigger. `vert` keeps the limit.
- **Result** (firmware position − crossing found by the scripts, 25..30 shots each; the firmware's own check found
  the crossing in every shot):

| BWL | 4 ns | 5 ns | 8 ns | 20 ns | 25 ns | 40 ns | 80 ns | 200 ns | 1 µs |
|---|---|---|---|---|---|---|---|---|---|
| full: mean / rms / max | −0.02 / 0.19 / 0.31 | +0.07 / 0.19 / 0.40 | −0.02 / 0.23 / 0.37 | −0.02 / 0.24 / 0.42 | +0.01 / 0.23 / 0.42 | +0.01 / 0.26 / 0.46 | +0.06 / 0.27 / 0.45 | +0.06 / 0.20 / 0.38 | −0.35 / 0.05 / 0.43 (CAL locked) |
| 200 MHz | +0.05 / 0.15 / 0.38 | | | −0.02 / 0.22 / 0.37 | | | | | |
| 25 MHz | +0.11 / 0.08 / 0.27 | | | −0.03 / 0.13 / 0.25 | | | | | |

  The rms is the crossing's own quantization (≈ 0.29 samples for a one-sample edge), not the TDC. The 25 MHz
  edge gives 0.08 samples = 0.3 ns at 4 ns per sample.
- **Open:** 200 MHz PLL (base 5 ns, clipped to 2.5 ns in `FUN_1000c474`); channels 1, 3, 4 and EXT as the
  source (their delays); the trigger delay per coupling; whether 8.2.2's offset `_DAT_1018eaf8` is a
  calibrated value.

### 2.27 Record length and readout speed (2026-11-19, measured)

- **LEN (MTB411 +0x04) is 16 bits of 16-word blocks** on the 9374 too: the ring is (LEN + 1) × 16 words. So
  one channel holds at most **65535 blocks = 1,048,576 words: a record of 1,048,544 points** plus the two spare
  blocks. That is half of the 4 MB (2 M-sample) channel window.
  - 8.2.2 (`FUN_1000b710`, `FUN_1000cee0`) sizes the ring in units of `_DAT_1018ac2e` = rows (8) × the
    interleave, and LEN is the low 16 bits of that count. So the full 2 M points need a larger unit: presumably
    combined channels (§3 item 2) [inferred]. `FUN_10010566` indexes the window 0..0x1F_FFFF with a bank flag
    above that.
- **Measured** at 4 ns per sample, CAL 1 MHz on ch2 (`longrec.py`). For each length the whole ch2 record was
  read back (`recdump 2`) and the rising edges were checked: 250 samples apart over the whole record, so a
  seam in the ring would show.

| record | ring (words) | rising edges | interval min … max | trigger vs crossing | read per channel |
|---|---|---|---|---|---|
| 4096 | 4128 | 17 | 249.93 … 250.07 | 4024.90 / 4024.67 | (≈ 2 ms, not timed) |
| 65536 | 65568 | 262 | 249.71 … 250.29 | 65469.12 / 65469.40 | 32.8 ms |
| 262144 | 262176 | 1049 | 249.89 … 250.16 | 262079.66 / 262079.55 | 131 ms |
| 1048544 | 1048576 | 4194 | 249.87 … 250.15 | 1048469.42 / 1048469.61 | 526–532 ms |

- **Readout: 501 ns per word (4 MB/s) with the WAIT handshake.** Fixed timing (`ad rdfix`, now also used by
  `recdump … time`):

  | sampled at | per word | words wrong of 65536 |
  |---|---|---|
  | 400 ns | 622 ns | 0 |
  | 300 ns | 521 ns | 0 |
  | 240 ns | 462 ns | 11220 |
  | 200 ns | 421 ns | 47155 |
  | 160 ns | 382 ns | 64162 |

  The backplane needs about 300 ns per word, so WAIT is as fast as this bus goes. A full 1 M record of 4
  channels takes 2.1 s to read. A display reads a decimated subset instead: 1000 points ≈ 0.5 ms per channel.
- **Firmware:**
  - `M937_REC_MAX` = 1,048,544, and `m93xx_record()` takes `M93X_REC_MAX(r)` (9304: 4096);
  - one shared 2 MB record buffer in the shell;
  - `acqt` prints the read time above 4096 points;
  - `recdump <ch> [first] [count] [time]` reads the last `acqt` record of one channel from sample `first` on, or
    with `time` times reading all of it.
  - `acq`, `acqt` and the wave port share `acq_start()` / `wait_for()`, which let go of the adapter lock while
    waiting for the fill and the trigger.

## 3. Next (where to continue, 2026-11-19)

**State.** On the user's 9374L with the rev C adapter, these work from the RTEMS shell:

| Step | Command |
|---|---|
| reset, identification, trims, EEPROM tables | `ad init`, `init9374` (loads `/sd/cal9374.bin`) |
| vertical calibration, 2 mV … 5 V/div, all channels | `vcal9374 all`, then `cal save` |
| a calibrated range | `vert <ch> <V/div> [dc\|ac] [offset div]` |
| trigger threshold lines (3 G codes per channel) | `tcal9374 all`, then `cal save` |
| edge trigger, level in counts | `trig9374 <ch> pos\|neg 25c [cpl]` |
| sample period 4 ns … seconds | `tb9374 4n` … `tb9374 1m` |
| triggered record, trigger position from the TDC (0.1–0.3 samples) | `rec 1024`, `acqt <post blocks> [ms] [dump]` (§2.26) |
| record length 16 … 1,048,544 points; one channel of the last record | `rec <points>`, `recdump <ch> [first] [count] [time]` (§2.27) |
| bandwidth limit (`vert` keeps it) | `bwl9374 <ch> full\|200m\|25m` |
| CAL BNC square / pulse / DC | `_SWREG` bits 7..5, MTB411 +0x2C, DAC 0x0300_0056 (§2.19) |
| board temperature | `wdadc` (§2.21) |
| live traces on the desktop | wave port 5001, `sw/scopepanel`, `tools/wavecat.py` (docs/20) |

**Test set-up:** CAL BNC → ch2, ch1 and ch3 open, ch4 shorted. Nothing on EXT.

**Open, roughly in order of use:**

1. **Trigger delays not yet measured:** ch1/3/4 as the source, and AC / LF reject / HF reject coupling. Only ch2
   with DC coupling is measured (§2.26).
2. **Faster rates by combining channels:** EN_1G (`_TRIB` bit 9), RSH (`FE937_RSH`), `_SVCON` TYP 2..6 (§2.4,
   §2.24). Combined, 2 channels might reach 500 MS/s and 1 channel 1 GS/s [inferred].
3. **The 200 MHz PLL:** its 5000 ps trims stop the acquisition. Read 8.2.2 `FUN_1000d0fc` and `FUN_100109c8`
   for the `_TRAD` pair bytes per rate.
4. **Record length beyond 1 M points** (§2.27): presumably with combined channels (item 2). Faster readout only
   by reading less (decimation, or the MDX416 min/max).
5. **Front-end rest:** 50 Ω inputs (only with the overload watch), bandwidth limits from `vert` itself (now
   `bwl9374`; `vert` keeps them), AC coupling checked against a signal, the 2 mV/div repeatability (±0.25 div at the zero).
6. **Smart trigger** (MST412 rows from ROM 0x1015e0f8, MTB411 +0x20/+0x24 timers) and the TV trigger
   (`_TRTV_T`).
7. **Display path:** the screen core, the wave port (5001) and the Qt mock-up work (docs/20). Next: the screen on the
   BBB's HDMI with the real front panel (docs/20 §5).
8. **Restore C21**, and check that `id` and the map don't change.

**Shelved (2026-11-19, the user's call):** EXT trigger. The EXT byte of the coupling register (bit 7 `_EXT/10`),
threshold DAC 0x0300_0010, `_TRIB_T` 0x2060, and its trigger delay (§2.26). Nothing is connected to EXT yet.
