# Front-end register, MFE409 control (serial devices 4–7)

Status: register reference, 2026-11-16; 937x section (§7) 2026-11-19. View: 6.7.0 and the BBB adapter on the
user's 9304; 8.2.2 and the adapter on the user's 9374 (class 9) for §7.
Tags: **[measured]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Function addresses are 6.7.0 ROM
offsets; `FUN_1xxxxxxx` names are 8.2.2. Protocol in serial_bus.md.

## 1. The hardware

- One 16-bit register per channel: two 74HC594 (ch A: A1005 = bits 15..8, A1008 = bits 7..0), strobes
  `_TRFE_A.._D` from A4 Y0..Y3 [schematic SCHEMA-9304A-3, FE channel A 8-23..8-25].
- It drives the relays (through ULN2003, bit = 1 = coil on), the MFE409 gain select (A1003), the ADC sense, the
  trigger pick-offs (DG403 A1006) and the bandwidth limit [schematic].
- **Cleared by `_RESET`: every input disconnected (amplifier on `VCAL_x`), attenuator in, AC, no 50 Ω** [schematic].
- The 9304 manual names: `_VCAL`, `_IN/20`, 2/5/10/20/50/100 mV, BWL, OF/10, DC, `_HZ` (docs/14) [schematic].
- Channels B–D (refs 2xxx/3xxx/4xxx) assumed to follow channel A [inferred].
- 9374: 24-bit frame for the HFE419 (docs/09 §3.3); not the same layout [schematic 9374]. See §7.

| Dev | Address | Strobe |
|---|---|---|
| 4 | 0x0141_0000 | `_TRFE_A` (ch1) |
| 5 | 0x0141_1000 | `_TRFE_B` (ch2) |
| 6 | 0x0141_2000 | `_TRFE_C` (ch3) |
| 7 | 0x0141_3000 | `_TRFE_D` (ch4) |

Access: write-only, 16 bits MSB first, then strobe and deselect. Reset value 0x0000.

## 2. Bits

| Bit | Net | Function, bit = 1 | Tag |
|---|---|---|---|
| 15 | `RECAL` → RL1000 | input connected. 0 = amplifier on `VCAL_A`, BNC on 1 MΩ to ground ("ground" coupling). ANDed in hardware with the channel's overload comparator | [schematic], [measured: clicks] |
| 14 | `REDIV10` → RL1002 | attenuator (950 k / 52.63 k, about ÷19) **out**; 0 = in | [schematic], [measured: 5 V/div ↔ 0.1 V/div] |
| 13..8 | `GA2mV` `GA5mV` `GA10mV` `GA20mV` `GA50mV` `GA100mV` | MFE409 gain, one-hot | [schematic] |
| 7 / 6 | `ADINV_A` / `_ADINV_A` | SP9750 ADC code inversion, complementary | [schematic]; bit 6 = channel sign inverted [read `3c348`], [measured 2026-11-16] |
| 5 | `BWL` | bandwidth limit (270 pF on `ADCIN_A`) | [schematic]; 6.7.0 sets it when `0x0041_7352` > 0 [read] |
| 4 | `OUTOMTR2` | pick-off to trigger comparator 2 = path A | [schematic], [read], [measured 2026-11-15] |
| 3 | `OUTOMTR1` | pick-off to trigger comparator 1 = path B | [schematic], [read] |
| 2 | (DG201 A1002) | offset `OF_A` through the ÷10 divider (2 and 5 mV ranges) | [schematic] |
| 1 | `REAC` → RL1003 | DC (shorts C1019); 0 = AC | [schematic], [measured] |
| 0 | `RE50` → RL1001 | **50 Ω** termination (2 × 100 Ω) | [schematic] |

- `BWLO_A` = NOR(bit 14, bit 0) adds 33 pF when both are 0 [schematic].
- Relay sense is read from the contacts as drawn; bits 14 and 12 agree with the firmware [inferred].

## 3. 6.7.0 word construction [read]

`3d380(range, coupling)` = ROM 0xF00BE[range] \| ROM 0xF00F6[coupling], then \| 0x20 with the bandwidth limit, \|
0x10 on the channel that is trigger source A, \| 0x08 on source B.

