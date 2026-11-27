# 13 — LC584 vs 9314 processor-card connector

Status: comparison from documents, 2026-10-24.

The LC584 acquisition-board connector J6500 matches the LeCroy 9314 processor-card connector on 84 of its
96 pins; 12 pins carry different signals. Both are DIN 41612 type C, 3 rows (a, b, c) × 32 columns.

Sources:
- **9314:** service manual p. 229, the 9300-1-2 processor card sheet 7/7 (J1/J2, 1994).
- **LC584:** J6500 pinout in [06_hardware_interface.md](06_hardware_interface.md) §1, cross-checked against the
  9615-3 acquisition-board schematic ([hw_notes.md](hw_notes.md) §3).

The 9314 card also has a female J2 (3×32-AA-F-SC) that passes the bus on to a second card. The LC584 has no
such pass-through.

## 1. Pins that differ

The 12 differences sit in three groups: columns 16–21 of row A, columns 19–21 of row C, and columns 29–31
of row B. A leading underscore marks an active-low signal. Meanings marked [inferred] are read from the
signal names, not from a schematic.

| Pin | 9314 signal | LC584 signal | 9314 meaning | LC584 meaning |
|---|---|---|---|---|
| A16 | `_BGACK` | PP2 | 68020 bus-grant acknowledge | parallel-window select from CPU GAL GRANDS-B to MTC428-1 (register or buffer-memory window, docs/06 §3.1) |
| A17 | `_BG` | `_DBB` | 68020 bus grant | data bus busy [inferred: 68040-style] |
| A18 | `_BR` | `_TA` | 68020 bus request | transfer acknowledge [inferred: 68040-style] |
| A19 | `_WDOF` | BA27 | watchdog off [inferred] | address bit 27 |
| A20 | `_BOOT` | BA29 | boot select [inferred] | address bit 29 |
| A21 | `_HALT` | BA30 | 68020 halt | address bit 30 |
| B29 | `_ITST` | `_FAST` | test input [inferred] | acq board → CPU status |
| B30 | `_TEST` | `_FIN` | test mode [inferred] | acq board → CPU status |
| B31 | VCT | HBCKC | unknown | bus clock copy (16 MHz) |
| C19 | `_BERR` | BA26 | 68020 bus error | address bit 26 |
| C20 | `_EXEP` | BA28 | exception [inferred] | address bit 28 |
| C21 | `_CCPU` | PP1 | CPU-card select [inferred] | parallel-window select from GRANDS-B to MTC428-1 (the other window) |

## 2. What changed

The LC584 dropped the 9314's 68020 bus-control and test lines and reused the pins for a wider address bus
and newer bus handshakes.

- **Address bus filled in.** The 9314 carries BA0–BA25 plus BA31 (pin A15, same on both). The LC584 adds
  BA26–BA30 on five freed pins: A19–A21 and C19–C20.
- **68020 bus arbitration removed.** `_BR`, `_BG` and `_BGACK` (one bus master plus a second card on the
  pass-through J2) gave way to `_TA` / `_DBB`, the handshake names of a 68040-class bus [inferred].
- **CPU-board control lines replaced.** `_HALT`, `_BERR`, `_BOOT`, `_WDOF`, `_EXEP` and `_CCPU` became BA26–30
  and PP1. PP1/PP2 carry on the role of `_CCPU`: they select the acquisition board's parallel windows. On the LC584 a bus error is detected on the CPU board itself (the replacement board does the same
  with its 8 µs timeout).
- **Test lines became status inputs.** `_TEST` and `_ITST` became `_FIN` and `_FAST`, which the acquisition
  board drives toward the CPU.
- **VCT became HBCKC**, a copy of the 16 MHz bus clock.

## 3. What is the same

The other 84 pins carry the same signals on both boards.

| Group | Pins | Signals |
|---|---|---|
| Power | rows a/b/c, columns 1–5; a32, b32 | GND, +5 V (column 5), ±15 V and VEE (columns 2–4) |
| Address | b6–b21, a6–a15, b26 | BA0–BA25, BA31 |
| Data | a24–a31, c24–c31 | BD0–BD15 |
| Bus strobes | b22–b25, c22–c23, a22–a23 | `_BAS`, `_BDS`, `_BUD`, `_BLD`, BR_W, `_DSACK0/1`, `_RESET` |
| Serial lines | c6–c10 | `_STRA`, `_SCKA`, SDWA, SDRA, `_SCBA` |
| Clocks | c12–c14 | CK32K, BCK, `_BCK` |
| Interrupts, status | b27–b28, c11 | `_INT4`, `_ITMB`, LINE |
| Wait lines | c15–c18 | `_BWT1`–`_BWT4` |
| CPU present | c32 | `_CPU` |

## 4. What it means for the BBB replacement board

The rev C board ([12_gpmc_board.md](12_gpmc_board.md)) follows the LC584 pinout, so the 12 differing pins
are wired as LC584 signals. The 9314 manual remains a good reference for the other 84 pins.

- BA26–BA30 come from the PAGE register, like BA17–BA25 and BA31.
- `_TA` and `_DBB` get 10 k pull-ups to 5 V and are left inactive. No acquisition-board receiver for them
  survives in the 9615 schematic.
- `_FIN` and `_FAST` are read in the STATUS register; `_FAST` also reaches a BBB GPIO.
- HBCKC is driven from the 16 MHz clock, through a 33 Ω series resistor.
- Open questions:
    - Which of PP1/PP2 selects the register window (0x23xx) and which the buffer memory (0x28xx), and
      their active level. They are address decodes from GRANDS-B into MTC428-1 (docs/06 §3.1); a
      signature-read test on the new board settles it.
    - Who receives BA26–BA31, `_BDS`/`_BUD`/`_BLD` and `_BWT1`–`_BWT4`. Most likely the timebase 1/6 sheet,
      which is missing from the 9615 schematic PDF.
