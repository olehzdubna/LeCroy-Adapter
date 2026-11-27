# Digitizer and buffer memory: HSH410, SP97508B, MDX407, PSRAM (0x0200_0000..0x02FF_FFFF); 937x: HSH423, TDA8718, MDX416

Status: reference, 2026-11-16; 937x part (§6) 2026-11-19. View: the 9304 manual and schematic, 6.7.0, and the BBB
adapter on the user's 9304; for §6 the 9374 manual, 8.2.2 and the user's 9374L (docs/19).
Tags: **[measured]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Function addresses are 6.7.0 ROM
offsets, except in §6 (8.2.2, `FUN_1xxxxxxx`).

## 1. Chain per channel (9304)

| Stage | Part (ch A ref) | Notes | Tag |
|---|---|---|---|
| Track and hold | HSH410 hybrid (A1500) | AIN1 = ADCIN_A, HCK_A/`_HCK_A` | [schematic 8-43] |
| Flash ADC | SP97508B (A1502; manual text "SP975088") | 8 bits, 100 MS/s; clock FCK_A; outputs through SM10125 ECL→TTL | [schematic], [manual 4-8] |
| Demultiplexer | MDX407 (A1505) | DI0..7 from the ADC; DM00..37 → four banks of SRAM9314-3 (Ax506..Ax513) | [schematic 8-43] |
| Acquisition memory | SRAM9314-3 | 50 k points (9304A) or 200 k (9304AM) | [manual 4-8] |
| Buffer memory | PSRAM A203/A206, 250 KB | what the CPU reads | [manual 4-8], [schematic] |
| Min/max | MNX401 (A224) for A/B; C/D by the CPU card's | mnx401.md | [schematic 8-38] |

- 100 MHz main clock for S/H, ADC, TDC and MDX407; the MTB411 FD sets the sample period (mtb411.md §3.10)
  [manual 4-8], [measured].
- The FE word bits 7/6 (`ADINV`) invert the ADC code (fe_register.md) [schematic].
- Channels B–D: refs 2xxx/3xxx/4xxx [schematic: parts list].

## 2. MDX407 (A1505) pins (ADC ch A 2/2, 8-43) [schematic]

| Pin | Net |
|---|---|
| DI0..7 | DI_A0..7 (ADC data) |
| CK13, CK42, DCK | DMXCK13_A, DMXCK42_A, DCK_A |
| DIB0..7 | DD_AB8..15 (CPU side, A/B data bus) |
| /DBE | `_MDXOE_AC` (ch A/C) or `_MDXOE_BD` |
| A0, A1 | DA1, DA2 |
| DS | MACQ_AB |
| /DME | `_BMWE1` |
| DM00..37 | four SRAM banks |

- `_MDXOE_AC`/`_BD` come from A20 half b (EN = `_SADCA`, A0 = BA22, A1 = BA21) [schematic 8-19]. So the MDX407 is
  CPU-readable in the `_SADC` region, 4 registers at DA1/DA2 [inferred]. 6.7.0's class 0 accesses to it are not
  identified [open].
- 9374: MDX416 (glitch/min-max capture) after HSH423 + TDA8718 at 500 MS/s [schematic 9374, docs/09 §3.6]; see §6.
  6.7.0 calls the class 8/9 per-channel byte at 0x0310_0000 + 0x4_0000·ch "MDX command" (mnx401.md §5, §6) [read].

## 3. Buffer memory decode (uP control, 8-19/8-20) [schematic]

