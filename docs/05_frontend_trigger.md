# 05 — Vertical front-end and trigger system

Scope: how the LC584 firmware sets up the analog front end (channels A–D), the external trigger input, the
trigger comparators (HTR420), the TV trigger and the MST429A smart-trigger ASIC. This is what a
replacement SoC has to reproduce. Every claim gives the function address it comes from. **[guess]** marks
an interpretation I could not confirm in code or on the schematic.

Sources: `extracted/main_decompiled.c`, `main_listing.asm`, the raw image, the S9615-3 schematic pages
(FE trigger 1/4–3/4 = sheets 10–12, FE control A&B = sheet 7, front-end channel A 1/4–3/4 = sheets 20–22)
and the LC684 service manual §4.2. Helper scripts are in `scratch/trig/` (`fn.sh` decompile one function,
`dis.py` capstone disassembly, `w.py` dump words, `dactab.py`, `modes.py`).

The firmware supports three acquisition-board types (board ID read in `FUN_0008b30c`):
1 = 9614-3, **2 = 9615-3**, 3 = 9616-3. The front-end class it builds depends on the type
(`FUN_00097fac`). This document covers the **9615 path** (`FUN_0009693c`) in detail, because the
schematics we have are for the 9615-3 board. The 9614/9616 path (`FUN_00095450`, `FUN_00094b34`) is only
summarised in §2.9. *Open question: which board is fitted in our LC584.*

---------------------------------------------------------------------------------------------------

## 1. Low-level access: the bit-serial bus (`FUN_00192b50`)

Almost every front-end and trigger control is a bit-serial shift register on the acquisition board.
The firmware has a single driver for all of them:

`int FUN_00192b50(u8 *base, char mode, u32 flags, u8 *buf, int nbits)`

| mode | meaning | per-bit access |
|---|---|---|
| 0 | read | `dummy write 0x34800000`; `bit = base[0x100] >> 7` (MSB first) |
| 1 | write | `dummy write 0x34800000`; `base[0x100] = byte` (hardware takes bit 7), then `byte <<= 1` |
| 2 | exchange | `base[0x000] = byte` (write bit 7), `bit = base[0x100] >> 7` |

| flag | action |
|---|---|
| 0x01 | before the transfer: access `base+0x200` (device strobe/select) |
| 0x02 | after the transfer: access `base+0x200` (latch strobe, e.g. 74HC594 RCK, DAC `_LD`) |
| 0x04 | before: access `0x3440F000` |
| 0x08 | after: access `0x3440F000` |
| 0x10 | take a lock and mask interrupts (`func_0x3a0(0x34)`) |
| 0x20 | release the lock and restore interrupts |

Bytes are shifted **MSB first**. `nbits` may be odd; the final partial byte uses its top bits.
Typical calls:
- **Write register**: `mode 1, flags 0x3A`. This is lock, N data bits, strobe `base+0x200`, strobe
  `0x3440F000`, unlock.
- **Read status bit/word**: `mode 0, flags 0x39`. This is lock, strobe `base+0x200`, N bits,
  strobe `0x3440F000`, unlock.

`0x34800000` is written before every bit. It is probably a bus-sync or wait write on the CPU board
**[guess]**.

**Register-object framework.** Each serial "field" is a C++ object built on base class
`FUN_000f8e60`:
- `+8` width, `+0xC` shift = 32−width, `+0x10` mask.
- `+0x14` new value and `+0x18` alternate value, both left-aligned to bit 31.
- `+0x1C` last value written.

`FUN_000f92f4(obj, v)` sets the new value. `FUN_000f92d4(obj)` reads back the written value. The update
method `FUN_000f97e8` (vtable +0x3C) works like this:
1. Compare the new value with `+0x1C`.
2. If it changed (or a write is forced), call vtable +0x2C (the pre-write or settling hook).
3. Copy the new value into `+0x1C`.
4. Call vtable +0x44, the **chip-specific send routine**. It packs all fields of that chip into one
   frame and calls `FUN_00192b50`.

Writes are therefore cached: a frame goes out only when a field value actually changes.

---------------------------------------------------------------------------------------------------

## 2. Vertical front end (per channel, 9615-3)

### 2.1 Object tree

```
FUN_000c84e0  HA channel collection (0x1a0 B), 4x FUN_00097fac channel
 FUN_00097fac  channel (ch, boardType)
   [1] FUN_0009693c  FE9615 hardware (vtable 0x97abc)
         [5] FE gain DAC   (FUN_000acb30 + FUN_0009230c table "FE gain X")
         [6] FE offset DAC (FUN_000acb30 + FUN_00092388 table "FE offset X")
         [7] FUN_0009648c  serial chip @ 0x3441_0000 + ch*0x1000  (_TRFE_A.._TRFE_D)
               [0] "TFE overload" field 20 bit  (FUN_00095c04)
               [1] "FE ctrl"      field 16 bit  (FUN_00095fac)
               [2] "FE output"    field  4 bit  (FUN_00096354)
               send = FUN_00096604 (40-bit frame)
         [8] "Ser OVFEOR fe9615" 1-bit read of 0x3440_0000 (FUN_000faa48)
         relay-actuation counters (+0x30..+0x50), settling-time factors
   [2]/[3] FUN_00096720 attenuator tables (50 Ω: 2 entries, 1 MΩ: 6 entries)
   [4] FUN_0009a13c gain models "50Ohm"/"1MOhm", each with 3 gain steps x1/x2/x5
   [5] FUN_0009a574 offset models "Voff2"/"Voff1", each with low/high ranges
   [6] FUN_00098d58 normal-mode FE state;  [7..10] FUN_0009904c calibration-mode states
```

### 2.2 Serial frame for one channel (40 bits, `FUN_00096604`)

Field values (bit 0 = LSB):
- `ovl[19:0]`: "TFE overload".
- `ctl[15:0]`: "FE ctrl".
- `out[3:0]`: "FE output".

Bytes as sent (each MSB first). `rev()` reverses the bit order within a byte (`FUN_001f39c4`):

