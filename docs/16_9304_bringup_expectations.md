# 16 — 9304 bring-up: what to expect (firmware 6.7.0 and front-panel captures)

Status: 2026-10-29.

The first BBB-adapter tests run on the 9304 and cover **memory access** and the **front panel**. This doc lists
what the original firmware does there, so the BBB side can be checked against it. It completes doc 15, which has
the 6.7.0 image, the main-board address map, the serial device table and the board identification.

Sources:
- 93xx CPU2 firmware 6.7.0 (`extracted/93xx670/`, doc 15). It is one image for all 93xx, the 9304 included. ROM
  data is copied to RAM at reset with RAM = ROM + 0x30_5646 (bank 2 → 0x0040_xxxx).
- Logic-analyser captures of the LC584's J2 panel link: the author's archive (not published),
  decoded with `tools/fp_capture/`.
- LC584 notes for comparison: doc 02 §4.2, doc 07 §7.1, doc 09 §J4.

Confidence markers as in doc 09: **[read]** from code, data or capture; **[inferred]** derived.

## 1. FNT93 is the display font ROM
`Lecroy 93xx_FNT93_V1.1_M27C256B_A1.bin` is not front-panel firmware [read]:
- it contains no code and no vectors;
- rendered as bitmaps it shows glyphs: four 8-pixel-wide character sets side by side (one byte each per 4-byte
  row), 16 rows per character.

It is the character generator of the original display, which the HDMI panel replaces. **No dump of the
front-panel processor exists:** the 68HC05 runs from internal ROM.

## 2. Front panel

