# Front end — HFE444 / HFE428 hybrid (MFE437), strobes `_TRFE_A.._D`

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**, **[measured]**.

## 1. The parts

- **HFE444** "HYBRID DSO FRONT END 1GHZ", 4 per board [manual: parts list]. Amplitude normalisation, fine
  gain, 25/200 MHz BWL [manual §4.2.2].
- The 9615-3 front-end sheets draw the hybrid as **HFE428** (A1007), first device of the serial chain
  [schematic, docs/05 §2.2]. The manual uses both names.
- **MFE437**: listed in docs/00 as part of the front end. No register, pin or text of it was found in the
  manual text, the parts list or the firmware [open]. It is probably the monolithic die inside the hybrid,
  like MSH437 inside HAM435 [inferred]. Nothing in software addresses it separately.
- Discrete parts per channel: relays RL1000..RL1006, 74HC594 ×2 (A1010, A1011), ULN2003 drivers, MAX549
  overload DAC (A1009, max549.md) [schematic].
- 93xx counterparts: HFE419 (9374), MFE409 (9304/9314) — `93xx_counterparts.md`.

## 2. Addresses and board types

| Item | Value | Tag |
|---|---|---|
| Strobe | `_TRFE_A.._D` = 0x3441_0000 + ch·0x1000 (getter `hw_ser_TRFE_ch` bff80) | [read][schematic] |
| Decode | 74HCT138 A6503, A = BA12..14, E1 = `_STRA`, /E2 = BA15, E3 = BA16 | [schematic] |
| Access | write only, flags 0x3A (data on +0x100, strobe +0x200, end 0x3440_F000) | [read] |

The firmware builds a different front-end object per board type (`Channel_ctor` 0x97fac) [read]:

| Board type (EEPROM) | Object | Frame | Range table |
|---|---|---|---|
| 1 = 9614-3, 3 = 9616-3 | `FUN_00095450` → `FeChannelOld_ctor` 94b34 | **24 bit** (`FeChainOld_write24` 94c5c) | 0x95964, 1 table (`94920`) |
| 2 = 9615-3 | `FeChannel9615_ctor` 9693c → `9648c` | **40 bit** (`FeChain_write40` 96604) | 0x97C1C (50 Ω) / 0x97BF4 (1 MΩ) (`9682c`) |

**The user's LC584 has a 9614-3 board** [measured: docs/02 §3]. So it uses the **24-bit** frame (§3).
The S9615-3 schematic we have matches the 40-bit frame (§4). The 9614-3 schematic is not available [open].

Note: the function at 0x94920 is named `FeRangeTable9615_ctor` in the decompile, and docs/03 §3.5 says table
0x95964 is the 9615 one. The code says the opposite: `989dc` uses `9682c` for type 2 and 0x94920 / 0x95964
for every other type [read].

## 3. 24-bit frame (9614-3 / 9616-3) [read: 94b34, 94c5c, 94e70, 94cd8, 94fa0, 95288]

Two register objects per channel:

| Object | Name | Width | Class |
|---|---|---|---|
| `94e70` | `FE ctrl<ch>` | 20 | write reg, vtable 0x959ec; hw write → 94c5c |
| `94cd8` | `TFE output<ch>` | 4 | write reg, vtable 0x959a4; hw write → 94c5c |

Frame: `word = (ctrl_left >> 4) | out_left`, top 24 bits shifted MSB first = **[out3..0][ctrl19..0]**.
The request (or manual-override) values are sent, not the "loaded" copy [read].

### 3.1 Bit map

Frame bit = position in the 24-bit word (23 = first bit sent). Names in the last column come from the 9374
HFE419 register, which has the same layout (docs/09 §3.3) [inferred]; the code columns are [read].

