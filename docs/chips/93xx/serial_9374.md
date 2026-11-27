# Serial chains not on the 9304: devices 14, 20–24 (9374 and other 93xx classes)

Status: reference, 2026-11-19. View: 6.7.0 (all classes), 8.2.2 (class 9) and the 9374 schematic (docs/09);
measured on the user's 9374L (class 9) with the rev C adapter (docs/19).
Tags: **[measured <date>]**, **[read]**, **[schematic]** (9374 unless noted), **[inferred]**, **[open]**. Plain
hex function addresses are 6.7.0 ROM offsets; `FUN_`/`DAT_` names are 8.2.2's.

**On the 9304 none of these devices has hardware**: A4 Y6 (device 14 address) is not connected, and addresses
with BA15 = 1 (0x0141_8000..B000) disable A4 [schematic 9304]. 6.7.0 does not send them on class 0 [read].

| Dev | Address | 9374 strobe | Frame (6.7.0) | Frame on the 9374 (8.2.2, measured) | 6.7.0 classes | Tag |
|---|---|---|---|---|---|---|
| 14 | 0x0141_6000 | `_TRCAL` | 24 bits per byte: [index, data, common] | – (see 24) | flag `0x0041_86A6` bit 2 (9360 family) | [read], [schematic] |
| 20 | 0x0141_9000 | `_TRAD_AB` | 32 bits | 24 bits [address, value, pair byte] | 4-channel boards with the ADC delay DACs | [read], [schematic], [measured 2026-11-18] |
| 21 | 0x0141_A000 | `_TRAD_CD` | 32 bits | as 20 | as 20 (2-channel boards use 21 for ch1/2) | [read], [schematic], [measured 2026-11-18] |
| 22 | 0x0141_8000 | `_TRIB` | 16 bits | 16 bits | boards with class descriptor flag +0x0C (`0x0041_89B6` = 1) | [read], [schematic], [measured 2026-11-18] |
| 23 | 0x0141_B000 | `_TRIB_T` | 32 bits (4 bytes) | 32 bits | class 8 and the non-class-0 apply | [read], [schematic], [measured 2026-11-18] |
| 24 | 0x0141_6000 | `_TRCAL` | 8 bits | 8 bits | classes 8–10 (CAL DAC path) | [read], [measured 2026-11-18] |

## 1. Device 14 (0x0141_6000)

- Frame per register (`7d558` case 14): 24 bits = [register index, data byte, common byte] [read].
- `3b820(ch, 2 bytes)`: index from ROM 0xF0068 = 0, 4, 2, 6 (per channel), data from `0x0040_9B7C` + 12·ch, common
  byte `0x0041_8A2E` ("MWD mode register" in the class 7 screen) [read].
- Callers: `40de6` (apply, only with flag `0x0041_86A6` bit 2), the calibrations `acc06`, `ad804`, `b8f2a` [read];
  `33e5e` (class 7) [read].
- 6.7.0's class 7 screen prints "MWD DACs" (two bytes per channel) and "MWD mode register" [read `37bcc`].
- 9374: `_TRCAL` "calibration" [schematic]. On the 9374 the register takes the 8-bit frame of device 24, see §5
  [measured 2026-11-18]. The 24-bit frame was not tried there.

## 2. Devices 20/21, `_TRAD_AB` / `_TRAD_CD`

- 9374: SDWA → 74HC594 A503 → A502 → DAC8800 (octal 8-bit DAC, 3-bit address + 8-bit data); LD/RCK =
  `_TRAD_AB`. 27 bits per full update; the 594s drive DLY0..6 + HOLD for two ADCs (sample-clock delay), the DAC8800
  the OFS and GAIN of each ADC [schematic].
- 6.7.0 `3bbae(ch, 2 bytes)`: device 20 + ch/2 (21 + ch/2 on 2-channel boards), 4 bytes from `0x0041_8AB3` +
  4·(ch/2); a first byte of 8 updates byte +2 or +3 of the pair [read]. Screen names "ADC delays and matching
  DAC's", "8800 DAC's 4*(ioff, voff)" [read].

### 2.1 On the 9374 (docs/19 §2.8, §2.10, §2.12, §2.24)