| byte | content | goes to (end of daisy chain first) |
|---|---|---|
| B0 | `ovl[15:8]` | A1009 **MAX549** dual 8-bit DAC, control byte |
| B1 | `ovl[7:0]` | MAX549 data byte |
| B2 | `rev(ctl[3:0]<<4 \| ovl[19:16])` | A1011 74HC594 |
| B3 | `rev(ctl[11:4])` | A1010 74HC594 → ULN2003 relay drivers |
| B4 | `rev(ctl[15:12]<<4 \| out[3:0])` | A1007 **HFE428** (first device on the chain) |

Chain on the schematic (sheet 21/22): `SDWA → HFE428 DIN → DOUT(DIN2) → A1010 SER → QH' → A1011 SER →
QH' → MAX549 DIN`. All devices are latched by `_TRFE_x` (= `base+0x200` strobe).

The schematic confirms the resulting bit-to-output map. The relay net names match the firmware's
relay-counter string list (`FUN_0009773c`) and the order of the counters in `FUN_000975b0`.

| field bit | device pin | net / function | firmware semantics (`FUN_000970ec`) |
|---|---|---|---|
| ctl11 | A1010 QA | `NOT_IN_REL_1M` (RL1001: input + offset to 50 Ω path) | 1 in 50 Ω mode |
| ctl10 | A1010 QB | `IN_REL_50` (RL1000 50 Ω input relay) | 1 in 50 Ω mode |
| ctl9 | A1010 QC | `ATT_50` (RL1002, 20 dB / ÷10 in 50 Ω path) | 50 Ω: 1 if ÷10; 1 MΩ: always 1 |
| ctl8 | A1010 QD | `OUT_REL_50` (RL1005 50 Ω output relay) | 50 Ω: 1 unless the state object asks for disconnect (vt+0x24; 0 for normal mode `FUN_00098f14`); 1 MΩ: 0 |
| ctl7 | A1010 QE | `NOT_CLAMP_1M` (RL1006) | 0 = HiZ amp clamped (50 Ω or GND); 1 = 1 MΩ in use |
| ctl6 | A1010 QF | `NOT_AC_1M` (RL1004) | 0 = AC coupling (1 MΩ) |
| ctl5 | A1010 QG | `NOT_ATT_1M` (RL1003, ÷20 in HiZ path) | 0 = ÷20 attenuator in |
| ctl4 | A1010 QH | `_Offset_Div` | 1 = offset divider on (used for the most sensitive range, gain step x5) |
| ctl3 | A1011 QA | `_LoZn_HiZp` → DG442 BIAS_HIZ/BIAS_LOZ | 1 = HiZ path drives the HFE |
| ctl2..0 | A1011 QB..QD | not set by `FUN_000970ec` (always 0) | ? |
| ovl19..17 | A1011 QE..QG | ? | 0 |
| ovl16 | A1011 QH | → Q1009 → reset of the overload latches 74HCT74 A1012 **[guess on polarity]** | set to 1 by `FUN_00095ad0` at init and after an overload |
| ovl15..8 | MAX549 control | f12=0, f11=1, f10=0, f9/f8 = load DAC B / DAC A | `FUN_00095afc` |
| ovl7..0 | MAX549 data | thermal-overload thresholds `T_THRESHOLD1/2` | default 0x60 each, or per-channel EEPROM values (`FUN_0008cd28()->vt+0x20(ch)` +0xC/+0x10) |
| ctl15..14 | HFE428 | BWL: `bitrev2(bwl)` (full = 00, 200 MHz = 10b → ctl15, 20/25/30 MHz = 01b → ctl14) | `FUN_00095e24`, table 0x308EC0 = {0,2,1,3} |
| ctl13..12 | HFE428 | coarse gain step `bitrev2(step)` (x1 = 00, x2 = 10b, x5 = 01b) | `FUN_00095e48`, table 0x308EC4 |
| out3, out1 | HFE428 | output routing to the HSY430 switchyard (mode 0..3: out3 = bit0 of mode, out1 = bit1) | `FUN_00096f28` / read back `FUN_00096fd8` |
| out2 | HFE428 | **trigger pick-off enable** (route channel to its HTR420) | `FUN_00096e8c` (FE vt+0x14). In `FUN_000c26b0`: set iff the channel is used as a trigger source |
| out0 | HFE428 | ? | 0 |

The manual's "FE output A: 8 (C if trigger source)" (4-ch mode) and "0/A (4/E)" (1/2-ch mode) match this
map: 8 = out3, 4 = out2 (trigger), 2 = out1.

Write order in `FUN_00097048`:
1. Settling-time adjustment (`FUN_00097448`).
2. Gain DAC.
3. Offset DAC.
4. FE ctrl.
5. FE output.
6. TFE overload.

Each field write that changes something resends the whole 40-bit frame.

### 2.3 Precision DACs (offset, fine gain, trigger thresholds) — MP7610

Sheet 7 shows each `_TRDAC_xx` strobe driving one **MP7610 octal 14-bit DAC** (A700 for A/B). The
firmware DAC object is `FUN_000acb30` → `FUN_000ba504` (14 bit). Its send routine is `FUN_000accac`:

```
24-bit frame, MSB first:  [23:18] don't care (uninitialised stack)  [17:14] = DAC address 1..8
                          [13:0]  = code (14 bit)
flags 0x3A -> strobe base+0x200 (= MP7610 _LD) after the frame
```

DAC descriptor table at 0x308B50 (7 words each: name, base (filled at run time), address byte,
Vmax, Vmin, scale, offset):

| DAC chip (base) | addr 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| `_TRDAC_AB` 0x3441B000 | FE gain A (IVGAIN_A) | FE offset A (OF_A) | TC trig level A (VTH1_A) | TC vali level A (VTH2_A) | FE gain B | FE offset B | TC trig level B | TC vali level B |
| `_TRDAC_CD` 0x3441B400 | FE gain C | FE offset C | TC trig C | TC vali C | FE gain D | FE offset D | TC trig D | TC vali D |
| `_TRDAC_E` 0x3441B800 | CAL out ampl | DI cal signal | TC trig level E | TC vali level E | mst429 delay 0 | mst429 delay 1 | mst429 delay 2 | mst429 delay 3 |

The base comes from `FUN_000c0078(idx)`: idx 0/1 → B000, 2/3 → B400, 4 → B800.
Nominal code-to-volts conversion (`FUN_000ba604`):
`V = Vmax + code·(Vmin−Vmax)/16383`, so **code 0 = +Vmax, 0x3FFF = −Vmax**.
- Gain, threshold and delay DACs: ±4 V.
- Offset DACs: ±8 V.