| Frame bit | Field | Set from (FE state, `94fa0`) | Values | 9374 name [inferred] |
|---|---|---|---|---|
| 23 | out3 | never set | 0 | – |
| 22 | out2 | routing mode bit 1 (`956a0` → `94df0`) | | ENC (S/H 2 output) |
| 21 | out1 | trigger pick-off (`95604` → `94ddc`, vt slot of 9615 `96e8c`) | 1 = channel used as trigger source | ENB (comparator output) |
| 20 | out0 | routing mode bit 0 (`956a0` → `94dc8`) | | ENA (S/H 1 output) |
| 19:18 | ctrl19:18 | gain step +0x1C, table 0x95A48 | x1 = 00, x2 = 01, x5 = 10 | G1 G0 |
| 17:16 | ctrl17:16 | BWL +0x1A, table 0x95A38 | full = 00, 200 MHz = 01, 25 MHz = 10 | BWL1 BWL0 |
| 15 | ctrl15 | not set | 0 | RSH |
| 14:13 | ctrl14:13 | 50 Ω attenuator index +0x18, table 0x95A4E | ÷1 = 10, ÷10 = 01, 1 MΩ mode (index 4) = 11, index 2/3 = 00 | :1LZ :10LZ |
| 12:11 | ctrl12:11 | 1 MΩ attenuator index +0x19, table 0x95A5A | ÷1 = 10, ÷10 = 11, ÷100 = 01 | :100HZ :10HZ |
| 10 | ctrl10 | coupling +0x1B, table 0x95A42 | GND = 1, AC = 0, DC = 1 | DC |
| 9 | ctrl9 | (+8 == 0) | 1 in 1 MΩ mode | HZ |
| 8 | ctrl8 | impedance +0, table 0x95A3E | 1 in 50 Ω mode | LZ |
| 7:3 | ctrl7:3 | not set | 0 | – |
| 2 | ctrl2 | transient bit in the relay sequence (§3.2) | | – [open] |
| 1 | ctrl1 | (+4 != 0) = 1 MΩ amplifier clamped (50 Ω or GND) | | VOFF3? [open] |
| 0 | ctrl0 | offset range +0x29, table 0x95A34 | 1 = `_Offset_Div` (low range) | :1VOFF [inferred] |

FE state fields (`FeState_selectRange` 98c24, `FeState_clamp1M` 98d00, `FeState_normal` 98e24) [read]:
+0 impedance (0 = 50 Ω), +4 clamp, +8 = 1 in 50 Ω, +0x18 50 Ω attenuator index (4 in 1 MΩ mode),
+0x19 1 MΩ attenuator index, +0x1A BWL, +0x1B coupling (0 GND, 1 AC, 2 DC), +0x1C gain step, +0x29 offset range.

Routing mode → out0/out2 [read: `956a0`]: 0 → none, 1 → out0, 2 → out2, 3 → both.

### 3.2 Relay sequencing (pre-write hook `95288`) [read]

- Clamp turning on (ctrl1 0 → 1):
  1. write the new word with ctrl2 = ctrl1 = 0;
  2. wait 5000 (0x160 units, µs);
  3. write with ctrl2 = 1; wait 1;
  4. commit the final word with ctrl1 = 1.
- Clamp turning off (ctrl1 1 → 0):
  1. write the old word with ctrl2 = 1, ctrl1 = 0, ctrl12:11 = 01; wait 1000;
  2. write again with ctrl2 = 0; wait 1000;
  3. commit the final word with ctrl2 = 0.
- Settle times (`9512c`): any change of ctrl14:13, 12:11, 10, 9, 8 adds `DAT_00308eb4`; a change of
  ctrl10 adds `DAT_00308eb8` (and `…ebc` on DC → AC) [read].

### 3.3 9614 range table 0x95964 (V/div at the BNC) [read]

| V/div below | Gain step | Offset range | Attenuator index |
|---|---|---|---|
| 5 mV | x5 | low | 0 (÷1) |
| 10 mV | x2 | high | 0 |
| 100 mV | x1 | high | 0 |
| 0.999 V | x1 | high | 1 (÷10) |
| 10 V | x1 | high | 2 (÷100, 1 MΩ only) |

Nominal attenuator factors 0x9598C: 1, 10, 100; replaced by EEPROM values "50Ω/10", "1MΩ/10", "1MΩ/100"
(record "9614-3 A..D", pcd8584_eeprom.md) [read].

## 4. 40-bit frame (9615-3) [read: `9648c`, `96604`; schematic sheets 20–22; docs/05 §2.2]