- PERSIL (BA20..25, `_BAS`, `_BDS`, `_BWT1/2`, BA_W) → `_SADC`, `_EBA`, `_MDINC`, `_DSACK0/1`.
- PRISME → `_SDAT_AB`, `_SDAT_CD` (the '245s between DD and DD_AB/DD_CD), `_SADC1`, `_SADC2`, `_SADCA`.
- CORNAC A10 (C16R4L; BA21, BA23, `_SADC` also as clock, BA_W, `_BAS`, `_MDINC`, `_MDCPL`, CK32u) → PWBUF,
  `_SBUF_AB`, `_SBUF_CD`, `_AEBUF`, **`_DSACK1`**. `_WBUF` = NAND(PWBUF, CORNAC p16).
- RESINE → `_BUFCKE`, `_BUFCLD`.
- A217…A211 74HCT191: buffer address BUFA1..18, loaded from DA1..DA18 by `_BUFCLD`, clocked by `_DAS`, enabled by
  `_BUFCKE`.
- A222/A208 74HCT541 drive 0 onto DD_AB0–7 / DD_CD0–7 when `_SADCA` is active (so the low byte reads 0 in that
  region).
- Page 8-38: DA22 goes straight to the PSRAM A16; `/W` (`_WBUF`) and `/G` (`_REBUF`) are shared by A206 and A203;
  only CE (`_SBUF_AB`/`_SBUF_CD`) is separate [schematic, docs/16 §3.3a].
- No GAL equations are printed, so the region boundaries come from 6.7.0 and measurement [schematic].

## 4. Buffer memory as the CPU sees it

| Item | Value | Tag |
|---|---|---|
| ch1..ch4 bases | 0x0200_0000, 0x0240_0000, 0x0280_0000, 0x02C0_0000 (+0x10 = data start for the sizing) | [read `3aa4a`], [measured 2026-11-14] |
| Alternative bases | 0x0340/0350/0360/0370_0000 when class descriptor flag +0x0C = 1 (`be266`) | [read]; not on class 0 |
| Width | 16-bit; **data in D15..8** (68k upper byte); low byte floats (0 in the `_SADCA` region) | [read], [measured] |
| Format | signed 8-bit ADC code in the high byte | [measured 2026-11-15] |
| Size, user's 9304 | wraps at +0x20000 bytes = 65,536 points per channel (memory class 0x0C) | [measured 2026-11-14] |
| Sizing | `3a584`: stride 256 words, pre-fill 0xFF00, pattern ROM 0xEFF50 `1500 2a00 … aa00`, stop at mismatch or wrap; table bank 2 0x10015C | [read] |
| While armed | written continuously: reads change, CPU writes do not stick | [measured 2026-11-15] |
| After the stop | frozen; for about 4 sample periods it reads in 4-word repeats | [measured 2026-11-15] |
| Ring | (MTB411 +0x04 + 1) × 16 words from the channel base; newest sample near EA × 16 | [measured], mtb411.md |
| CPU writes when idle | one write (8 or 16-bit) fills the aligned 4-word group in **both halves** of the pair's PSRAM; the other pair's group becomes `ff` | [measured 2026-11-15]; probably the 4-samples-per-cycle write path [inferred] |
| BA22 | reads honour it after the C21 cut; ch1/ch2 and ch3/ch4 hold different data | [measured 2026-11-15] |

## 5. 0x02D0_0000, the class probe

- 6.7.0 `331c`: write 0x55AA, read the byte at +1; 0 → class 0 (9310 family), else class 7 (9360) [read].
- On the 9304: the write ends in BERR but the upper byte is stored (reads back `aa`); the low byte reads `00`; the
  first 4 words at 0x0280_0000 and 0x02C0_0000 change to `aa` [measured 2026-11-14].
- 0x02D0_0000 is inside the ch4 buffer window, so this is the buffer with its low byte held at 0 [inferred]. Why the
  write BERRs [open]. The manual says nothing about 0x02D0_0000 [schematic: manual].

## 6. 937x (9374, class 9)

Measured on the user's 9374L (2026-11-18/19). Details and tables are in docs/19; this section is the summary.

### 6.1 Chain per channel

| Stage | Part | Notes | Tag |
|---|---|---|---|
| Track and hold | HSH423 | 1 GHz BW; DLY0..6, HOLD and OFS from the `_TRAD_AB/_CD` 74HC594 + DAC8800 (serial_9374.md §2) | [schematic 9374, docs/09 §3.6] |
| Flash ADC | TDA8718 | 8-bit folding flash, 500 MS/s; GAIN from the DAC8800; trims per clock rate from the EEPROM | [schematic]; trims [measured] docs/19 §2.8, §2.24 |
| Demultiplexer | MDX416, one per channel (A505 A, A506 B) | DIO0..77 = the 64-bit ADC memory bus; DBIO0..15 = ADCD0..15; registers at 0x0310_0000 + 0x4_0000·ch (mnx401.md §6) | [schematic 7-79..7-85], docs/19 §2.2 |
| ADC memory | RAM board, J500/J501 | 50 K (9374), 250 K (M), 500 K (TM), 2 M (L) points per channel; written 64 bits wide; address MA5..21 from the MTB411 MEMADD, or DA5..21 when BMAOE is active | [schematic: manual 4-13], docs/19 §2.2 |
| Buffer memory | A1900/A1901 128K×8 SRAM, 128 KB per channel | on ADCD0..15, to DD through 74BCT623s A1902/A1903 | [schematic]; its role in reads [open] |

- **The fastest rate measured is 4 ns per sample: 250 MS/s per channel** with one channel per ADC (the 25 ns CAL
  pulse is 7 samples wide). Faster rates presumably need combined channels (EN_1G, `_SVCON` TYP) [open]
  (docs/19 §2.24).
- The `_TRAD` pair byte bit 7 halts channel C's MDX416, whose DCK clocks the time base. 0x51 on both pairs works
  (docs/19 §2.10) [measured].
- GAL equations of CHEMIN-A and ARTERE-B (the access rules) are not printed [open] (docs/19 §2.2).

### 6.2 Buffer window as the CPU sees it

| Item | Value | Tag |
|---|---|---|
| ch1..ch4 bases | 0x0200/0240/0280/02C0_0000, as on the 9304 (8.2.2 table 0x101613c4) | [read], [measured 2026-11-18] |
| Window | **4 MB per channel = 2 M samples**. It is the ADC memory itself: 8.2.2 `FUN_10010566` indexes samples 0..0x1F_FFFF, with a bank flag above that | [read], [measured] docs/19 §2.4 |
| Format | **one sample per 16-bit word, in time order**; signed 8-bit code in the high byte (D15..8), low byte 0 | [measured] docs/19 §2.10, §2.24 |
| Read condition | **`_SVCON` (0x0320_0007) = 0x64** (TYP 1, EN_AC, EN_BD). After `_RESET` it is 0 and the windows show a scrambled static view | [measured] docs/19 §2.3, §2.4; swreg.md §2 |
| Combined channels | `_SVCON` TYP 2..5 interleave other channels' data into the window | [measured] docs/19 §2.24 |
| Size, user's 9374L | 2,097,152 points per channel (8.2.2's sizing); full address decoding over at least 1 M points | [measured] docs/19 §2.5, §2.6 |
| CPU writes | reach the ADC memory through the MDX416, each 16-byte row one row late (sizing only, with `_SVCON` 0) | [measured] docs/19 §2.4, §2.5 |
| Ring | **(LEN + 1) × 16 words** from the channel base; LEN = MTB411 +0x04 = points / 16 + 1, so two blocks more than the record | [measured 2026-11-19] docs/19 §2.10, §2.27 |

