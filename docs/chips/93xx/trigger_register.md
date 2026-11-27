# Trigger registers: MTR408 control (device 8) and TV/EXT select (device 10); the 937x coupling register

Status: register reference, 2026-11-19. View: 6.7.0 and the BBB adapter on the user's 9304 (§1–6); 8.2.2 and the
user's 9374L, class 9 (§7).
Tags: **[measured <date>]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Plain hex function addresses
are 6.7.0 ROM offsets; `FUN_`/`DAT_` names are 8.2.2's. Protocol in serial_bus.md.

## 1. The hardware

- The 9304 trigger has **two comparator paths** in the MTR408: comparator 2 = 6.7.0 "path A", comparator 1 =
  "path B". Any channel reaches them through its FE pick-offs (FE bits 4/3) [schematic FE trigger 8-35/8-36],
  [read].
- Device 8 = `_TRFE_T`: two 74HC594, chain SDWA → A5004 → A5005. With MSB-first shifting
  A5005 = bits 15..8 (MTR408 #2, path A) and A5004 = bits 7..0 (MTR408 #1, path B) [schematic 8-36], [inferred
  order]. Per byte QA SPOS, QB SNEG, QC `SET_IMTR`, QD DC, QE AC, QF HFREJ, QG TBWL, QH = CAL40 (A5005) / TRC50 (A5004)
  [schematic; QH names scan?].
- Two MTR408s only (A5001, A5002) [schematic: parts list].
- Device 10 = `_TRTV_T`: two 74HC594, A5009 = bits 15..8, A5008 = bits 7..0 [schematic].
- Both cleared by `_RESET`: EXT ÷10, no EXT 50 Ω, no source [schematic].
- MTR408 pin levels are not checked [inferred].

## 2. Width: 16 bits on the 9304

- **6.7.0 sends device 8 as 2 bytes on class 0** (`0x0041_8A1D` set, `3bc42`), 5 bytes (40 bits) on the other
  classes [read].
- The 9304 board has two 74HC594 on device 8 [schematic].
- The 9304 manual (4-6, 4.2.4.1) calls 0x0141_4000 "the 40 bit shift register": five bytes ch1, ch2, ch3, ch4,
  EXT with TEXT50 in the ch2 byte and `_EXT/10` in the EXT byte. That is the 9314/9374 layout (one comparator per
  input), not this board's two 74HC594 [schematic], see README.md §3. The 937x layout is in §7.
- Edge triggering works with the 16-bit frame [measured 2026-11-15].

## 3. Device 8, 0x0141_4000

Per byte, from bit 7 down: [`CAL40` or `TRAC50` | TBWL | HFREJ | AC | DC | `SET_IMTR` | SNEG | SPOS]
[schematic]. 6.7.0 builds the bytes in `3c7c4` (shadows `0x0041_8A3C` = path A, `0x0041_8A3D` = path B) [read].

| Bit (byte) | Path A (bits 15..8) | Path B (bits 7..0) | 6.7.0 | Tag |
|---|---|---|---|---|
| 7 | `CAL40`: calibrator tap 1/40 (1) or 1/4 (0) for VCAL | `TRAC50`: EXT 50 Ω (RL5001), gated in hardware by `_OVFE_T` | CAL40 from `0x0041_8AA6` bit 25, set by default (`3c3e2`); `a91d4` sets it for small stimuli | [schematic], [read] |
| 6..3 | coupling code | coupling code | ROM 0xEFE34 by `TRIG_COUPLING`: `01 03 05 04 03` (DC, AC, LFREJ, HFREJ, HF), or `08 0a 0c 04 03` with the bandwidth limit | [read] |
| 2 | `SET_IMTR2` | `SET_IMTR1` | 1 = a channel source (class 0) | [read]; QC is wired, toward the `SET_IMTR1/2` nets of the MTR408s [schematic 8-36, checked on the 300 dpi render]; what it switches [inferred] |
| 1..0 | slope | slope | **0x02 = rising, 0x01 = falling** (measured); both for HF (coupling 4); swapped on inverting ranges (`3c348`) | [read], [measured 2026-11-15] |

- Read against the schematic names (bit 3 DC, 4 AC, 5 HFREJ, 6 TBWL), the codes do not read naturally: DC = DC;
  AC = DC + AC; LFREJ = DC + HFREJ; HFREJ = HFREJ alone; DC with BWL = TBWL alone. So the names, or their polarity,
  are not settled [open].