- **8.2.2 frame** (`FUN_10020d9e`, `FUN_10020e4e`): 24 bits, **[DAC8800 address][value][pair byte]**, MSB first,
  strobe after [read]. Trims written this way change the ADC levels [measured 2026-11-18]. How the 24 bits split
  against the drawing's 27 [open].
- **Addresses** per channel index i (0..3, plus 4..7 for the second ADC) [read]:
  - type 0 = **gain** = (i&1)·2 + (i>3); type 1 = **offset** = type 0 + 4. So ch1/ch3 use 0 and 4, ch2/ch4 2 and 6;
    ch1/2 on device 20, ch3/4 on device 21.
  - type 2 = (i&3)·2 + (i>3) + 8. Addresses of 8 and up go as 16-bit [address][value] frames to 0x0140_B000,
    which docs/09 lists as not connected on the 9374-31. Not written by our firmware.
  - 7-entry tables default to 0x80 [read].
- **Pair byte:** 8.2.2 starts it at 0x51 (A/B) and 0xd1 (C/D) (`FUN_10010740`) and later sets option bits
  (`FUN_100109c8`) [read]. **0xd1 stops every acquisition** ("not ready"): its bit 7 halts channel C's MDX416,
  whose DCK clocks the time base. **0x51 on both pairs works** [measured 2026-11-18].
- **`_RESET` clears the trims** (A502/A503 RCLR/SRCLR, DAC8800 CLR, sheet 33) [schematic]. They must be reloaded
  after every `_RESET` [measured 2026-11-18].
- **Trims come from the calibration EEPROM, per clock rate.** Each channel block (0x34 + 0x120·ch) starts with
  3 × {u16 clock period in ps, u8 gain trim (type 0), u8 offset trim (type 1)} for 2000, 2500 and 5000 ps
  (500, 400, 200 MHz). The user's values are in docs/19 §2.8 [read 2026-11-18].
- **Per rate** [measured 2026-11-18, docs/19 §2.24]:
  - 500 MHz with the 2000 ps trims: the reference (the vertical calibration is done here);
  - 400 MHz with the 2500 ps trims reads like 500 MHz (CAL square −0.5 … 26.2 counts at every rate);
  - 200 MHz with the 5000 ps trims gives no acquisition ("not ready"); with the 500 MHz trims it reads ×0.8 and
    6 counts low. Which pair-byte bits 8.2.2 sets per rate is not traced [open].

## 3. Device 22, `_TRIB` (0x0141_8000)

- 9374 bits: `15..11 — | 10 SECK500 | 9 EN_1G | 8 SEXTREF | 7 DISFD | 6 _SF200 | 5 SF500 | 4 SF400 | 3..0 DIV3..0`
  [schematic, docs/09 §3.5].
- 6.7.0 `39a0a` (shadow `0x0041_8628`), reached from `39590` (via `3ac7a`), `39688` (via `3aa4a`) and `39f4a`
  (via `29eae`), each only when `0x0041_89B6` = 1; also from `3972c` and `39dda` [read]:
  - bits 3..0 = 16 − divider (divider halved when > 16, then bit 7 cleared; bit 7 set when ≤ 16);
  - bits 6..4 from a per-mode table, or forced 0x10 / 0x50 by the clock source;
  - bit 8 set when `0x0041_861A` = 1 or `0x0041_89EF` = 1;
  - high byte from a table at `0x0040_97C6`;
  - 3000-count wait when the PLL bits change;
  - `_SWREG` bit 1 (SEXTCK) is written cleared around it.
- 8.2.2 `FUN_1000d0fc` (the top 16 bits of `DAT_1018ac38`): PLL select from the base period (5 ns → 0x10,
  2.5 ns → 0x50, otherwise 0x60); DIV = 16 − n, n the ratio to the base (≤ 16, else its largest even divisor);
  DISFD when no further division is left, the MTB411 FD gets the rest; EN_1G only when channels are combined
  [read, docs/19 §2.24].

### 3.1 Decode on the 9374 [measured 2026-11-18, docs/19 §2.10, §2.24]