These nominal values are used only for display. Real conversions go through the calibrated models below.

### 2.4 V/div → hardware: gain-step table

The required HFE-input sensitivity is looked up in a static table (`FUN_000968b8`). The lookup uses
the first entry whose limit is greater than the requested V/div, or the last entry.

| V/div at BNC | 50 Ω table @0x97C1C | 1 MΩ table @0x97BF4 |
|---|---|---|
| < 5 mV (2–4.99 mV) | step x5 (b4 = 2), offset range low (b5 = 0), att 0 | same |
| 5 – 9.99 mV | x2 (1), high (1), att 0 | same |
| 10 – 99.9 mV (1 MΩ: –100.9 mV) | x1 (0), high, att 0 | same |
| 0.1 – 1 V (50 Ω, max) | x1, high, **att 1 = ÷10 (ATT_50)** | — |
| 0.101 – 0.2 V (1 MΩ) | — | x2, high, **att 5 = ÷20 (NOT_ATT_1M = 0)** |
| 0.2 – 2 V (1 MΩ, max) | — | x1, high, att 5 = ÷20 |

Each entry is 8 bytes: `{float limit, b4 = gain step, b5 = offset range, b6 = attenuator index, pad}`.
- `b4` goes through table 0x999E8 to FE state +0x1C (gain step).
- `b5` goes through 0x999EB to +0x29: Offset_Div = (b5 == 0).
- `b6` goes to +0x18 (50 Ω ÷10 flag) or +0x19 (1 MΩ ÷20 flag).

Nominal attenuator factors (`FUN_00096720`, list 0x97BDC): index 0 = 1.0, 1 = 10.0, 5 = 20.0. These are
replaced by calibrated values (`FUN_0009b6cc`).

The sensitivity range matches the manual: 16 mV–8 V full scale on 50 Ω and 16 V full scale on 1 MΩ.

### 2.5 Fine gain DAC (HFE444/428 variable gain)

FE state +0x20 is the required gain = attenuation / (V/div), in div/V at the HFE input (`FUN_00098e24`).
The gain model `FUN_00099d84` has one model per path ("50Ohm"/"1MOhm") and one sub-model per step "x1/x2/x5".
Each is a 17-point piecewise-linear curve, built in `FUN_0009a6d4` (table 0x308FB0). The step factors are
1, 2, 5.

| DAC code | 0 | 0x400 | 0x800 | 0xC00 | 0x1000 | 0x1400 | 0x1800 | 0x1C00 | 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3400 | 0x3800 | 0x3C00 | 0x3FFF |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| gain (div/V, x1) | 8.40 | 8.45 | 8.55 | 8.80 | 10.0 | 13.33 | 18.45 | 25.53 | 35.33 | 48.89 | 67.66 | 93.64 | 110 | 117 | 117.5 | 117.8 | 118 |

The table is stored as (0x3FFF−code, gain). It is inverted at load time, so the actual DAC code is as
listed above. 8.4–118 div/V spans about 119 mV/div to 8.5 mV/div: the x1 step covers 10–100 mV/div.
The models are recalibrated per unit ("Tune Front End Gain workpoints", "FE gain provec").

### 2.6 Offset DAC

`FUN_000984c8` computes `offset_code = offsetModel.vt+0x40( offset_V/att + gainModel.vt+0x60 )`.
The second term is a gain-dependent offset correction. Offset models (`FUN_0009a218`, 5 points each,
nominal table 0x309090):
- Paths: "Voff2" (50 Ω / LoZ, index 0) and "Voff1" (1 MΩ / HiZ, index 1), selected by `FUN_0009a6b8`.
- Ranges: "l" (low) and "h" (high), selected by b5 (`FUN_0009a55c`). This matches `_Offset_Div`.

Nominal 9615 curve: `V_off = k_path · k_range · Vtab(code)`.
- Vtab is piecewise linear: (0x0000 → +1.3 V), (0x1000 → +0.65), (0x1FFF → 0), (0x2FFF → −0.65),
  (0x3FFF → −1.3). This is the inverted form of the stored table.
- 9615 factors: k_path = 1.31 (both paths, table 0x9AC08) and k_range = {0.5 (low), 1.0 (high)} (0x9AC18).
- 9614 factors: k_path = {−1.0, +1.0} (0x9AC00) and k_range = {0.393, 1.0} (0x9AC10).