| Coupling (`VERT_COUPLING`, 0x0D382F) | 0 DC 50 Ω | 1 ground | 2 DC 1 MΩ | 3 ground | 4 AC 1 MΩ |
|---|---|---|---|---|---|
| bits | `8003` | `0002` | `8002` | `0002` | `8000` |

| Range (`FIXED_VERT_GAIN`) | 10 2 mV | 11 5 mV | 12 10 mV | 13 20 mV | 14 50 mV | 15 0.1 V | 16 0.2 V | 17 0.5 V | 18 1 V | 19 2 V | 20 5 V |
|---|---|---|---|---|---|---|---|---|---|---|---|
| bits | `6044` | `5044` | `4840` | `4480` | `4280` | `4180` | `0840` | `0480` | `0280` | `0180` | `0180` |

- Ranges with bit 6 (2, 5, 10 mV and 0.2 V) invert the channel; the trigger slope is swapped for them (`3c348`)
  [read]. The comparator sees the signal negated there [measured 2026-11-16].
- 5 V/div uses the same word as 2 V/div (`0180`); the difference must come from the gain DAC [read], [inferred].

### 3.1 The manual's table (9304 manual 4-5, 4.2.3.2) [schematic: manual text]

Bits 15..8 `_VCAL`, `_IN/20`, 2mV, 5mV, 10mV, 20mV, 50mV, 100mV; bits 7..0 `—`, `—`, BWL, –, –, OF/10, DC, `_HZ`
(`_HZ` 1 = 50 Ω). Bits 7, 6, 4, 3 are blank in the manual; the drawing has ADINV and the pick-offs there.

| Range | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV | 200 mV | 500 mV | 1 V | 2 V |
|---|---|---|---|---|---|---|---|---|---|---|
| manual OF/10 | 1 | 1 | 1 | 0 | 0 | 0 | 1 | 0 | 0 | 0 |
| manual `_IN/20` | 1 | 1 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 0 |
| manual gain cell | 2mV | 5mV | 10mV | 20mV | 50mV | 100mV | 10mV | 20mV | 50mV | 100mV |
| manual gain to ADC | +20 | +8 | +4 | −2 | −0.8 | −0.4 | +0.2 | −0.08 | −0.04 | −0.02 |
| 6.7.0 word | `6044` | `5044` | `4840` | `4480` | `4280` | `4180` | `0840` | `0480` | `0280` | `0180` |
| 6.7.0 OF/10 (bit 2) | 1 | 1 | **0** | 0 | 0 | 0 | **0** | 0 | 0 | 0 |

- Gain cells, `_IN/20` and the sign agree: the positive-gain ranges are exactly the ones with ADINV (bit 6)
  [schematic], [read].
- **OF/10 disagrees at 10 mV and 200 mV**: the manual sets it, 6.7.0's ROM table does not. Not measured [open].
  Our firmware follows 6.7.0.

## 4. Write rules: relay grading and sequencing [read `3b9b6`]

- Mask 0xC003 (bits 15, 14, 1, 0) counts as a relay change: grade 3. A change of bit 1, or of bits 15/14 with bit
  1 off: grade 5. The caller turns the grade into a settling wait (50000 counts; 150000 when the coupling changes,
  in the autocal) [read].
- Sequencing: if bits 0x8002 go from both set to both clear, the word is first sent with bit 1 still set, then
  `FUN_3070(3000)`, then the final word; the mirror for clear → set [read].
- The apply (`3bf5e` → `3c1e2`) writes each channel's FE word through `3b9b6`, then its gain/offset DACs [read].

## 5. Overload and 50 Ω

- Each channel has a thermal sensor (diode pair on the 50 Ω resistors against an ambient pair, LM339).
  `_OVFE_x` low **releases RL1000 by itself but not RL1001** (50 Ω) [schematic].
- So the firmware must clear bits 0 and 15: 6.7.0 `3d3a8` sets the channel to coupling 2 (DC 1 MΩ, `8002`) and
  re-applies (`3bf5e`), once per input, from the 30 ms poll `LAB_3d53a` (status_devices.md) [read].

## 6. Measured (2026-11-15)

- `fe all 5 gnd` (`0182`) then `fe all 5 dc` (`8182`): all input relays clicked, three times; per channel RL1000,
  RL1003, RL1002 each clicked; the bus trace shows `0182` then `8182` 19.5 ms apart (the 20 ms settle) [measured].