### 6.3 Record length limit

- LEN is 16 bits of 16-word blocks, as on the 9304. So the ring is at most 65535 blocks = 1,048,576 words, and the
  record at most **1,048,544 points** plus the two spare blocks. That is half the 2 M-sample window
  [measured 2026-11-19] (docs/19 §2.27).
- 8.2.2 (`FUN_1000b710`, `FUN_1000cee0`) sizes the ring in units of rows (8) × the interleave; LEN is the low 16
  bits of that count. So the full 2 M points need a larger unit: presumably combined channels [inferred].
- Checked at 4096, 65536, 262144 and 1,048,544 points (CAL 1 MHz at 4 ns on ch2, the whole record read back): the
  rising edges stay 250 samples apart over the whole record, so the ring has no seam [measured] (docs/19 §2.27).

### 6.4 Readout speed

- **501 ns per word (4 MB/s) with the WAIT handshake** [measured 2026-11-19]. Per channel: 65536 points
  32.8 ms, 1,048,544 points 526–532 ms. A full 1 M record of 4 channels takes 2.1 s.
- Fixed timing (`ad rdfix`): reads sampled at 300 ns (521 ns per word) and 400 ns are all correct; at 240 ns and
  earlier words go wrong (11220 of 65536 at 240 ns). The backplane needs about 300 ns per word, so WAIT is as fast as
  this bus goes. Table: docs/19 §2.27.