| Bits | Name | Use | Tag |
|---|---|---|---|
| 10 | SECK500 | not tried | [open] |
| 9 | EN_1G | no change at 4 ns with one channel per ADC; 8.2.2 sets it only with combined channels | [measured], [read] |
| 8 | SEXTREF | not tried; 6.7.0's bit 8 [inferred] | [open] |
| 7 | DISFD | 1: sample = 2n / f_PLL, the MTB411 FD ignored | [measured] |
| 6..4 | PLL select | 0x60 = 500 MHz (SF500 \| `_SF200`), 0x50 = 400 MHz (SF400 \| `_SF200`), 0x10 = 200 MHz (SF400, 400 / 2) | [read], [measured] |
| 3..0 | DIV | n = 16 − DIV | [measured] |

- **With the MTB411 fine divider:** FD clock = **4n / f_PLL**, sample = FD clock × (FD + 1). FD clocks of 16,
  20, 30, 32, 40, 50, 56, 80 and 90 ns work. **500 MHz with n = 3 counts a 12 ns clock** (fd 1 → 24 ns, fd 2 →
  36 ns), so n = 3 is not used at 500 MHz.
- **With DISFD, or n = 1:** sample = **2n / f_PLL**. Measured: 500 MHz 4, 8, 12, 20, 36, 64 ns; 400 MHz 5, 10,
  80 ns.
- **Fastest rate: 4 ns = 250 MS/s per channel**, one channel per ADC (the 25 ns CAL pulse is 7 samples wide at
  4 ns, 6 at 5 ns, 4 at 8 ns). Faster rates presumably need combined channels (EN_1G, `FE937_RSH`) [open].
- **PLL settle:** after a write that changes the PLL bits, the first acquisition is off. The firmware waits 0.5 s
  (docs/19 §2.10 measured after 0.5 s and one dummy acquisition).

| PLL bits | f_PLL | base period | `_TRAD` trims | Use |
|---|---|---|---|---|
| 0x60 | 500 MHz | 2 ns | 2000 ps entry | DISFD 4 … 64 ns; fine divider except n = 3; `init9374` 0x006B (n = 5, 40 ns FD clock) |
| 0x50 | 400 MHz | 2.5 ns | 2500 ps entry | DISFD 5, 10, 80 ns; fine divider when 500 MHz has no FD clock that divides the period |
| 0x10 | 200 MHz | 5 ns | 5000 ps entry | **not used**: no acquisition with its trims (§2.1) |

- `tb9374` was checked at 23 periods from 4 ns to 100 µs: all measure exact (90 ns: 89.99 ns), with the same
  levels [measured 2026-11-18].

## 4. Device 23, `_TRIB_T` (0x0141_B000)

- 9374: two 74HC594 on −5.2 V logic; MSB first: `15 STRCKL | 14 INVCH | 13 SCH2 | 12 SCH1 | 11 SCH0 | 10 SVAL1 |
  9 SVAL0 | 8 SPAT | 7 INVPAT | 6 ST1 | 5 ST0 | 4 STCT | 3 STCD | 2 STCC | 1 STCB | 0 STCA` [schematic, order
  inferred from the chain].
- **6.7.0 sends 4 bytes (32 bits)** (`3bddc`), from the apply `3c2e2` (not class 0), the calibrations `a6b30`,
  `a7022` (class 8: source in bits 13..11 of `0x0040_B6D6`), `a9cea`, `aec08`, `aef1c` [read].
  Screen names "Trigger select", "pattern control", "Input select" (class 7) [read].
- **8.2.2 also sends 32 bits** (`FUN_100123e2`, `FUN_10012136`); docs/09's 16 bits are the low half, shifted
  last [read]. The first 16 bits fall out of the chain [inferred].
- **Single-source edge, class 9, 4 channels** (`FUN_10012d9a`): **`_TRIB_T` = (source & 7) << 11 | 0x60**, source
  0..3 = ch1..4; EXT = 0x2060 [read]. On the drawing: SCH2..0 = source, ST1 and ST0 set [inferred].
- 0x0000_0860 selects ch2 [measured 2026-11-18, docs/19 §2.22]. `tcal9374` found trigger switch points on all four
  channels with this word [measured 2026-11-18, docs/19 §2.23]. EXT (0x2060) is not tried (shelved).