Three register objects per channel: `TFE overload<ch>` (20 bit, `95c04`), `FE ctrl<ch>` (16 bit, `95fac`),
`FE output<ch>` (4 bit, `96354`). Each change resends the whole frame.

| Byte sent | Content | Device |
|---|---|---|
| B0 | ovl[15:8] | MAX549 control byte |
| B1 | ovl[7:0] | MAX549 data byte |
| B2 | rev(ctl[3:0] << 4 \| ovl[19:16]) | A1011 74HC594 |
| B3 | rev(ctl[11:4]) | A1010 74HC594 → ULN2003 relays |
| B4 | rev(ctl[15:12] << 4 \| out[3:0]) | A1007 HFE428 |

`rev()` reverses the bit order of a byte (`bitrev8` 1f39c4). Chain: SDWA → HFE428 → A1010 → A1011 → MAX549;
all latched by `_TRFE_x` [schematic].

### 4.1 FE ctrl (16 bit) and FE output (4 bit)

| Bit | Device pin / net | Firmware use (`970ec`) | Tag |
|---|---|---|---|
| ctl15:14 | HFE428 BWL | full = 00, 200 MHz = 10b, 20/25/30 MHz = 01b (`Fe9615_setBwl` 95e24, table 0x308EC0) | [read] |
| ctl13:12 | HFE428 gain step | x1 = 00, x2 = 10b, x5 = 01b (`Fe9615_setGainStep` 95e48) | [read] |
| ctl11 | A1010 QA `NOT_IN_REL_1M` | 1 in 50 Ω | [read][schematic] |
| ctl10 | A1010 QB `IN_REL_50` | 1 in 50 Ω | [read][schematic] |
| ctl9 | A1010 QC `ATT_50` | 50 Ω: ÷10; 1 MΩ: always 1 | [read][schematic] |
| ctl8 | A1010 QD `OUT_REL_50` | 50 Ω: 1 unless disconnect; 1 MΩ: 0 | [read][schematic] |
| ctl7 | A1010 QE `NOT_CLAMP_1M` | 0 = HiZ amp clamped | [read][schematic] |
| ctl6 | A1010 QF `NOT_AC_1M` | 0 = AC | [read][schematic] |
| ctl5 | A1010 QG `NOT_ATT_1M` | 0 = ÷20 in | [read][schematic] |
| ctl4 | A1010 QH `_Offset_Div` | 1 = low offset range (`Fe9615_setOffsetDiv` 95f98) | [read][schematic] |
| ctl3 | A1011 QA `_LoZn_HiZp` | 1 = HiZ path drives the HFE | [read][schematic] |
| ctl2..0 | A1011 QB..QD | always 0 | [read]; function [open] |
| out3, out1 | HFE428 output routing to the HSY switchyard | mode bit 0 → out3, bit 1 → out1 (`96f28`) | [read] |
| out2 | HFE428 trigger pick-off | 1 = trigger source (`96e8c`) | [read] |
| out0 | – | 0 | [open] |

The overload field (ovl19..0) is in max549.md.

Settling on the 9615 path: `97448` sets the offset-DAC settle delay to |Δcode|·factor, factor 1 / 100 / 200
for clamped / DC / AC [read: docs/05 §2.8]. A relay-ordering sequence like §3.2 was not traced for this
path [open].

## 5. Analog controls of the channel

- FE gain and FE offset are precision-DAC channels (precision_dac.md), not part of these frames [read].
- Write order per channel (9615, `97048`): settle adjust → gain DAC → offset DAC → FE ctrl → FE output →
  TFE overload [read].

## 6. Overload status

- `_OVFE_A..E` (50 Ω thermal trip) are latched on the board and summed into OVFEOR (0x3440_0000) and the
  '165 word SDROV (strap_status_165.md) [schematic][read].
- The 30 ms poll `probe_wd_poll` d6b60 switches an overloaded channel to DC 1 MΩ (`Overload_channel_trip`
  d6cdc) [read].

## 7. Open questions

- 9614-3 schematic: confirm the 24-bit bit map and the meaning of ctrl1/ctrl2 [open].
- MFE437 identity [open].
- UI coupling enum → HA index (D50/GND/D1M/A1M, docs/05 Q3) [open].