- **Display frames read a decimated subset:** every decim-th word, decim = record / points. 1000 points take about
  0.5 ms per channel (docs/19 §2.27, docs/20 §2). Otherwise only reading less helps: the MDX416 min/max [open].

## 7. Other models (pointers only)

- 9374: §6.
- LC584 (not 93xx): MAD422 ADC (500 MS/s), HMM436/MAM424 acquisition memory at 0x2300_0000, MDA430
  persistence/min-max at 0x234A_0000, MTC428 transfer controller, MNX427 [LC584, docs/01 §4, docs/04 §2.4–2.5,
  docs/chips/lc584/].

## 8. What our firmware does

- `M93_BUF(ch)`, `m93xx_mem_size()` (6.7.0 `3a584`), `m93xx_acq_read()` (n ≤ record words ending at EA × 16, two
  block reads across the wrap), `mem ch`, `acq`, `acqt` [read].
- `M93_PROBE_CLASS` 0x02D0_0000 in `m93xx_identify()`.
- The adapter swaps the bytes of 16-bit words so that the 68k upper byte is the high byte [measured 2026-11-14].
- The MDX407 and the SRAM side are not touched.
- 937x (`sw/model/`, `sw/app/adaptertest/init.c`):
  - `M93_SVCON`, `SVCON_NORMAL` 0x64: `m93xx_identify()` writes it on classes 8–10.
  - `m93xx_mem_size_9370()` (8.2.2 `FUN_10035f6c`): `_SVCON` 0 and the channel's MDX416 byte 0x04 during the test,
    then 0x64 and 0. `mem n` uses it on classes 8–10.
  - `rec <points>`: `m93xx_record()` takes 16 … `M93X_REC_MAX(r)`, a multiple of 16, and writes LEN = points / 16
    + 1. `M93X_REC_MAX` is `M937_REC_MAX` = 65535 × 16 − 16 = 1,048,544 when `_TRIB` is set (937x), else
    `M93_REC_MAX` 4096. The ring (`m93xx_ring_words()`) is the record + 32 words.
  - `acq` and `acqt` read each channel's record in turn into one shared 2 MB buffer (`recbuf`) and print the read
    time per channel above 4096 points. `recdump <ch> [first] [count] [time]` reads one channel of the last `acqt`
    record from sample `first` on, or times reading all of it.
  - `m93xx_acq_read_decim()`: n points, every decim-th word, ending at EA × 16. It reads through
    `bus_read16_stride()` (one address step of 2 × decim bytes per word) in runs of up to 256 points, split at the
    ring's wrap, and keeps the high bytes. The wave port uses it with decim = record / points (docs/20 §2).

## 9. Open

- MDX407 registers and whether 6.7.0 class 0 uses them.
- The `_SADC` region map (`_SADC1`, `_SADC2`, `_SADCA`).
- The CPU-write behaviour of the PSRAM pair when idle.
- 937x: the full 2 M points per channel, presumably with combined channels (LEN then counts larger units)
  [inferred]; the combined-channel set-up (EN_1G, `_SVCON` TYP 2..6, docs/19 §3 item 2) is not tested.
- 937x: what the 128 KB buffer SRAMs (A1900/A1901) hold, and when the CPU sees them.
- 937x: the MDX416 min/max data as a faster display readout.