- **Slope names against behaviour:** the schematic calls bit 1 SNEG and bit 0 SPOS, but 0x02 triggers on a
  **rising** edge on CH1 at 1 V/div (a non-inverting range) [measured 2026-11-15]. 6.7.0's threshold calibration
  uses slope 2 on class 0 (`a7022`, `0x0041_8A1E`) [read]; which user slope 6.7.0's apply maps to 2 was not traced
  [open]. The threshold DAC is also inverted (higher code = lower level), so the comparator inputs may be the
  other way round from the names [inferred].
- `3bc42` returns 1 when any byte has bit 4 set (AC), used as a settling hint [read].
- On other classes it grades bit 7 changes of bytes 4/1 as relay changes (grade 3) [read].

## 4. Device 10, 0x0141_5000 (EXT-TV-SEL)

| Bit | Net | Function | Tag |
|---|---|---|---|
| 15 | `TVINV` | TV polarity | [schematic] |
| 14 | `TEXT_ON_MTR2` (RL5003) | EXT to comparator 2 (path A) | [schematic] |
| 13 | `TEXT_ON_MTR1` (RL5002) | EXT to comparator 1 (path B) | [schematic] |
| 12 | `EXT10` (RL5000) | 1 = EXT ×1, 0 = ÷10 | [schematic] |
| 11 | `SETHDTV` | TV standard | [schematic] |
| 10 | `SET875` | TV standard | [schematic] |
| 9, 8 | `MB`, `MA` | TV select | [schematic] |
| 7..0 | `_STI _STW SVS _STAT ST3 ST2 ST1 ST0` | to the time base / MST412 | [schematic] |

6.7.0 (`3cb10`, written through `3b9b6(4, …)` so relay bits 0x7000 are graded 3) [read]:
- base value ROM 0xF0070[trigger mode] = `eb ab 6b 2cb eb f7`, 0xF8 / 0xD7 in two special cases, \| 0x10;
- EXT on path A adds 0x4000 (0x6000 with a flag), and 0x1000 for EXT rather than EXT/10;
- EXT on path B adds 0x3000, EXT/10 on path B adds 0x2000.
- In the threshold calibration `a7022` writes ROM 0xFD058[path] \| `0x0043_C6A2`: `00fb` (path A), `00fc` (path B).

- **Edge mode is `00fb`. Without it no trigger is seen** [measured 2026-11-15].
- The `ST*` codes and `SET_IMTR` are [inferred]/[open].
- The 9304 manual (4-7) and the 9374 give `15 _TVINV | 14..12 TVS2..0 | 11 HDTV | 10 875 | 9 MB | 8 MA | 7 _STI |
  6 _STW | 5 _SVS | 4 _STS | 3..0 —`, TVS = 001 ch1 … 101 EXT [schematic: manual text]. **The 9304 drawing
  differs**: bits 14..12 are relays, bits 3..0 are ST0..3 (A5008/A5009, 8-36) [schematic]. 6.7.0's EXT bits
  (0x1000..0x6000) follow the drawing [read].
- MA/MB drive the A5003 74HCT153 selects (TV1/TV2 from the LM1881 A5007) [schematic].

## 5. Thresholds

- Path A threshold = MCL404 0x0300_0012, path B = 0x0300_0010 (`3adae`, class 0) [read], [measured A]. See
  mcl404.md §3–4 for the scale (about −70 codes per ADC count, hysteresis 9 counts).

## 6. Measured (2026-11-15/16)

- CH1, the 1 kHz 3 V square, 1 V/div DC: FE bit 4 on CH1, path A byte `8E` (CAL40 \| DC code \| channel \|
  rising), device 10 `00fb`, threshold A: the record ends after a rising edge [measured].
- Threshold window `8E00` triggers for codes 0x7100..0x8100 at 1 V/div; calibrated line −70 codes/count [measured].
- Not tried: path B, EXT, EXT/10, TV, AC/LFREJ/HFREJ/BWL curves, the qualified (MST412) modes.

## 7. 937x (class 9): coupling register, TV word, source select

Source: 8.2.2's trigger apply `FUN_100123ac` [read]; measured on ch2 with the CAL square (docs/19 §2.22, §2.23,
§2.26). One comparator per input, the 40-bit layout of the manual (§2).

### 7.1 Device 8 (0x0141_4000): 40 bits, a byte per source

- 5 bytes from `DAT_1018ad6a`: A, B, C, D, EXT, **A shifted first**, strobe after (`FUN_10011f7a`) [read],
  [measured 2026-11-18].
- Byte (`FUN_100128ee`) = **coupling code << 3 | slope** [read]:

| Bit (byte) | Content | Tag |
|---|---|---|
| 7 | byte B (ch2): `TEXT50` (EXT 50 Ω); EXT byte: `_EXT/10`; bytes A, C, D: 0 | [schematic: manual 4-6]; our firmware leaves both 0 |
| 6..3 | coupling code, ROM 0x1015e4ac (table below) | [read] |
| 2 | 0 (no code reaches it) | [read] |
| 1..0 | slope: **0x01 = rising, 0x02 = falling**, 0x03 = both (HF); 8.2.2 XORs the slope with the channel's inversion | [read], [measured 2026-11-18] |

| `TCPL_*` | Row 0 (full bandwidth) | Row 1 (TBWL, source front end limited) |
|---|---|---|
| DC | 01 | 08 |
| AC | 03 | 0a |
| LFREJ | 05 | 0c |
| HFREJ | 04 | 04 |
| HF | 03 | 03 |

- ROM 0x1015e4ac holds `01 03 05 04 03 00` / `08 0a 0c 04 03 00` [read]: the same codes as 6.7.0's ROM 0xEFE34 (§3).
- **The slope bits are the other way round from the 9304** (§3: 0x02 rising there). On the 9374, bit 0 (SPOS)
  fires on the rising edge, so the schematic names fit [measured 2026-11-18].
- Measured (ch2, 1 kHz CAL square, 200 mV/div, threshold 0x7800): `pos` fires on the rising edge (0..1 samples),
  `neg` on the falling edge, `hf` on either, `ac` as DC; thresholds outside the square (0x5000, 0x9800) never
  fire [measured 2026-11-18].
- **Row 1 (TBWL)** is used when the source's front end has a bandwidth limit (`FE937_BWL200`, `FE937_BWL25`).
  It adds **11 ns** to the trigger delay [measured 2026-11-19, docs/19 §2.26]:

| Source front end | Coupling | Trigger delay (record position = 8.97 samples + delay) |
|---|---|---|
| full | DC, row 0 | 19.5 ns (falling: 19.6 / 19.2 ns at 4 / 20 ns) |
| 200 MHz limit | DC, row 1 | 30.6 ns |
| 25 MHz limit | DC, row 1 | 31.5 ns |

  The 200 MHz edge is still one sample fast, so the extra delay is in the trigger path. Not measured: AC, LFREJ,
  HFREJ, ch1/3/4 and EXT as the source [open].

### 7.2 Device 10 (0x0141_5000): TV word

- 8.2.2 writes the TV/MST412 word, 16 bits, together with `_TRIB_T` (`FUN_100123e2`, `FUN_10012136`) [read].
- **Edge trigger: 0x00F0** = `_STI _STW _SVS _STS` high in the manual's layout (§4), TVS = 000: TV and MST412 off
  [read]. Part of the set-up that triggers [measured 2026-11-18]. The 9304 uses `00fb` (§4).
- TV trigger not tried [open].

### 7.3 Source select: `_TRIB_T` (device 23, 0x0141_B000)

- 32 bits, **(source & 7) << 11 | 0x60** for a single-source edge on 4 channels, EXT 0x2060 (`FUN_10012d9a`)
  [read]; ch1..4 measured [measured 2026-11-18]. Bit names and frame: serial_9374.md §4.

### 7.4 Front end: ENB

- HFE419 output B (`FE937_ENB`, 0x20_0000 in the 24-bit front-end word) feeds the trigger comparator. It is set on
  the source channel in the set-up that triggers (docs/19 §2.22) [measured 2026-11-18].

### 7.5 Threshold DACs

- ch1..4 at 0x0300_0018 / 1A / 1C / 1E, EXT at 0x0300_0010: 5 words from `DAT_1018ad70` through `DAT_1018ad7c..8c`
  (`FUN_100120b2`) [read]. ch1..4 used [measured 2026-11-18]; EXT not tried.
- **A higher code is a lower level.** ch2 at 200 mV/div: 0 V near 0x9130, about 110 codes per ADC count
  [measured 2026-11-18].
- **One line per G1G0 code, not per range** (`tcal9374`, docs/19 §2.23) [measured 2026-11-18]:
  - on ch2 every G0 range from 10 mV to 5 V/div gives the same line (0-count code within ±10 codes);
  - slope −116.8 … −123.2 codes per count over all channels and G codes;
  - hysteresis (fall − rise) / slope: 7.1–7.3 counts at G0 (×2.5), 4.9–5.1 at G1 (×5), −3.1 … −3.8 at G2 (×12.5).
    At ×12.5 the noise (about ±10 counts) is wider than the hysteresis, so the lines are where a noisy DC level
    fires;
  - the midpoint of the two lines moves with the gain: about −2.3 counts at ×5, −5.6 at ×12.5.
  - Per-channel values: docs/19 §2.23. The comparator follows the gain stage [inferred].
