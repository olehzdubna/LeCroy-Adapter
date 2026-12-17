# Hardware notes (observed on real hardware)

Facts from photos and measurements. Each entry says where it comes from. Unconfirmed readings are
marked **[verify]**.

## 1. Old BeagleBone Black breadboard (earlier attempt, before this project)

Source: `breakboard/IMG_0926.JPG` (wiring side), `breakboard/IMG_0927.JPG` (component side),
both 640 × 480. Part markings are read from the upscaled photos.

What is on the board:
- Large perfboard, about 20 cm along the connector side by the ruler in the photo. DIN 41612
  connector along the left edge, a 2 × 10 pin header at the top edge, 3 mounting standoffs.
- **8 × SN74HCT573N** octal transparent latches in DIP-20, next to the connector, each with a
  decoupling capacitor. That gives 64 latched 5 V outputs: enough for BA0..31 plus strobes/control.
  Driving HCT inputs from 3.3 V works (V_IH = 2.0 V) and the outputs are full 5 V.
- **2 × blue 8-channel level-shifter breakouts** (VA/VB, A1..A8/B1..B8, OE). They look like
  TXS0108E modules **[verify]**. 16 channels match BD0..15.
- Electrolytic bulk capacitor and a few small parts near the breakouts. Wire-wrap or point-to-point
  wiring from the connector to all chips.

Not known yet (ask/measure): what the 2 × 10 header carried (link to the BBB?), whether the BBB
side used GPIO bit-banging or GPMC, which connector rows were wired, and how far bring-up got.

Lessons used in [10_spi_bus_engine.md](10_spi_bus_engine.md):
1. The 5 V side (~80 signals) is what made the build tedious. It goes on a PCB, and the host link
   is reduced to SPI.
2. Auto-direction shifters (TXS0108E) are unsuitable for BD0..15. They have weak one-shot-assisted
   drive and are known to misbehave with TTL loads, pull-ups and long wires. Use direction-controlled
   SN74LVC16T245 (07 §4).
3. The async bus timing (`_DSACK` wait, bus-error timeout, serial pulses) must come from hardware
   (CPLD/FPGA or PRU), not Linux GPIO.

## 2. Scope identity (to fill in)
- Acquisition board label / revision (9614 / 9615 / 9616, rev "B"?):
- DIP switch S6503 and straps T1..T9 (photo):
- Front-panel boards:
- CRT / PS9611 wiring:

## 3. Acquisition-board receivers of CPU-driven J6500 lines (9615-3 schematic audit, 2026-10-23)

Source: `manuals/Schematics/9615-3/F9615-3 Schematic.pdf` (scanned, no text layer), sheets read visually:
uP CONTROL 1/4–4/4 (PDF pages 2–5) and TIMEBASE 2/6–6/6 (PDF 54–58). PDF page map: 1 top level,
2–5 uP control, 6–19 front-end controls/trigger, 20–35 front-end channels A–D, 36–38 ADC system,
39–42 ADC control, 43–46 ADC channels, 47–53 ADC memory, 54–58 timebase 2/6–6/6.
**Timebase 1/6 and ADC memory channel B 1/2 are missing from the PDF.**

Question: can a 3.3 V output (V_OH ≈ 2.9–3.3 V) drive each receiver? TTL-threshold inputs (V_IH 2.0 V)
are fine. HC/CMOS inputs (V_IH ≈ 3.5 V at 5 V) are not.

| CPU-driven line(s) | Receiver(s) | Family | 3.3 V OK |
|---|---|---|---|
| BD0..15 (writes) | A6511/A6512 SM74ABT245 | ABT | yes |
| BA0–6, BA17 | A6522 SM74ABT244 (AH0-3, AS0-1, HM_R) | ABT | yes |
| BA1–6 | A6534 SM74HCT365 (AC1-6) | HCT | yes |
| BR_W | A6513 SM74ABT244 (CR_W, XR_W); A6511/12 DIR | ABT | yes |
| `_STRA`, SDWA, BCK, `_SCKA` | A6513 SM74ABT244 → re-buffered `_STRA`, SDWA, BCK, `_SCKA_UP/FE/HSY/TR/DAC/ADC` (22 Ω) | ABT | yes |
| `_STRA` (also) | A6503/A6524 74HCT138 E1, A6504/A6531/A6532 74HCT165 S/L | HCT | yes |
| BA12–BA16, BA10–11 | A6501 74HCT251, A6503/A6524 74HCT138, A6530 74HCT139 | HCT | yes |
| `_SCBA` | A6518 74HCT00 | HCT | yes |
| **BA8, BA9, BA10** | **A6509 SM74HC4351** (I²C selector S0–S2) | **HC** | **no → 5 V buffer** |
| BA1 | A6510 PCD8584 A0 (via R6518) | NMOS/CMOS, thresholds not confirmed | buffered to be safe |
| BA0–25, `_BAS`, PP1, PP2, HBCKC, CK32K, `_RESET`, DR_W | A6528/A6526 MTC428 = Lattice ispLSI1048E-125 (5 V) | TTL inputs | yes |
| BA0, BA1, `_RESET` (via HC125) | A5518 MCG426 (timebase 2/6) A0/A1 | LeCroy ASIC; its data pins are fed by ABT245 → TTL-compatible **[inferred]** | yes |
| BA0–BA4, `_RESET` | A5532 MST429A (timebase 4/6) A0–A4, RESETN | ASIC, same argument **[inferred]** | yes |
| **`_RESET`** | **A5524 SM74HC125** (timebase 2/6, MCG426 reset path) | **HC** | **no → 5 V buffer** |
| `_RESET` | A5511 74HCT273 CLR (timebase 5/6), PCD8584 RESET (1 k) | HCT | yes |
| BCK | A5517 74HCT74 CLK (timebase 5/6) | HCT | yes |

- `_BDS`, `_BUD`, `_BLD`, `_BWT1..4`, `_BCK` and BA26–31 have no receiver on the sheets that survive.
  They may go to the missing TIMEBASE 1/6 page (probably MTB411), or be unused.
  - [measured 2026-12-13, docs/12 §11.3] The byte strobes are not used: every register is a byte port on BD15..8
    selected by the address, BA0 included, and a 16-bit write stores its upper byte only.
- No pull-ups to 5 V were found on CPU-driven lines. The only one seen is R6522, a 10 k **pull-down**
  near BR_W/`_BLD` (sheet 1/4). A 10 000 µF bulk capacitor C6501 sits on the +5 V input.
- Lines driven by the acquisition board towards the CPU (`_DSACK0/1` from MTC428/PCD8584, `_ITMB`,
  `_INT4`, `_FAST`, SDRA from 74HCT251, BD on reads from ABT245) are 5 V push-pull or open-drain. The
  CPU side therefore needs 5 V-tolerant inputs and its own pull-ups.
- Consequence for rev B of the board (docs/11): the CPLD drives everything directly, except BA1, BA8–10,
  `_RESET` and BCK/`_BCK`, which go through a 5 V 74AHCT541.