- Overload watch stayed at 0 over 9,390 polls [measured].
- DC 1 MΩ, 1 V/div with the 1 kHz 3 V square: 24 counts/div at mid-scale DACs [measured].

## 7. 937x (9374): the HFE419 word

Same devices and strobes (4–7, 0x0141_0000 + 0x1000·ch), but **24 bits**, MSB first, strobe after (8.2.2 mode
0x3a) [read `FUN_100200fa`]. Byte 1 = HFE419, byte 2 = relays, byte 3 = offset routing (docs/09 §3.3, manual 4-9).
8.2.2 keeps each word in the top three bytes of a 32-bit per-channel shadow at 0x1018b890, so the values in
docs/19 §2.9 are these bits × 0x100 [read].

### 7.1 Bits

| Bit | Name (`FE937_*`) | Function, bit = 1 | Tag |
|---|---|---|---|
| 23 | – | not used | [read: manual] |
| 22 | `ENC` | HFE419 output C on → S/H 2. ch1/ch2 (§7.2) | [read], [measured] |
| 21 | `ENB` | output B on → trigger comparator. Set on the trigger source only | [read], [measured: in the setup that triggers, docs/19 §2.22] |
| 20 | `ENA` | output A on → S/H 1. ch3/ch4 (§7.2) | [read], [measured] |
| 19, 18 | `G1`, `G0` | HFE419 gain: 00 ×2.5, 01 ×5, 1x ×12.5. Measured steps 1 : 1.91 : 4.79; 11 acts as 10. 8.2.2 factors {1, 2, 5} (ROM 0x1015f160) | [read], [measured §2.11] |
| 17, 16 | `BWL25`, `BWL200` (manual BWL1, BWL0) | bandwidth limit: 00 full, 01 200 MHz, 1x 25 MHz (the 4-4 text says 30/100 MHz) | [read: manual], [measured: §7.5] |
| 15 | `RSH` | one channel on two ADCs; 0 = direct to one | [read: manual]; not used [open] |
| 14, 13 | `:1LZ`, `:10LZ` | both set = 1 MΩ path; both 0 = "cal 50 Ω" (BNC cut off, §7.4) | [read], [measured] |
| 12, 11 | `:100HZ`, `:10HZ` | 1 MΩ attenuator: 10 = ÷1, 11 = ÷10, 01 = ÷100 | [read `FUN_1001f216`], [measured] |
| 10 | `DC` | DC coupling; 0 = AC | [read]; [measured: DC only] |
| 9 | `HZ` | 1 MΩ input | [read], [measured] |
| 8 | `LZ` | **50 Ω** termination. Never set without the overload watch (§7.4) | [read: manual] |
| 7..2 | – | not used | [read: manual] |
| 1 | `VOFF3` | offset DAC path and scale, below | [measured] |
| 0 | `:1VOFF` | offset attenuation off: offset DAC on its **high** table; 0 = low table | [read `FUN_1001fb38`], [measured] |

- **Attenuator coding.** 8.2.2's 1 MΩ list is {2 → ÷1, 3 → ÷10, 1 → ÷100} in (`:100HZ`, `:10HZ`) [read
  `FUN_1001f216`]. docs/09 §3.3 reads the manual text differently. With this coding ÷10 reads ten times ÷100, and
  after `vcal9374` ÷1 and ÷10 agree within 1.2 % on one level [measured docs/19 §2.11, §2.20].
- **Relay byte values in use:** ÷1 DC 0x76, ÷10 DC 0x7E, ÷100 DC 0x6E (AC: 0x04 less); cut off 0x0A. docs/19 §2.7
  first tried the manual's 4-9 row for "HiZ ÷10 DC", 0x5E (`:1LZ` only); 8.2.2 and our firmware set both LZ bits.