- A rising trigger needs the signal to go below level − hysteresis first; the trigger window is short by the
  hysteresis at that end [measured 2026-11-18].

### 7.6 Prerequisites outside the trigger registers

- **MTB411 +0x00 = 0x08.** With 0 (as `_RESET` leaves it) nothing triggers [measured 2026-11-18]; 8.2.2 writes
  mode | 8 [read]. See mtb411.md §3.1.
- **MST412 row 0** `bf ff ff ff ff 00` (8.2.2 ROM 0x1015e0f8; 6.7.0's default edge row) [read], written by
  `init9374`. See mst412.md §3.1.
- For the trigger position in the record (RT, DRT, IT and the ITTEP clear before every arm): mtb411.md §3.7,
  §3.8 and docs/19 §2.26.

## 8. What our firmware does

9304 (class 0):

- `M93_SER_TRIG`, `M93_SER_TVEXT`, `TRIG_*`, `TVEXT_*` (`sw/model/model.h`).
- `m93xx_trig_write()`: 16 bits; refuses `TRAC50` (EXT 50 Ω) unless 50 Ω is allowed.
- `m93xx_tvext_write()`: 16 bits; waits 20 ms when bits 0x7000 change (as `3b9b6` grade 3).
- `m93xx_trig_edge()`: path A only: pick-off on the source channel, byte `0x80 | code << 3 | 0x04 | slope`,
  device 10 = `00fb`, threshold A. The coupling table is 6.7.0's ROM 0xEFE34.
- `m93xx_overload_action()`: clears `TRAC50` on an EXT overload.
- `vcal` sets or clears CAL40 for the VCAL stimulus (as `a91d4`).
- Shell: `trig`, `fe trig <hex>`, `fe tvext <hex>`.

937x (class 9; `sw/model/m937x.c`, `m937x_tcal.c`):

- `TRIG937_RISE` (0x01), `TRIG937_FALL` (0x02), `TRIG937_TVOFF` (0x00F0), `M937_THR(src)`, `M937_THR_EXT`,
  `M93_SER_TRIBT`, `TRIBT937_CH(src)`, `FE937_ENB`, `FE937_BWL200/25` (`sw/model/model.h`). State in
  `m93xx_regs`: `tcpl937[5]`, `tribt937`, `tsrc937`, `thr937[]`, `tcal937[ch][G]`.
- `m937x_trig_words()`: no bus access. Source byte = ROM 0x1015e4ac code << 3 (row 1 when the source has a
  bandwidth limit) | slope (both for HF); the other four bytes 0; `_TRIB_T` = `TRIBT937_CH(src)`.
- `m937x_trig_apply()`: ENB on the source and off on the others (`m937x_fe_write()`, so `vert` and `vcal9374` keep
  it), the 40-bit coupling frame, TV word 0x00F0, `_TRIB_T` (32 bits), then the source's threshold DAC.
- `m937x_trig_edge()`: `m937x_trig_words()` + the level + `m937x_trig_apply()`.
- `m937x_bwl_set()`: the front-end limit; on the trigger source it moves the coupling code to the other row and
  re-applies.
- `m937x_tcal_run()`: the threshold lines per G code (the BNC cut off with VOFF3, the offset DAC as the level, the
  trigger as the detector); `m937x_tcal_code()`: level in counts → DAC code through the line of the current range.
  Saved in `/sd/cal9374.bin` version 2.
- `m937x_init()` step 2b: MTB411 +0x00 = 0x08, MST412 row 0, no trigger source.
- `m937x_acq_trig_pos()`: 8.97 samples + the delay from the coupling byte's row (TBWL, +11 ns) and the 25 MHz bit.
- Shell: `trig9374 [<1..4> <pos|neg> <level: DAC hex, or counts as 25c> [dc|ac|lfrej|hfrej|hf]]` (no arguments:
  prints the state and the level in counts), `tcal9374 [1..4|all] [V/div] [settle ms]` then `cal save`,
  `bwl9374 <1..4> <full|200m|25m>`.
- Not done: EXT (shelved, docs/19 §3), TV, MST412 smart trigger, `TEXT50` / `_EXT/10`.
