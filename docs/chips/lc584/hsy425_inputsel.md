# HSY425 switchyard and `digitizerInSel` — ADC input routing

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**.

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

The same call also sets each channel's FE output routing mode from table 0xC05A0 (4 bytes per mode) [read].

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

## 3. Defaults

No value is written at construction; the first `configure` call sets both registers [read].

## 4. Open questions

- HSY430 vs HSY425 naming; what SDROV bit 7 physically reports (an HSY board present?) [open].
- Bit meaning of the path words and of digitizerInSel (2 bits per ADC pair?) [open].
- The 8 GS/s case (MCG ENPP = 1) and how the switchyard feeds one input to all 4 ADCs [open].