- **VOFF3 and `:1VOFF` act on the offset DAC (mcl404.md §3.1), not on the signal** [measured docs/19 §2.11]:
  - with the offset DACs at mid-scale, byte 3 = 00..03 changes nothing;
  - counts per offset-DAC code (×10⁻³; ch4, ÷10, G ×2.5, gain DAC 0x7FFF) for byte 3 = 00 / 01 / 02 / 03:
    5.89 / 11.64 / 8.32 / 16.56 (`:1VOFF` ×1.98, VOFF3 ×1.41) [measured §2.14];
  - with the BNC cut off (§7.4) the offset DAC reaches the amplifier **only with VOFF3** [measured §2.16].
  - The manual says VOFF3 0 = DC calibration (BNC disconnected), 1 = input coupling. Not so here: every range
    reads the BNC with VOFF3 = 0 [measured].
  - The matching EEPROM tables (VOFF1 direct 1 MΩ, VOFF2 1 MΩ to 50 Ω, VOFF3 direct 50 Ω, high/low each): docs/19
    §2.12, §2.15.

### 7.2 Output enables

- 8.2.2 `FUN_1001fb38`: **with more than 2 channels, ch1/ch2 get ENC (S/H 2) and ch3/ch4 get ENA (S/H 1)**; ENB is
  added on the trigger source [read docs/19 §2.9]. `m937x_fe_word()` gives ENA to every channel when 2 or fewer
  are fitted; no such board here [open].
- Each ADC window follows its own front end: byte 1 = 0 flattens only that channel [measured §2.11].
- The first signal reached the ADC with ENC on ch1/ch2 (0x40 7E xx) [measured §2.9].

### 7.3 8.2.2 word build [read]

- `FUN_1001fb38` builds the words from per-channel setting tables; `FUN_1001f82a` → `FUN_100200fa` sends them,
  then the gain and offset DACs (mcl404.md §5.1). The default word (0x1015f170) is 0.
- High-impedance input, in shadow units (docs/19 §2.9): HZ 0x20000, `:1LZ` + `:10LZ` 0x600000, attenuation
  (table & 3) << 19, DC per coupling, gain (table & 3) << 26, `:1VOFF` << 8; ENC 0x40000000 or ENA 0x10000000;
  ENB for the trigger source.
- `:1VOFF` holds the chosen offset range: 1 = high table, 0 = low (docs/19 §2.15).
- `FUN_100200fa` adds a settle delay when the relay byte changes; the apply hub waits 44 ms after a relay change
  (`FUN_1000cf88`) (docs/19 §2.7, §2.9).

### 7.4 Relays, the cut-off row, 50 Ω

- `FE937_RELAY_MASK` 0x00FF00 = the relay byte. A change there counts as a relay change for our waits.
- `FE937_RELAY_CUT` 0x000A00 (`:10HZ` + HZ, both LZ bits 0) = the manual's "HiZ, cal 50 Ω" row: **the BNC is cut
  off** (ch1 flat at 53.6) [measured §2.14]. It is the zero reference of `vcal9374` and,
  with VOFF3, the stimulus path of `tcal9374` (docs/19 §2.16, §2.23).
- **Relay settling:** 2 mV → 1 V/div read −19.5 counts at once and −0.2 after 0.2 s [measured §2.19].
- **50 Ω:** the manual says a thermal sensor on the termination forces `_OVL` low and the hardware drops the 50 Ω
  path (docs/09 §3.3) [read: manual]. There is no 937x overload watch yet, so LZ is never set [open] (docs/19 §3
  item 5).

### 7.5 Bandwidth limit

- The 25 MHz limit slows the CAL edge to about 4 samples at 4 ns per sample; with 200 MHz the edge is still one
  sample [measured §2.26].
- **Trigger coupling row.** With a limit on the source channel, the trigger coupling code comes from the second
  row of ROM 0x1015e4ac (TBWL: 08 / 0a / 0c for DC / AC / LF reject; HF reject 04 and HF 03 unchanged) [read
  `FUN_100128ee`]. That trigger filter adds 11 ns: trigger delay 30.6 ns (200 MHz) and 31.5 ns (25 MHz) against
  19.5 ns at full bandwidth [measured: ch2, DC, §2.26]. Other channels and couplings [open].
- `vcal9374` calibrates with the 25 MHz limit on (2 mV/div converges only then) and leaves the range at full
  bandwidth [measured §2.17].
- `bwl9374` sets the limit and `vert` keeps it (§8). The desktop app sends `bwl9374` when the limit changes; the
  wave port header carries `bwl` (docs/20 §2, §4).

### 7.6 Measured (2026-11-18/19, docs/19)