- Coupling, TV word and thresholds: trigger_register.md §7.

## 5. Device 24 (0x0141_6000, 1 byte): `_TRCAL` on the 9374

- `3bcf4` (class 8, or 9/10 with `0x0040_9BEE`): `0x0041_8AA6`, 1 byte, before the CAL DAC write [read].
- `bb57c`, `a91d4` (class 8: `0x0043_C650`) [read].
- Same address as device 14: the strobe is `_TRCAL` on the 9374 [schematic].
- 8.2.2 keeps `_TRCAL` in the top byte of `DAT_1018add4` and sets bits 0..1 at start-up; bit 1 from a mode
  (`DAT_1017abdc == 2`) [read].
- **The 9374 takes this 8-bit frame** [measured 2026-11-18, docs/19 §2.13]:
  - **bit 0 = 0** (after `_RESET`, and with 0x00 or 0x02) injects a 63 µs square into ch2 and ch3. Its amplitude
    does not follow the attenuator, so it enters between the attenuator and the gain stage [inferred];
  - **bit 0 = 1** removes it (ch2 48..50, ch3 43..45 counts, inputs open);
  - 0x02 alone does not remove it; what bit 1 does [open].
- Whether the 9360 family (device 14's 24-bit frame) has other hardware here [open].

## 6. What our firmware does

Definitions in `sw/model/model.h`: `M93_SER_TRCAL` / `TRCAL_NORMAL` (0x01), `M93_SER_TRAD_AB/CD` /
`TRAD_PAIR_INIT` (0x51), `CAL937_*` (EEPROM offsets), `M93_SER_TRIB` / `TRIB_PLL500/400/200`, `TRIB_DISFD`,
`TRIB_DIV(n)`, `M93_SER_TRIBT` / `TRIBT937_CH(src)`. Code in `sw/model/m937x.c` and `m937x_tcal.c`; shell in
`sw/app/adaptertest/init.c`.

| Function | Shell | Devices | What it does |
|---|---|---|---|
| `m937x_init()` | `init9374` | 24, 22, 20/21 | `_TRCAL` = 0x01; MTB411 mode 0x08 and MST412 row 0; `_TRIB` = 0x006B; trims from the 2000 ps entries; EEPROM tables; 0.5 s settle |
| `m937x_trims_load(rate_ps)` | (`init9374`, `tb9374`) | 20/21 | gain (type 0) and offset (type 1) trim per channel from the EEPROM entry for `rate_ps`, pair byte 0x51 |
| `m937x_trib_write()` | – | 22 | writes `_TRIB`; sets `fd_clk_ns` (4n / f_PLL, or 2n / f_PLL with DISFD or n = 1) for `m93xx_sample_ns()` |
| `m937x_timebase_pick()`, `m937x_timebase()` | `tb9374 <period>` | 22, 20/21 | DISFD when 2n / f_PLL is the period (500 MHz first, then 400); else the fine divider on the largest FD clock that divides the period (500 MHz first, not n = 3); trims reloaded on a PLL change; 0.5 s wait |
| `m937x_trig_words()`, `m937x_trig_apply()`, `m937x_trig_edge()` | `trig9374` | 23 (and 8, 10) | `_TRIB_T` = `TRIBT937_CH(src)` with the coupling bytes and the TV word |
| `m937x_bwl_set()` | `bwl9374 <ch> full\|200m\|25m` | 23 (and 8) | front-end limit; on the trigger source the coupling row and a re-apply |
| `m937x_tcal_run()` | `tcal9374 [ch\|all] [V/div] [settle ms]` | 23 | threshold lines with the trigger as the detector, on each source in turn |
| `bus_serial()` | `ser dev nbits [hex] [flags]`, `iic` | any | raw frames; raw EEPROM reads |

Not done: device 14's 24-bit frame; `_TRAD` type 2 (0x0140_B000); the pair-byte option bits (`FUN_100109c8`);
EN_1G, SEXTREF and SECK500; the 200 MHz PLL; `_TRIB_T` for EXT (0x2060, shelved, docs/19 §3); classes 8 and 10
are not tested.