So about **±1.70 V at the HFE input in the high range (±0.85 V in the low range); the sign is
inverted, with code 0 = most positive**. Referred to the BNC, this is multiplied by the attenuation
(÷10 or ÷20). The calibrated values come from EEPROM (`FUN_0009b7a4`, cal dump "VOFF2(50Ω) high low
VOFF1(1M…)" in `FUN_0008da70`).

### 2.7 Coupling, impedance, BWL: request → FE state → relays

Request struct (`FUN_00099b2c`/`FUN_00099c20`, 16 bytes):

| offset | content |
|---|---|
| +0 | float V/div (channel vt+0x10) |
| +4 | float offset V (vt+0x24) |
| +8 | impedance = (cpl ≠ 0) |
| +9 | coupling |
| +10 | BWL |
| +0xB | mode |
| +0xC | float probe-related value (vt+0x30?) |

HA-level coupling index (vt+0x28) → request (table 0x99D7D):

| cpl idx | impedance | FE coupling | effect |
|---|---|---|---|
| 0 | 50 Ω | 2 (DC) | 50 Ω path, HiZ clamped |
| 1 | 1 MΩ | 0 (GND) | 1 MΩ path but clamped and DC (`FUN_00098d00`), flag +0xF = 1 |
| 2 | 1 MΩ | 2 (DC) | |
| 3 | 1 MΩ | 0 (GND) | ? |
| 4 | 1 MΩ | 1 (AC) | NOT_AC_1M = 0 |

The UI and remote strings are "D50, GND, D1M, A1M". The exact UI-to-HA index mapping is **open**
(index 3 vs 4 for A1M). The overload handler (`FUN_000d6cdc`) writes 2 (= D1M) when it kicks a channel
off 50 Ω, which supports index 2 = D1M.

HA-level BWL index (vt+0x30, UI list "Off, 20MHz, 25MHz, 30MHz, 200MHz", 0x11E37E) → FE BWL
(table 0x99D78): Off → 0 (full), 20/25/30 MHz → 2 (one hardware filter, 25 MHz per the manual),
200 MHz → 1. This drives `ctl[15:14]` as above.

Mode +0xB (`FUN_00098344`):
- 0 = normal (`FUN_00098e24`).
- 1 = square-wave calibration (`FUN_00099288`, "Ch %s Square Wave…").
- 2 = `FUN_0009913c`.
- 3/4 = attenuator/gain calibration (`FUN_000991d8`, nominal gains 20/101/204).

### 2.8 Settling time, overload protection

**Settling time.** `FUN_00097448`: when the gain code changes, the offset-DAC settle delay is set to
|Δcode|·factor, where the factor is chosen by the relay state:
- clamped: 1 (`settlingTimeFactorWhenClamped`);
- DC: 100 (`…NotClampedCouplingDc`);
- AC: 200 (`…NotClampedCouplingAc`).

The factors are user-tunable variables (`FUN_001a98e8`).

**50 Ω overload, hardware part.** Thermistors T1000/T1003 sit on the 50 Ω termination ("thermal
link"). Comparators OVLOAD1/OVLOAD2 compare them against the MAX549 thresholds and set 74HCT74 latches.
The latches force `OUT_REL_50` off directly (Q1012) and assert `_OVFE_A`. The firmware never sees an
instantaneous trip; it reacts afterwards.

**Overload, firmware part.**
1. `FUN_000d6b60` reschedules itself (`FUN_0019e4b4(30000,…)`) and reads **Ser_OVFEOR** (1 bit, 0x34400000).
2. If that bit is set, it reads **Ser_SDROV** (16 bits, 0x34404000, `FUN_000fadac`).
3. It then calls `FUN_000d6c20` (probe watchdog/I²C bits) and `FUN_000d6cdc`.

SDROV bit map (from `FUN_000d6cdc`/`FUN_000d6c20`; mask table 0xD7222):

| bit | meaning |
|---|---|
| 0..3 | overload on FE A..D. The physical index maps through the channel mode: 4-ch = ch, 2-ch = ch+2, 1-ch = 3 |
| 4 | EXT trigger overload ("OVERLOAD on External Trigger Input.") |
| 13 (hi-byte bit 5), 15 (hi bit 7) | probe watchdog events → `DAT_0030c6dc->vt+0x38`. Bit 13 also triggers `FUN_0008bfc0`/`FUN_000902fc` |
| 14 (hi bit 6) | "unexpected I2C interrupt" |

Response to a channel overload:
- Set the coupling of that channel to 2 (DC 1 MΩ) in the panel state (`DAT_0030b6ec[ch*16+2]`,
  `DAT_003abdaa[ch*0x2c]`).
- Mark it overloaded (`DAT_003abdbc`).
- Show the message (`FUN_0010bb60`).
- Send a front-panel code `'E'+ch` (`FUN_00192e64`).

EXT overload switches the EXT coupling the same way.

In the FE9615 object, `FUN_000970ec` calls `FUN_00095ad0` (ovl16 = 1, ovl11 = 0) when OVFEOR reads 1.
This is presumably the latch re-arm **[guess]**.

Probe-level messages ("INPUT OVERLOAD on Ch %s Probe ATTEN Set To /10", `FUN_000dcd14`) belong to
active-probe handling. "ProBus Probe Power Overload" comes from `FUN_0011f12c`.

### 2.9 9614/9616 front end (summary only)

`FUN_00095450` builds the same gain/offset DACs (`FUN_0009230c`/`FUN_00092388`, same DAC addresses)
plus serial chip `FUN_00094b34` at 0x3441x000. That chip has two fields:
- "FE ctrl" (20 bit, `FUN_00094e70`);
- "TFE output" (4 bit, `FUN_00094cd8`).

They are sent as 24 bits by `FUN_00094c5c` (`word = out_raw>>4 | ctrl_raw`, MSB first). The gain table
is the single 5-entry table at 0x95964. Its bit assignment is not analysed.

### 2.10 Channel enable / combine modes

The "Channel %s disabled" message (`FUN_0011a0dc` → `FUN_00102fac`) depends on the combine mode.
- Mode 1 (2-channel): channels 1 and 4 are disabled.
- Other non-zero modes (1-channel with PP096): everything except channel 2 is disabled.

This matches manual §4.2.4. There is no per-channel power-down bit in the FE frame. Unused channels just
keep their last frame. HSY430 routing is via `out3/out1` and the `_TRSY` register 0x34416000 (`FUN_0009b2a8`, not analysed here).

### 2.11 Probe detection

- **Probe-sense ADC.** The "watchdog ADC" is an ADC0858 (per the schematic). It is read through the
  `_TRPRG` strobe (**0x34417000**) with `0x3440F000` frame strobes (`FUN_0011e918` read, `FUN_0011e9f8`
  write). End of conversion is polled on **Ser_WDOGINT** 0x34402000 (`FUN_0011eae0`, 400 tries).
- **Channel read.** `FUN_0011f028`: command byte `0xA0 | ch<<1` (8 bits), wait for EOC, read 2 bytes;
  the result is the bit-reversed MSB byte.
- **Probe ID.** `FUN_0011ef8c` classifies the 8-bit PRG voltage into a probe-ID code 0..15 using the
  window table at 0x11F9E0: {242–255, 204–242, 173–204, 140–180, 118–139, 99–116, 87–98, 70–86, 57–71,
  45–58, 39–47, 30–40, 26–33, 15–26, 6–14, 0–6}. ADC channels 6 and 7 are not probes (temperature etc.).
- **Init.** `FUN_0011ec20` (command 0xE0, 3×8 reads) and `FUN_0011ee58` (writes and verifies a 16-byte
  configuration) initialise the ADC.
- **Ser_TRPRG.** `FUN_0010f1cc` also does an exchange-mode read on 0x34417000 for the temperature monitor.
  The `Ser_TRPRG` object built in `FUN_0008b998` is therefore the probe/temperature ADC access, **not**
  trigger programming.
- **ProBus probes.** Probe EEPROMs are read over I²C (PCD8584 plus the 74HC4351 selector SSDA_A..D;
  "Failure reading the Probe EEPROM.", `FUN_000e3abc`). Probe objects are built in `FUN_000e184c` /
  `FUN_000e5934` (DA18xx), and attenuation in `FUN_000efbe8`. The "Incompatible Probe Version",
  "Probe Gate Array Version" and "DDFA Probe" strings belong to the DDFA disk-drive probe option
  (`FUN_0005aaec`), not to ProBus. The EEPROM's records and the FET probes' offset and coupling: docs/12 §11.43.

---------------------------------------------------------------------------------------------------

## 3. Trigger comparators: HTR420 × 5 ("TC ctrl A..E")

### 3.1 Hardware

There is one **HTR420** discriminator per source A..D plus E (EXT), per sheet 12.
- **Inputs.** Each takes MTR_x (HFE428 OUTB pick-off for channels, MAX4005 buffer for EXT), VTH1
  (trigger threshold, DAC "TC trig level x") and VTH2 (validate threshold, "TC vali level x").
- **Hysteresis.** HYST is a fixed resistor network, not a DAC.
- **Outputs.** OUT1 = TR (trigger), OUT2 = VAL (validate), LINOUT (to TV trigger TVA).
- **Serial chain.** The control registers are 16-bit and daisy-chained: `SDWA → E → (C&D board) →
  (A&B board)`, all latched by **`_TRFE_E` = 0x34414000**.

Firmware: `FUN_000b67dc` (base `FUN_000bff20` = 0x34414000) creates 5 fields "TC ctrl A..E"
(`FUN_000b61d4`, 16 bit). The send routine `FUN_000b689c` emits **80 bits = ctrl[A], ctrl[B], ctrl[C],
ctrl[D], ctrl[E]**, each 16 bits MSB first, then strobes. A goes out first and ends up farthest down
the chain, which suggests the chain order E→D→C→B→A.

### 3.2 Control word (from the diagnostic decoder `FUN_000b630c` "MTR CONTROL REG")

| bits | name | values |
|---|---|---|
| 15..11 | — | 0 |
| 10 | `_LINON` | linear output enable. Set for the source feeding the TV trigger (`FUN_000c2100` → `FUN_000b6f48`) |
| 9 | `_O2ON` | validate output enable (always 1, `FUN_000b6fb4`) |
| 8 | `_O1ON` | trigger output enable (always 1, `FUN_000b6f6c`) |
| 7..6 | `_WINDHF` | 0 normal, 1 "hf" (HF trigger mode), 2 window, 3 illegal |
| 5 | `_O2NEG` | invert validate output |
| 4 | `_O1NEG` | invert trigger output |
| 3..0 | `_HADB cpl` | 0 lf reject, 1 ac, 2 dc, 4 lfrej+BWL, 5 ac+BWL, 6 dc+BWL (bandwidth limited), 8 hf reject, 9 "vlfr", others illegal |

So in HADB, bit2 = TBWL (25 MHz), bit3 = HF reject, and bits 1..0 select 0 = LF-reject high-pass,
1 = AC, 2 = DC. The normal configuration path never sets bit2. *Open: how trigger BWL is selected.*

### 3.3 Per-source configuration (`FUN_000b6a40`, called from `FUN_000c26b0`)

The input is "TcSetup" (`FUN_000c55f4`, 16 bytes):

| offset | content |
|---|---|
| +4 | comparator use: 0 none, 1 trigger only, 2 validate only, 3 both (window or extra) |
| +5 | coupling |
| +6 | window type |
| +7 | slope code |
| +8 | float level1 (trigger) |
| +0xC | float level2 (validate) |

User trigger settings → TcSetup:
- **Coupling** (map 0xC75C8): user 0 DC → 0, 1 AC → 1, 2 LF REJ → 2, 3 HF REJ → 3. User 4 "HF" →
  coupling 1 with window type 2 (WINDHF = hf) and slope 1.
- **Slope** (map 0xC75CE): user 0 (pos) → 1, user 1 (neg) → 0. User 2 → window (type 1, slope code 3).
  Trigger type 7 (runt) forces slope 2/3.
- **Window** (menu "slope Window", "window size ± .. around level"): level1 = level - size, level2 = level + size; a pair the other way
  round is swapped. The size is 0.4 divisions (20 steps of V/div ÷ 50) or more and ends at ±5 divisions. On the scope: docs/12 §11.49.
- **Levels.** If EXT/10 is selected (trigger vt+0x10), both levels are divided by the EXT factor. An
  unused level = 8.0 (float at 0xC75C4).

TcSetup → control word:
- `_HADB` = table 0xB74DB [coupling] = {DC → 2, AC → 1, LFREJ → 0, HFREJ → 8}.
- `_WINDHF` = table 0xB74D8 [window] = {0, 2, 1}.
- `_O1NEG` = `_O2NEG` = (slope code ∈ {0,3}).

### 3.4 Threshold DACs

Code = `FUN_00084678(level, model)`: a 2-point linear threshold model per {trig, vali} × coupling class
{DC, HL, AC, LFR} × {−, +}. These are 16 models per source (`FUN_000b5e38`); the class comes from table
0xB748C {DC → 0, AC → 2, LFR → 3, HFR → 1}.

- **Units.** Levels are in **divisions**, because the pick-off is after the HFE gain normalisation. The
  calibration strings print "div" and "div/code".
- **Nominal model** (0xB7468): code 11192 ↔ +3.0 div, 5192 ↔ −3.0 div. This means
  **code = 8192 + 1000·level_div**.
- **AC/LFR classes.** These are calibrated offsets on top of the DC model (`FUN_000b6d34`, b6d08
  branch). Nominal: 8192 ↔ 0.
- **EXT (source E).** Factory cal `FUN_000b60c0` ("TC ext factory cal trig pos/neg") and scale 0.3125
  (0xB7488).
- **Unused comparator.** Code 0x3FFF (`FUN_000b72c4`).
- **Hysteresis.** Not a DAC. It is the measured difference between the + and − slope models at mid
  code (`FUN_000b721c`, "Source %c : Trigger Hysteresis value"). Calibration checks it ("Trig hysteresis
  diff out of limit", `FUN_000885dc`/`FUN_000886e0`).
- **Polarity table.** 0xB74E4 {slope 0: (−,−), 1: (+,+), 2: (+,−), 3: (−,+)} picks the model polarity for
  the trigger/validate comparator.

### 3.5 TV trigger / EXT input register (`_TRTV_E` = 0x34415000)

The firmware object is `FUN_000c8240` ("trig TV Ext", 8-bit field, `FUN_000bff2c`). The hardware is
74HC594 A5017 (sheet 10), shifted MSB first, so bit7 ends up in QH:

| bit | 594 output | net | firmware |
|---|---|---|---|
| 7 | QH | `_TVINV` (TV signal polarity) | `= (param_4 == 0)` in `FUN_000c83d8` |
| 6 | QG | n.c.? | 0 |
| 5 | QF | `DIVDIS` (EXT divider disable) | `FUN_000c8374`: 1 unless Ext5 is selected (init 1); the divider is by 5, 5.38 in this board's EEPROM |
| 4 | QE | `T50EN` (EXT 50 Ω termination) | 1 if the EXT impedance is 50 Ω (init 0) |
| 3 | QD | `SETHDTV` (LM1881 HDTV timing) | 0 (cleared) |
| 2 | QC | `SET875` (875-line timing) | 0 |
| 1..0 | QB/QA | `MB/MA` = 74HCT153 select of TV1/TV2 (CSO/VSO/OE/LINE) | default 2. If no TV source is used: 0, the mains LINE on both |

The TV source is the channel whose HTR420 has `_LINON` = 1. TV line counting is done by the MST429
(mode VITV, below).

---------------------------------------------------------------------------------------------------

## 4. MST429A smart trigger

### 4.1 Register access (parallel, chip-select `_SMST`)

The base comes from the parallel-window table `FUN_000bb55c`, entry +0x14 (getter `FUN_000bb66c`):
**0x2342_0000**. (Entry +0x10 is also 0x23420000. +0x18 = 0x23430000 and +0x1C = 0x23440000 are used by
the time base `FUN_000c0c90`.)

Writes are byte stores, queued as (address, byte) pairs in a 1000-entry list (`FUN_0009d3d0`). The list
is flushed in order by `FUN_0009d404` (called from `FUN_000b0824`).

The MST429 has 4 identical "units": qual1, qual2, qual3 and trig. Each has 5 byte registers named
".1 pat_h, .2 pat_l, .3 lat, .4 time, .5 cond" (strings 0x3098B8). There are also global registers.
The address layout depends on the board-revision letter (`FUN_0008c1dc` = acq-board object +0x30,
read from the board ID EEPROM):

| register | board rev ≠ 'B' | board rev 'B' |
|---|---|---|
| unit base qual1 / qual2 / qual3 / trig | +0x00 / +0x08 / +0x10 / +0x18 | +0x00 / +0x02 / +0x01 / +0x03 |
| pat_h / pat_l / lat / time / cond | unit + 0 / 1 / 2 / 3 / 4 | unit + 0x00 / 0x10 / 0x08 / 0x18 / 0x04 |
| valcasc | +0x07 | +0x1C |
| trigcasc | +0x0F | +0x1E |
| sync | +0x17 | +0x1D |
| MCLR | +0x1F | +0x1F |

- **Init** (`FUN_000ad8e0`): sync = 0x40. MCLR is written 0xFF when the program changes (`FUN_000b072c`).
- **Status bits.** Read over the serial mux:
  - `mst429_status_MSTTR`: 0x34403000, 1 bit, `FUN_0009ca84`.
  - `mst429_status_MSTVAL`: 0x34401000, 1 bit (bit 7 of the read byte), `FUN_000fa8c8`.
- **Odd/even path test.** At init, MSTTR ≠ 0 means "MST429 does [not] support odd or even path
  recognition" (log message).
- **Per-unit delays.** The four analog delay DACs "mst429 delay 3..0" (DAC E addresses 8..5) belong to
  units trig, qual3, qual2, qual1 (`FUN_00092564`). Their calibration is `FUN_000c7b88` ("Kst delay",
  "pulse/intvl", "<10ns/<100ns").

### 4.2 Trigger modes (tables built in `FUN_000ae540` and `FUN_000af954`)

Global mode index (name list 0x309DCC, 53 entries, `FUN_000c71d8`). Each entry stores:
- A → **trigcasc**;
- B → **sync**;
- C → valcasc (otherwise computed);
- unit presets (lat, cond) for consecutive units.

| idx | name | A (trigcasc) | B (sync) | unit presets (lat, cond) |
|---|---|---|---|---|
| 0 | CAL_TRIG | 0x2B | 0xC0 | (2D,87) (2D,97) (2F,16) |
| 1 | CAL_VALI | 0x2B | 0xC0 | (2D,87) (2D,16) |
| 2 | CAL_TRUE | 0x20 | 0xC0 | (2F,1E) |
| 3 | EDGE (no validate) | 0x20 | 0xC0 | (2F,1E) |
| 4 | EDGE_QUAL | 0x20 | 0x80 | (2F,16) |
| 5 | EDGE_D_EVTS | 0x00 | 0x82 | (2B,06) |
| 6 | EDGE_D_TIME | 0x20 | 0x82 | (2B,06) |
| 7 | EDGE_D_EVTS_TIME | 0x00 | 0x82 | (2B,9A) (2B,06) |
| 8 | EDGE_D_TIME_EVTS | 0x00 | 0x82 | (2B,9A) (2B,06) |
| 9 | EDGE_H_EVTS_TIME | 0x00 | 0x80 | (2B,9A) (2B,02) |
| 10 | EDGE_H_TIME | 0x20 | 0x80 | (2B,02) |
| 11–14 | INTV_GT / LT / W_IN / W_OUT | 0x20 | 0xC0 | (27,0A) / (27,0B) / (27,9F)(27,08) / (27,9F)(27,09) |
| 15–18 | PULS_GT / LT / W_IN / W_OUT | 0x20 | 0xC4 | (29,02) / (29,03) / (29,9F)(29,00) / (29,9F)(29,01) |
| 19–35 | Q_EDGE, Q_EDGE_NRD_{GT,LT,W_IN,W_OUT}, Q_EDGE_RED_{…}, Q_EVTS, Q_GATE_STAT, Q_GATE_EDGE, Q_STAT, Q_STAT_D_{GT,LT,W_IN,W_OUT} | — | — | qualifier presets, `FUN_000af954`: e.g. Q_EDGE (2B,87), Q_EVTS (2B,9A), Q_GATE_STAT (2D,87), Q_GATE_EDGE (2F,87), Q_STAT (29,87), Q_STAT_D_GT (29,82)… |
| 36–40 | RUNT, RUNT_GT/LT/W_IN/W_OUT | 0xA0 | 0xC4 | (39,9F)(39,06/02/03/00/01) |
| 41–45 | SLEW, SLEW_GT/LT/W_IN/W_OUT | 0x48 | 0xC1 | (38,9F)(38,06/02/03/00/01) |
| 46 | TOUT_NR | 0x20 | 0xC2 | (0B,06) |
| 47 | TOUT_RE (dropout) | 0x20 | 0xC2 | (27,0E) |
| 48 | TOUT_STAT | 0x20 | 0xC2 | (2D,06) |
| 49 | VITV (video/TV) | 0x28 | 0x82 | (2B,87) (2B,06) |
| 50–52 | POS_SUT_POS_HDT, POS_SUT_NEG_HDT, NEG_SUT_POS_HDT | 0x2B / 0x4B / 0x2B | 0xC2 / 0xC1 / 0xC2 (C = 0x51) | (26,9F)(27,1C) / (27,9F)(27,18) / (26,9F)(27,1C) |

### 4.3 User trigger → MST program (`FUN_000c60e8`)

The trigger type is the trigger object's vt+0x54. Up to 4 stages are built (`FUN_000c5a20`). Each stage
has up to 3 timer/counter slots with types 1 = time, 4 = events, 2/3 = window low/high (`FUN_000c5b64`).

| user type | MST mode chosen |
|---|---|
| 0 edge (and 6) | holdoff off → 3 EDGE; holdoff by time → 10 EDGE_H_TIME (time = vt+0x20); holdoff by events → 5 EDGE_D_EVTS (count = vt+0x1C) |
| 1 width / glitch | `FUN_000c5df4(lim1, lim2, "<" flag vt+0x74, ">" flag vt+0x70)`: none → 3; ">" only → 15 PULS_GT; "<" only → 16 PULS_LT; both → 17 W_IN (lim1 ≤ lim2) or 18 W_OUT |
| 2 interval | same scheme → 11..14 INTV_* |
| 3 TV | 49 VITV, events = line number (vt+0x58), source = first enabled source |
| 4 qualified (state/edge) | stage 1: 4 EDGE_QUAL (or 5 if sub-type 3). Stage 2 by sub-type (vt+0x38) and edge-vs-state (vt+0x84): 19/31 plain, 21/33 "within" (<T), 20/32 "after" (>T) |
| 5 dropout | 47 TOUT_RE, time = vt+0x44 |
| 7 runt | 36..40 |
| 8 slew rate | 41..45 |
| 9 | two-stage special (stage count 2 in `FUN_000c6cb8`) **[guess: "exclusion/sequence"]** |

`FUN_000b0ba0` turns each stage into the 4-unit register image (stride 0x38: +4 pat_h, +5 pat_l,
+6 lat, +7 time, +8 cond):
- **lat / cond**: the mode presets (entry byte 8 → lat, byte 1 → cond). Bit 7 of pat_h/pat_l can be
  forced for slope or "state low" selection.
- **pat_h:pat_l**: 16-bit source mask, **2 bits per MST input**. Bit 2·in = source is used (level or
  edge); bit 2·in+1 = inverted or "low" condition.
- **MST input per source** (table at MST object +0x74, from 0xB1D84/8A/90):

  | mode | A | B | C | D | EXT | (5) |
  |---|---|---|---|---|---|---|
  | 4-ch | 0 | 1 | 2 | 3 | 4 | 6 |
  | 2-ch | 2 | 3 | — | — | 4 | 6 |
  | 1-ch | 3 | — | — | — | 4 | 6 |

  8 = not connected.
- **Unit mapping**: image unit 0 → MST "trig" unit, 1 → qual3, 2 → qual2, 3 → qual1 (`FUN_000ae470`
  writes them through the objects at +0x98..+0xA4).
- **time register** (`FUN_000b1720`):

  | value | meaning |
  |---|---|
  | `0x30 \| (N−1)` | event count N ≤ 16 |
  | `0x10 \| ((N−1) mod 16)` | event count N > 16, plus an extended count ⌊(N−1)/16⌋·2−1 |
  | `0x40 \| (k mod 16)` | time t ≥ 100 ns: k = ⌊(t−13 ns)·500 MHz⌋−1 (2 ns clock), extended count ⌊k/16⌋·2−1, fine delay DAC = 10 ns |
  | `0xA0` | 10 ns ≤ t < 100 ns: analog delay, long range (fine delay = t−0.9 ns for some modes) |
  | `0xE0` | t < 10 ns: analog delay, short range (t−0.12 ns) |

  The fine delay is converted to code for the unit's "mst429 delay" DAC through the Kst model
  (`FUN_000c802c`, vt+0x68/0x58).
- **valcasc**: built from per-unit flags (`+0x3C` = 2 or 3, shifted by 5−2·unit). For modes 50–52 it
  is taken from C. trigcasc gets A | per-stage bits; sync gets B.

The 4-unit image is written to hardware by `FUN_000ae470` (5 regs × 4 units + valcasc/trigcasc/sync),
then `FUN_000b0824` flushes the queue. Sequence/multi-stage programs: `FUN_000c26b0` calls
`FUN_000b05c4` per stage and `FUN_000c22f8`/`FUN_000c29c8` step through them.

### 4.4 Complete trigger apply sequence (`FUN_000c26b0`)

1. Build the trigger translation `FUN_000c6cb8`. This gives 6 TcSetup entries (A, B, C, D, EXT,
   index 5), the EXT setup (`FUN_000c594c`) and the MST program (`FUN_000c60e8`).
2. Load the MST429 stages (`FUN_000b05c4` → `FUN_000b0ba0` → `FUN_000ae34c`/`FUN_000ae470`, delay DACs
   via `FUN_000ae404`).
3. For each channel: FE output bit2 (trigger pick-off) = source in use (channel vt+0x14 →
   `FUN_00096e8c`).
4. For each source A..E: `FUN_000b6a40` (HTR420 control word + trig/vali threshold DACs).
5. TV/EXT register: `FUN_000c8374` (DIVDIS, T50EN), `FUN_000c83d8` (MA/MB, _TVINV).
6. `FUN_000c2100`: `_LINON` for the TV source.
7. Flush (`FUN_000c25e8`): for each source, `FUN_000b6ed0` writes the TC ctrl chain and both DACs.
   Then the TV register (`FUN_000c844c`), then the MST429 (`FUN_000b06f8`).

---------------------------------------------------------------------------------------------------

## 5. Register summary (front end and trigger)

| Address | Name (firmware) | Width / type | Encoding | Written / read by |
|---|---|---|---|---|
| 0x3441_0000 + ch·0x1000 | `_TRFE_A..D`, "TFE overload"/"FE ctrl"/"FE output" | 40-bit serial write | §2.2 | `FUN_00096604` (9615); `FUN_00094c5c` (9614/16, 24 bit) |
| 0x3441_4000 | `_TRFE_E`, "TC ctrl A..E" | 5×16-bit serial write | §3.2 | `FUN_000b689c` |
| 0x3441_5000 | `_TRTV_E`, "trig TV Ext" | 8-bit serial write | §3.5 | field `FUN_000c8240` (generic send `FUN_000f9b18`) |
| 0x3441_7000 | `Ser_TRPRG` | serial r/w, exchange | probe/temperature ADC (ADC0858) | `FUN_0011e918`, `FUN_0011e9f8`, `FUN_0010f1cc` |
| 0x3441_B000/B400/B800 | `_TRDAC_AB/_CD/_E` | 24-bit serial write | §2.3 (4-bit address + 14-bit code) | `FUN_000accac` |
| 0x3440_0000 | `Ser_OVFEOR` (also `Ser_SDRAD`) | 1-bit read (MSB) | 1 = any FE/EXT overload | `FUN_000d6b60`, `FUN_000faaf4` |
| 0x3440_1000 | `mst429_status_MSTVAL` (also `Ser_OVHAMOR`) | 1-bit read | MST429 validate status | `FUN_000fa9fc` |
| 0x3440_2000 | `Ser_WDOGINT` | 1-bit read | watchdog-ADC end of conversion | `FUN_0011eae0` |
| 0x3440_3000 | `mst429_status_MSTTR` | 1-bit read | MST429 trigger status (odd/even) | `FUN_0009ca84`-class read |
| 0x3440_4000 | `Ser_SDROV` | 16-bit read | §2.8 bit map | `FUN_000d6b60`, `FUN_000fadac` |
| 0x3440_F000 | (frame strobe) | access only | start/end of serial frame | `FUN_00192b50` flags 4/8 |
| 0x2342_0000 + 0x00..0x1F | MST429A | parallel byte writes | §4.1 | queue `FUN_0009d3d0` / flush `FUN_0009d404` |

---------------------------------------------------------------------------------------------------

## 6. Minimal re-implementation recipe (one channel, 9615)

1. Choose the gain step, attenuator and offset range from §2.4 for the requested V/div and impedance.
2. Gain code: required div/V = att/Vdiv ÷ step factor → invert the 17-point curve (§2.5), using the
   unit's calibrated curve if available.
3. Offset code: Voff = offset_V/att (plus the gain-dependent correction) → invert the 5-point curve
   (§2.6).
4. Build `ctl`:
   - 50 Ω: bits 11 and 10 = 1, bit 9 = ÷10, bit 8 = 1, bit 7 = 0, bit 6 = 1, bit 5 = 0.
   - 1 MΩ: bits 11 and 10 = 0, bit 9 = 1, bit 8 = 0, bit 7 = !GND, bit 6 = !AC, bit 5 = !÷20.
   - bit 4 = (step == x5), bit 3 = HiZ, bits 15..14 = BWL, bits 13..12 = step (bit-reversed).
5. Build `out`: routing (8 for 4-ch) | 4 if the channel is a trigger source. Build `ovl`: MAX549 command
   with thresholds 0x60/0x60 (two frames, A then B), ovl16 = 1.
6. Send the 40-bit frame to 0x3441x000 (mode 1, flags 0x3A). Write the two MP7610 codes (address 1/2
   or 5/6) to the DAC chip.
7. Wait for relay and DAC settling (§2.8).
8. Trigger: HTR420 word = 0x0300 | O1NEG/O2NEG (slope) | HADB (coupling). Threshold code ≈
   8192 + 1000·level_div (calibrated). MST429 program: EDGE = mode 3 (trigcasc 0x20, sync 0xC0, unit
   trig lat 0x2F, cond 0x1E, pattern bit for the source input).

## 7. Open questions

1. Which acquisition board (9614/9615/9616) and which board revision ('B' or not) is in our LC584? Both
   change the encoding.
2. Function of `ctl[2:0]`, `ovl[19:17]`, `out0`; exact MAX549 control semantics; polarity of ovl16
   (latch reset vs enable).
3. Mapping of the UI coupling enum (D50/GND/D1M/A1M) to the HA index (3 vs 4 for AC 1 MΩ).
4. Trigger BWL (`_HADB` bit 2) is never set by the normal path. Is it set elsewhere (cal
   "TcThrCalUseBWL")?
5. MST429 register bit meanings beyond the presets (cond/lat bitfields, the meaning of sync and
   trigcasc bits). The extended-count destination (+0x10 of each unit image) is probably MTB411 or other
   counters and is unresolved.
6. `Ser_OVHAMOR` and `mst429_status_MSTVAL` share 0x34401000 (the schematic says the mux input is
   MSTVAL). The name suggests a HAM (ADC) overload OR; it may differ between board types.
7. Conversion of user trigger level (V) to the divisions used by the threshold models: the caller of
   TcSetup provides vt+0x24/0x2C. Volts vs divisions, and probe-attenuation handling, need confirming.
8. User trigger type 9 (two-stage program) and type 6 (edge variant).
9. Calibrated models (gain 17-point, offset 5-point, thresholds 2-point, Kst delays) live in the
   board/channel EEPROM. Their layout is needed to reuse factory calibration (`FUN_0009b6cc`,
   `FUN_0009b7a4`, `FUN_0008cd28`).