- G code per range, ch4 (§2.16): **G 2 (×12.5) at 2 mV/div, G 1 (×5) at 5 mV/div, G 0 (×2.5) from 10 mV/div to
  5 V/div**. Attenuator ÷1 for 2–50 mV, ÷10 for 0.1–0.5 V, ÷100 for 1–5 V/div. Gain DAC per range: §2.16 table.
- All 11 ranges calibrate on all four channels (§2.19); counts at the zero within 0.06 div on ch4 shorted (§2.18).
- Checked against a meter at 500 mV/div: gain within about 1–2 %, zero within about one count (§2.20).
- Edge trigger on ch2 with ENB in its word, checked on the CAL square (§2.22); ENB moved by `m937x_fe_write()`.

## 8. What our firmware does

9304 (16 bits):

- `M93_SER_FE(ch)`, bit names `FE_*` (`sw/model/model.h`); tables `fe_range[]`, `fe_coupling[]` = 6.7.0 ROM
  0xF00BE/0xF00F6 (`sw/model/m93xx_fe.c`).
- `m93xx_fe_word()`: 6.7.0's `3d380` without the pick-off and BWL bits.
- `m93xx_fe_write()`: 6.7.0's grading and sequencing, waits 10 ms between the two words, 20 ms after a relay
  change, 50 ms after an input/DC change. The durations are our choice: one `FUN_3070` count is not timed [inferred].
- **50 Ω is refused** (`-EPERM`) unless `allow_50ohm` is set, which needs the overload watch running (`fe 50 on`).
- `m93xx_overload_action()`: DC 1 MΩ (`8002` in the coupling bits), as 6.7.0.
- `m93xx_trig_edge()` sets bit 4 on the source channel only; `m93xx_vert_set()` keeps the pick-offs and BWL.
- `m93xx_fe_reset()`: shadows 0 after `_RESET`.
- Shell: `fe`, `fe raw <ch> <hex>`, `fe 50 on|off`.

937x (24 bits, `sw/model/m937x.c`, `m937x_vcal.c`, `m937x_tcal.c`):

- Bit names `FE937_*`, `FE937_RELAY_MASK` / `FE937_RELAY_CUT` (`sw/model/model.h`); shadow `r->fe24[ch]`, trigger
  source `r->tsrc937`.
- `m937x_fe_word(ch, nch, att, g, dc)`: 1 MΩ (HZ, `:1LZ`, `:10LZ`), the attenuator, the G code, DC or AC,
  `:1VOFF` = 1, VOFF3 = 0, ENC/ENA as 8.2.2. No BWL, no ENB, never LZ.
- `m937x_fe_write()`: 24 bits, strobe after. **Forces ENB on the trigger source (`r->tsrc937`) and clears it on the
  others, whatever the word says**, so `vert`, `vcal9374` and `bwl9374` keep the trigger path. No grading, no
  two-step sequencing, no wait: the callers wait.
- `m937x_vert_set()` (`vert <1..4|all> <V/div> [dc|ac] [offset div]`): the word for the range's attenuator and G
  code (`r->vcal_g937`), **keeping the BWL bits of the old word**, then the gain and offset DACs; 100 ms after a
  relay-byte change, else 5 ms. 1 MΩ only; refuses an uncalibrated range (`-ENODATA`).
- `m937x_bwl_set()` (`bwl9374 <1..4> <full|200m|25m>`): replaces the BWL bits. On the trigger source it also moves
  the coupling code to the matching row (HF stays HF) and re-applies the trigger (`m937x_trig_apply()`).
- `m937x_vcal_run()` (`vcal9374 [1..4|all] [V/div|all]`): the smallest G on the usable part of the gain curve,
  1 MΩ DC + BWL25 while measuring, the zero with `FE937_RELAY_CUT` + VOFF3; 50 ms after relay changes; the range
  left at full bandwidth. The G codes go to `r->vcal_g937` and are saved by `cal save` (`/sd/cal9374.bin`, "C937"
  version 2 with the threshold lines; version 1 still loads).
- `m937x_tcal_run()` (`tcal9374`): `FE937_RELAY_CUT` + VOFF3 as the level path, 100 ms after the switch; words
  restored.
- `m937x_init()` (`init9374`): all channels 1 MΩ DC ÷100, G ×2.5; no trigger source.
- Not done: LZ / 50 Ω and the overload watch, RSH (combined channels), AC checked against a signal [open].