### 2.1 The link is the same as on the LC584
The 6.7.0 driver uses the same protocol, timeouts and commands as the LC584's 9.3.0 (doc 02 §4.2) [read]:
- **Driver:** `io_fp_read` 0x7d826, `io_fp_write` 0x7d8ce. Data goes through serial device 3 (0x0140_E000:
  `+0x200` select, `+0x100` one bit per access, MSB first). The handshake is a CPU-card register at
  **0x0110_0000**:
  - read bit 7 = `-FPCP`;
  - write 0x80 = `-CPFP` low (strobe);
  - write 0x00 = release;
  - write 0x40 before a transmission. That bit drives a ≈10 µs `-FPRT` pulse, i.e. it resets the panel's 68HC05
    (LeCroy's SERVAL/SOLDAT listings, docs/chips/93xx/cpu_card_pals.md §4.1; the LC584 has the same at 0x34700000).
- **Timeouts:** ≤ 0xA0 (160) polls for `-FPCP` = 0 before a byte; ≤ 1000 for `-FPCP` = 1 after it.
  Errors: "io_fp_read:timeout", "io_fp_write:timeout", "io_fp_write: no response after restart/rewrite".
- **Commands** (ROM 0x105A5C, RAM 0x0040_B0A2, 4-byte slots):
  - `81 5A 0D` init;
  - `81 53 06` restart;
  - `81 53 FF`.
- **FP_Restart** (0x81f94): sends a command, then polls up to 10000 times for a reply. A 2-byte reply must start
  with `5F`, else "FP_Restart: funny count-message"; no reply gives "FP_Restart: timeout".
- **FP_Handle** (0x81c62): polls ≤ 0x22 bytes. More than 0xA6 polls without `5F`/`5E` gives "watchdog limit
  exceeded" and a restart.
- On the BBB this is SPI0 plus two GPIOs, as rev C wires it (doc 12):
  - P9_17/18/21/22 = `-SFPR`/SDWD/SDRD/`-SCKD`;
  - P9_27 = `-CPFP` out;
  - P9_30 = `-FPCP` in.

### 2.2 Wire timing (LC584 capture `fp2-1.sr`, 4 MHz) [read]
Channels: D0 `-FPCP`, D1 `-CPFP`, D2 `-FPRT`, D3 `-RESET`, D4 `-SCKD`, D5 SDRD, D6 SDWD, D7 `-SFPR`.

| Step | Wire | Measured |
|---|---|---|
| frame | `-SFPR` low around the whole message | 4–10 µs before the first strobe |
| 1 | wait for `-FPCP` = 0 (panel ready) | |
| 2 | `-CPFP` low | |
| 3 | 8 clocks, MSB first: `-SCKD` idles high, 0.25–0.5 µs low pulses, about 4 µs per bit. SDWD valid at the rising edge. **Full duplex**: the panel shifts its byte out on SDRD at the same time | ≈ 30 µs per byte (≈ 250 kHz bit-banged) |
| 4 | panel: `-FPCP` high | 10–25 µs after the last clock |
| 5 | `-CPFP` high | a few µs later |
| 6 | panel: `-FPCP` low, ready for the next byte | 20–120 µs |

A hardware SPI master (mode 3) can produce the clock as long as each byte is gated by steps 1–2 and 4–6. The
panel needs no particular bit rate.

### 2.3 Messages seen on the wire (LC584 capture `fp2.sr`, 56 s from power-up) [read]

| CPU → panel | Panel → CPU | Meaning |
|---|---|---|
| `81 5A 0D` | `5F 0C 00` | init. The reply is already in the same transfer (full duplex) |
| `00 00` (poll) | `5F 0C` | heartbeat, **68HC05 version 0x0C** (the value 6.7.0 and the LC584's 9.3.0 require) |
| `00 00` | `5E 07` | alive, about every 3.8 s |
| `00 00` | `4k dd` | knob k (`01kkkkk`, k < 20) turned by the signed delta dd. Seen: knobs 0, 8, 9, 15; deltas −20…+31 |
| `00` | `1p bbbbbb` | button b, p = 1 pressed / 0 released. Seen pressed: C9, D4–DB, E1, E3, E5, E6, EB, F4, F6, FC; each followed by its release (0x80 \| b) |

While a knob turns, the CPU polls every 62.5 ms. The poll frame is `00 00` when a 2-byte message is expected,
`00` for a button byte.

`fp1.sr` uses a different probe assignment. Its bytes (09, FF/30, 96, …) do not follow the panel format: probably
another serial link, not decoded.

### 2.4 Key and knob maps (the only 93xx-specific part)
6.7.0's `FP_Handle` translates codes through two tables [read]:
- buttons: ROM 0x1059F8, RAM 0x0040_B03E, 57 entries (< 0x39). **44** mapped; 0xFF = unmapped. Button 8 has a
  special path when 0x0040_BC6E = 2.
- knobs: ROM 0x105A44, RAM 0x0040_B08A, 20 entries. **13** mapped. The flags at ROM 0xFB540 send knobs 4, 7, 13
  and 16 to a second handler (0x81be0): not an acceleration but the rounding counts-to-steps of §2.7 (9.3.0 has
  the same pair).

```
buttons 0..56: 02 01 00 15 ff ff ff ff ff ff ff ff ff ff ff 43 44 45 ff ff 3a 28 2e 39 38 27 37 2a 22 26
               21 25 17 18 19 16 35 14 36 10 3b 12 0f 1a 0e 0b 05 04 0c 0d 1c 1b 13 0a 06 03 02
knobs 0..19:   31 33 ff ff 1f ff ff 1d 31 33 ff 1e 41 40 ff 07 42 3f ff 08
```

**The captures come from the LC584**, as far as the user recalls; they were taken years ago. That fits the
codes:
- captured button 0x09 is unmapped in 6.7.0;
- 0x3C is beyond its range (6.7.0 would log "FP_Handle: ill. button count").

So §2.2–§2.3 describe the LC584's panel link on the wire. The 93xx firmware drives the same protocol (§2.1). For
the 9304's own key map, capture one session on the 9304 pressing every key and turning every knob, and compare
with the table above.

### 2.5 The codes are matrix positions (9300-5 "Generic Front Panel", 9374 manual 7-173…7-175 = PDF 374–376)
The user suggested that the codes follow the keyboard wiring, two orthogonal sets of lines. The 93xx panel
schematic confirms it [read]:
- **Keys:** the 68HC05C4 drives scan lines SA..SH from PB0..7 (pull-ups RN2) and reads data lines DD0..DD7 on
  PC0..7 (pull-downs RN1). Sheet 2 is a generic 8 × 8 matrix of switches named **A0…H7**: letter = scan line,
  digit = data line. That gives 64 positions, the 6-bit button index. The keyboard assembly, over J2/J3, populates
  a subset.
- **Knobs:** an "encoders matrix", 13 two-bit encoders (34 BAW62 diodes). They sit on scan lines SJ..SN (PA0..4)
  and on pairs of the same data lines, with names = scan letter + data pair:
  - J10, K10, L10, M10, N10 on DD1/DD0;
  - K32, L32, M32, N32 on DD3/DD2;
  - J76, K76, L76, M76 on DD7/DD6;
  - nothing on DD5/DD4.

  That is 5 scan × 4 pairs = **20 positions, exactly 6.7.0's knob limit (< 0x14)**, of which 13 are fitted,
  matching 6.7.0's 13 mapped knob slots.
- **Board layout (7-175):** the encoder footprints carry these names:
  - top: J76, K32, N32;
  - middle: K76, J10, K10, N10;
  - bottom: L76, M10, L10, M76, M32, L32.

  So the drawing tells which physical knob is which matrix position.

**The code formula** (settled for the 9304 knobs in §2.6; the notes below are from before):
- With knob code = scan × 4 + pair (J..N = 0..4; 10/32/54/76 = 0..3), 11 of the 13 fitted encoders land on slots
  6.7.0 maps. J76 and K32 would need slots 1 and 19 instead of 3 and 5.
- The 6.7.0 knob table maps the same functions twice (0x31 at slots 0 and 8, 0x33 at slots 1 and 9), so it
  probably serves more than one panel variant.
- For keys, 6.7.0 accepts codes < 0x39. With code = scan × 8 + data that is A0…H0, i.e. no H1..H7 keys on the
  9304 keyboard.

To settle the formula, capture one session on the 9304 (keys pressed and knobs turned in a known order) and decode
it with `tools/fp_capture`.

### 2.6 First 9304 panel session on the BBB (2026-11-14) [measured]
Rev C adapter, 9304 front panel on J2. There was no main board; the BBB ran from its barrel jack, which feeds the
adapter +5 V through F1. `adaptertest`: `ad init`, `fp init`, `fp watch 3c`. Log: `tools/fp_capture/9304_bbb_2026-11-14.txt`.
- **Link:** `81 5A 0D` gave **version 0c**, then the `5F 0C` heartbeat. After that `5E 07` came every ~3.8 s.
  The first boot showed `5E 55` once and the second boot did not. 0 handshake errors in 60 s.
- **Idle:** the panel keeps `-FPCP` high while it has nothing to send. A poll then only times out, so
  `fp_poll` checks `-FPCP` first (`fp_link.ready`).
- **Map session** (same day). One control at a time, each named as it was pressed. Log and running notes:
  `tools/fp_capture/9304_bbb_2026-11-14_map.{txt,tsv}`. Where names arrived while the previous one was still being
  filed, codes were assigned one key late; repeated presses of those keys gave the codes below. Table in
  `sw/panel/fp_map.c`.

**Keys, 43, every code unique** (`11bbbbbb` pressed, `10bbbbbb` released; scan line A..H = bits 5..3,
data line = bits 2..0):

| Code | Key | Code | Key | Code | Key |
|---|---|---|---|---|---|
| G7 | AUTO SETUP | E5 | WAVEFORM RECALL | D0 | TRACE 4 |
| G6 | MENU 1 | F1 | CURSORS/MEASURE | D2 | CHANNEL 1 |
| G5 | MENU 2 | E3 | PANEL SETUPS | D3 | CHANNEL 2 |
| G4 | MENU 3 | E0 | MATH SETUP | C5 | CHANNEL 3 |
| G3 | MENU 4 | D7 | STOP | C7 | CHANNEL 4 |
| F3 | MENU 5 | D4 | AUTO | D1 | FIND |
| F2 | MENU 6 | D5 | NORM | C1 | VAR |
| G2 | MENU 7 | D6 | SNGL | C2 | COUPLING |
| G1 | RETURN | F7 | ZERO | C6 | ZOOM TRACE A |
| G0 | SCREEN DUMP | F6 | TIMEBASE SETUP | C4 | ZOOM TRACE B |
| F0 | SHOW STATUS | E7 | TRIGGER SETUP | C3 | ZOOM TRACE C |
| E1 | CLEAR SWEEP | B2 | TRACE 1 | C0 | ZOOM TRACE D |
| F5 | DISPLAY | B1 | TRACE 2 | E4 | SELECT A B C D |
| E6 | UTILITIES | B0 | TRACE 3 | E2 | RESET |
| F4 | WAVEFORM STORE | | | | |

- **Matrix use:** C, D, E, F and G are full; B0..B2 are the only B keys; nothing is on A or H.
- **Missed presses:** ZOOM TRACE B (C4) and ZOOM TRACE D (C0) gave nothing in the first session. Pressed firmly,
  both were steady over 9 presses. Their contacts may be weak.
- **Bounce:** RESET and TIMEBASE SETUP each sent one release twice in 7–9 presses.
- **6.7.0's button table does not fit this panel:** it leaves B0–B2, C2 and C3 unmapped and maps A0–A3 and
  H0. It serves another panel version (§2.5 open point); the firmware picks the table by model.

**Knobs, 11** (K10 and K32 not fitted on the 9304). Message `01kkkkk dd`, dd = clicks since the last poll,
two's complement:

| Code | Encoder | Knob | Code | Encoder | Knob |
|---|---|---|---|---|---|
| 0 | J10 | LEVEL | 12 | M10 | ZOOM POSITION X |
| 3 | J76 | DELAY | 13 | M32 | ZOOM X |
| 7 | K76 | TIME/DIV | 15 | M76 | MENU KNOB 2 |
| 8 | L10 | ZOOM POSITION Y | 16 | N10 | VOLTS/DIV |
| 9 | L32 | ZOOM Y | 17 | N32 | OFFSET |
| 11 | L76 | MENU KNOB 1 | | | |

- **Encoder names:** they come from the §2.5 formula (scan × 4 + pair), so they do not test it. The test is the
  7-175 board layout. If the formula holds, the knobs sit like this:
  - top: DELAY (J76), not fitted (K32), OFFSET (N32);
  - middle: TIME/DIV (K76), LEVEL (J10), not fitted (K10), VOLTS/DIV (N10);
  - bottom: MENU KNOB 1 (L76), ZOOM POS X (M10), ZOOM POS Y (L10), MENU KNOB 2 (M76), ZOOM X (M32), ZOOM Y (L32).

  The user confirmed these positions on the panel (2026-11-14), so the formula holds for all 11 knobs.
- **Fast turning:** the first byte never changes. Of the 11 knob first bytes `40 43 47 48 49 4B 4C 4D 4F 50
  51`, none had bit 5 set. Speed shows only in dd: DELAY reached −57 … +25, OFFSET −31 … +18, the others about
  ±16. The largest values come at a fast reversal.
- **Zero deltas:** the panel sometimes sends a knob message with dd = 0 (`40 00`, `4F 00`). These are ignored.
- **Unclear messages:** `5E 55` once after the first power-up, and `5E FE` once after an `fp init` sent while
  messages were queued. Otherwise always `5E 07`.
- **6.7.0's knob table:** it maps codes 1, 4 and 19, which do not exist on the 9304, and leaves 3 (DELAY)
  unmapped. That is another sign it serves a different panel version.
- **Firmware changes from this session:**
  - `fp_init` first reads out queued messages; an `81 5A 0D` sent into a pending message timed out (-116).
  - `fp watch` stops when its client disconnects.

### 2.7 Knob counts to steps (9.3.0) [read]

A knob message carries the counts since the last poll (§2.3: about ±16 in a normal turn). 9.3.0's `Fp_Poll`
(0x1BA160) does not pass them on as they are: a state word per knob (0x360E88 + 4 × code) keeps what is not yet a
step, and the knob's function gets the steps only (none: no call).
- **Most knobs** (0x1BA94C): the counts kept plus the new ones, divided by 4 toward zero, are the steps; the
  remainder is kept. Four counts a step, however the messages split them.
- **Codes 4, 7, 13 and 16** (the flags at 0x1BAEE4; on the LC584 TIME/DIV, ZOOM X and VOLTS/DIV, code 4 is not
  fitted) (0x1B9FD0): the counts are rounded. A turn the other way first gives one count back; then the counts
  kept plus the new ones, v, give the steps (v + 2) / 4 for v > 0 and (v − 1) / 4 otherwise, toward zero. After
  a step the remainder is clamped to ±1. So a step comes after 2 counts up or 3 down, then about every 3 (messages
  of one count) to 4 counts (two or four).
- **The menu knobs, OFFSET, LEVEL, DELAY and the zoom positions** are of the first kind.
- **Ours:** `fp_knob_steps()` (sw/panel/fp_map.c) does both; scopegui (the AI-64 screen) and the BBB's own
  screen task use it, so the panel port (5002) still sends the raw counts (`K <code> <counts>`). Before
  (until 2026-12-20) every count was a step: VOLTS/DIV and the menu knobs went four times too fast, and a fast
  turn (a message of 16 counts) skipped 16 V/div settings at once. With scopegui r0.15 on the AI-64 the knobs
  feel right on the LC584 (user, 2026-12-20).

## 3. Memory access

### 3.1 What the firmware reads first: board identification
The BBB driver can repeat `FUN_331c` (doc 15 §5). Expected on a 9304 [read for the code path, inferred for the
9304's answers]:

| Access | Expected on a 9304 | Meaning |
|---|---|---|
| read 0x02C0_0000 | answers | acquisition board present (silent → hard option 0x4000, "no acquisition board") |
| read 0x0310_0000 | answers | not a 9320 |
| read 0x0370_0000 | **silent** (bus error) | 9310 family |
| write 0x55AA to 0x02D0_0000, read the low byte | **0x00** | class 0 = 9310/9314/9304 (≠ 0: 9360) |
| serial device 11 (0x0140_4000) | `& 0xF0 == 0xC0` | "930x" (9304) instead of "931x". With hard option 0x2000 a 2-byte read that must give 0xFF |

**A silent address is normal here.** The rev C BERR timeout (doc 12 §3) must end the cycle and report "absent".
It must not hang or kill the kernel driver.

### 3.2 Buffer memory: layout and the sizing test
- **Per-channel bases:** 0x0200_0000, 0x0240_0000, 0x0280_0000, 0x02C0_0000 (+0x10 = data start). The control
  blocks are at 0x0310_0000 + 0x4_0000·ch (doc 15 §3). The 16-bit accesses are CPU-readable and **CPU-writable**,
  since the sizing writes there.
- **Data on D15..8 [read]:** the test pattern is `0x1500 0x2A00 0x3600 0x4A00 0x5500 0x6300 0x7500 0x8A00 0x9900
  0xAA00` (ROM 0xEFF50). The LC584 buffer reads showed the same byte lane (tools/lc584_test README).
- **Sizing `FUN_3a584(base, max)` [read]:**
  - the stride is 1024/4 = 256 halfwords (512 bytes);
  - at each step: pre-fill with 0xFF00, write the pattern (1 halfword, or 10 when the descriptor flag +0xB is set,
    then starting 8 halfwords earlier), compare;
  - it also checks whether the **first** location changed, i.e. the address wrapped;
  - it stops at the first mismatch or wrap. The result is rounded down to a multiple of 1024 points and matched
    against the memory table 0x0010_015C (0x800, 0x2000, 0x4000 … 0x80000 points; the same table as the LC584's
    9.3.0).
- **Caller `FUN_3aa4a`:** sizes each channel, sets the memory class 0x0044_20A6, and limits it for class 6 (9320,
  ≤ 9) and class 7 (9360, ≤ 0xB). For class 0 above class 0xB, `FUN_35ea(0x2000)` picks a second size
  (class 0xC or 0xE).

**As a first BBB memory test:** write the pattern to channel 1's buffer, read it back, and step until it wraps.
The wrap point should match the 9304's memory option. The read-back has its data in the upper byte.

### 3.3a First main-board session on the BBB (2026-11-14) [measured]
Rev C adapter in the 9304 in place of the CPU card, powered from the backplane (barrel jack unplugged).
- **Serial bus works:** 0x0140_4000 reads `c0` at both PP1 levels (the "930x" answer), 0x0140_5000 reads `00`.
  LINE toggles at mains frequency.
- **Buffer memory answers** at 0x0200_0000, 0x0240_0000, 0x0280_0000 and 0x02C0_0000, at both PP1 levels.
- **Silent:**
  - 0x0300_0000: the MCL404 DAC is on the 9304's CPU card, not on the main board;
  - 0x0310_0000 (expected to answer);
  - 0x0370_0000 (expected).
- **`_BWT1` is not driven properly.** On the scope it shows only noise at about 3 V, in phase with `_BAS`.
  `_BAS` pulses correctly. `_CCPU` follows PP1. `_DSACK` stayed high on 0x0300_0000. A plausible cause of the
  silent 0x0310_0000: PERSIL needs `_BWT1/2`, while buffer memory (CORNAC, its own `_DSACK1`) does not.
  [open] Check U24 and RN7.
- **Intermittent, probably a bad joint on the adapter:**
  - after the reflash, 0x02C0_0000 was silent for 890 s, then answered steadily from 15:08:45 to the end of the run
    (1.16 M of 4.3 M probes);
  - in one run `_BAS` did not pulse at all;
  - U24's supply was fine.

  [open] Find and reflow the joint.
- **When it answers:** `_BWT1` falls 50–60 ns after `_BAS`: one BCK (62.5 ns) minus the delay of U10, the extra buffer `_BAS` goes through. This is as U24 is designed.
  `_DSACK` follows at about 100 ns, i.e. `_BWT1` plus PERSIL's 16L8 delay.
- **After reflowing the joint:**
  - 0x0310_0000 answers, as do all buffer bases;
  - `t16` passes completely: 9304, class 0, 930x status, the 0x55AA write without BERR;
  - the channel 1 buffer wraps at +0x20000 bytes, i.e. 65,536 points;
  - buffer data reads in the 68k upper byte (`0b00 0d00 …`) now that the adapter swaps bytes.
- **Firmware bugs found:**
  - BA0F stayed set after the LC584 signature read (an odd 8-bit access), so every following 16-bit probe went
    out at an odd address and was ignored. Word accesses now clear BA0F.
  - 16-bit words arrive byte-swapped (docs/12 §3 correction). The adapter port now swaps them.
  - `m93xx_find_ccpu` probed only the DAC. It now falls back to the channel 4 buffer.
- **Write 0x55AA to 0x02D0_0000:**
  - the write ended in BERR, but the 68k upper byte was stored: it reads back as `aa`;
  - the class byte (68k low byte) reads `00`, so class 0 = 9304, as 6.7.0 expects;
  - the first 4 words at 0x0280_0000 and 0x02C0_0000 changed to `aa`.

  [open] Why the write BERRs while the data lands, and the address aliasing.
- **Buzzer works (2026-11-14):** it is a byte write to **0x0320_0006**, bit 2 (DD10).
  - Path: A439 74HCT273 Q2 → A426 → BZ400. `_SWREG` comes from RESINE, behind PERSIL `_SPER` → A20 `_SMST`.
  - 6.7.0 `FUN_000454c8` keeps the register at 0x60 (CAL mux = GND) and toggles bit 2. The power-on beep is
    100 ms, the error beep 400 ms.
  - Five 150 ms beeps were heard. `beep [ms|on|off]` in adaptertest.
  - This is the first main-board device driven by a write, which confirms that PERSIL decodes this block. The
    silent MCL404 (0x0300_0000) and PCD8584 (0x0308_0000) share PERSIL `_SADC` → PRISME (A9) `_SDAC`/`_SIIC`
    instead [open].
- **This main board predates the manual (2026-11-14):**
  - its chips are dated 1992, while the schematic is SCHEMA-9304A-3 rev A of 04-May-1994;
  - A51/A52 (the PCD8584 I2C/ProBus option) are not fitted, so 0x0308_0600 is silent, as 6.7.0 allows;
  - PERSIL is marked PERSIL_C;
  - **J1 C21 (`_CCPU`) is wired to PERSIL pin 19, a fixed 16L8 output**: the main board drives `_CCPU`, the
    reverse of what docs/14 inferred. The adapter drove C21 from U5 pin 13 (PP1) against it on every cycle.
    **That trace was cut on the adapter**, and PP1 now has no effect on the 9304.
    **Withdrawn (2026-11-17):** that beep was B21 (BA1 → RESINE pin 2). C21 is not connected on this board,
    and PERSIL_C pin 19 is `_SADC` (docs/chips/README.md §2.1).
    **Doubt (2026-11-16):** the CPU2 COPAIN drives C21 at all times (low only for CPU-space cycles), so PERSIL
    pin 19 is probably an input and C21 now floats. Check: C21 with the adapter fitted and the trace cut. If it
    floats, hold it high (PP1 = 1 through the restored trace, or a pull-up).
- **The DAC is write-only and works:**
  - 0x0300_00xx never acknowledges reads (6.7.0 never reads it), but writes are acknowledged; a write to
    0x0370_0000 gets BERR.
  - Toggling ch1 offset (0x0300_0000) between 0x7FFF and 0x4000 moves one step of the DAC703 (A24 pin 17)
    staircase, which the MCL404 refreshes continuously.
  - So the whole path works: PERSIL `_SADC` → PRISME `_SDAC` → A22 MCL404 → A24 DAC703 → S/H.
- **Uninitialised buffer contents:** random bytes in the 68k upper byte; the low byte floats.
- **Re-check after the C21 cut (2026-11-15):**
  - **Buffer memory, BA22:** reads now honour BA22. Unwritten cells in ch1 and ch2 hold different, stable data,
    and the same holds for ch3/ch4. Writes still do not:
    - one write, 8- or 16-bit, fills the aligned 4-word group in **both halves** of the pair's PSRAM;
    - the same group in the other pair's PSRAM becomes `ff` (written with its data bus undriven).

    Page 8-38 rules this out as design. A16 is DA22 straight to the PSRAM; `/W` (`_WBUF`) and `/G`
    (`_REBUF`) are shared by A206 and A203, and only CE (`_SBUF_AB`/`_SBUF_CD`) is separate. So there are
    either several write strobes per CPU write, or CE/`/W` stay active while the address changes. [open: scope
    A206 pins 29/22/2 and A203 pin 22]
  - **MTB411 (A425, 0x0330_0000):** every access gets `_DSACK`, and writes are taken, but every register reads
    `ff`.
    - This happens after replaying the autocal set-up (`b5cfc`, `a90f6`) and the first apply (`29eae`,
      `2b160`, MST412 defaults) byte by byte.
    - 6.7.0 reads +0x01 status, +0x0A/+0x0C, +0x14 and +0x1A/+0x1C, so the chip is not write-only.
    - Page 8-50: CS = `_SMTB`, R/W = DR_W, RESET = `_RESET`, DIO7..0 = DD15..8, DVCKI = BCK. TBCK comes
      from CK16 via A428; CK16/CK8 come from the 100 MHz oscillator through A412 (MC10H016), whose count enable
      follows the MTB's own FDEND (page 8-51).
    - **Solved 2026-11-15: read timing.** Scoped with a read loop:
      - `_SMTB` falls about 100 ns after `_BAS`; DR_W stays high.
      - DIO7 (A425 pin 16) and DD15 (A11 pin 9) carry the data together while `_SMTB` is low, then go to Z.
      - `_BAS` rises 10–20 ns before `_SMTB`.
      - So the chip drives the bus. The MTB411 puts its data out only well after PERSIL's `_DSACK`, and the
        adapter's WAIT read samples about 20–30 ns after `_DSACK`, which catches the DD pull-ups (`ff`).
    - With `ad rdfix <ns>` (reads without WAIT, sampled a fixed time into the GPMC cycle), sweeping
      `rb 3300000 30` 20 times per step:
      - 160–220 ns: all bytes wrong;
      - 240–300 ns: partly wrong (the BCK-synchronised `_BAS` start adds up to 62.5 ns of jitter);
      - 320–600 ns: stable, except one changing byte per read (+0x2E counts).
    - Read at 600 ns after `init9304`, the registers match what was written: +0 `08` (MODE), +2/3 `ff ff`,
      +4/5 `00 09`, +0x10..13 `00 00 00 01`, +0x28..2B `00 00 00 13` (FD 19), and +0x2C..2E `c0 11 7e`.
    - MMC reads at 0x0310 give the same values in both modes.
    - Scoped against J1 (2026-11-15): `_BWT1` at 54 ns after `_BAS`, `_DSACK0` about 5 ns later, `_SMTB` at
      about 70 ns. PERSIL acknowledges from `_BWT1` before the MTB411 is even selected. The original INTIME
      must assert `_BWT1` later than our U24 (1 BCK). **Not so (INTIME read out 2026-11-16):** it also asserts
      `_BWT1` 1 BCK after `_BAS`, but releases it at BCK 5 and then steps through other codes, which U24 never
      produces. The difference must be in which `_BWT` combination PERSIL uses for this block [open; PERSIL
      read-out would settle it].
    - Fixed-time reads cannot be the default: a silent address would end without the U12 time-out, so the
      `_BERR` probe needs WAIT.
    - **Firmware workaround (in use):** `m93xx_mtb_read()` reads MTB411 registers sampled 400 ns into the
      cycle (`bus_read8_fixed()`, the adapter's `read_fixed` port op), then restores the WAIT timing. Shell:
      `mtb [off [n]]`. After an `acq`, +0x08..0B, +0x10..13 and +0x1C..1F change (`00 03 1d c3`). [open: their
      meaning; the trigger position is likely among them]
    - **Hardware fix, not done:** J1 `_BWT1`/`_BWT2` from U24's 3rd/4th stage (RN7 out, pad 3 → 8, pad 4 → 7),
      `_DSACK` then at about 183 ns. Rev D makes the `_BWT` delay selectable (CTRL bits 14/15, select 2 = 3 BCK; docs/12).
  - **8-bit ports take byte writes only:** a 16-bit or 32-bit 68k store to an 8-bit port (MTB411, MST412) is
    split by dynamic bus sizing into byte cycles. The adapter does one cycle per access, so `wh` reaches only
    the even byte. Use `wb` for each byte, high byte first.

### 3.3 Still open (as in doc 15 §7)
- The register layout of the 0x0310_0000 control block: start/stop, status, pointers. That is needed for real
  acquisition, not for the first memory test.
- 0x02D0_0000 (written 0x55AA, low byte read) and the 0x0308_0000 option device.

## 4. Suggested first BBB tests on the 9304
1. **Clock and reset:** BCK 16 MHz running (the 9304's 74HCT4040 needs it continuously, doc 14), `_RESET`
   released.
2. **Probe sequence** of §3.1. Expect: 0x02C0_0000 and 0x0310_0000 answer, 0x0370_0000 silent, 0x02D0_0000 low
   byte 0, status `& 0xF0` = 0xC0.
3. **Buffer memory** of §3.2: pattern write/read on channel 1, data in D15..8, wrap point = memory option.
4. **Front panel:**
   1. send `81 5A 0D` and expect `5F 0C` back;
   2. poll `00 00` every 30–60 ms and expect `5E 07` every few seconds;
   3. press keys and turn knobs, decoding with §2.3. The codes are matrix positions (§2.5); a pass in a known
      order also settles the code formula.

   `tools/fp_capture` can check a capture of the BBB's own link against the original.
