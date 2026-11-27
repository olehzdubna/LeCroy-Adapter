# 11 — BBB host board, 100 × 100 mm (rev B: BBB + PRU + 5 V-tolerant CPLD)

Status: **superseded by rev C ([12_gpmc_board.md](12_gpmc_board.md), GPMC + 74-series logic, no CPLD), 2026-10-23.**
Design generated but not fabricated; kept for reference.
KiCad project: `hw/lc584bbb/`. Rev A (MachXO2 FPGA + 7 level translators, SPI link of doc 10) did not
route well and was replaced. Its sources are kept in `hw/lc584bbb_revA_mxo2/`.

## 1. Decisions (from the user, 2026-10-23)

| Topic | Decision |
|---|---|
| Backplane | Plugs straight into the acquisition board J6500 with a **96-pin right-angle DIN 41612 male** (type C, rows a/b/c), the same connector type as the old breadboard |
| BBB | Mounted **below** the board, cape style |
| Orientation | J1 on the bottom edge. Bus logic sits **between the BBB and J1**. The 20-pin front-panel header J2 is on the left edge **facing the front panel like the original J2** (original 9601 layout: J7 bottom edge, J2 left edge near the top; the breadboard had the same arrangement) |
| Capture | **Build first.** Logic-analyser headers reserved (J3, J4) |
| Bus engine | **CPLD instead of FPGA, no level translators** → Lattice **LC4256ZE** (the XC95288XL is obsolete and has no stock) |
| PRU | The BBB **PRU0** does the sequencing and the bit-serial frames |
| BOM | Checked against Digi-Key (§8) |

## 2. Architecture

```
 BeagleBone Black (below)                                  this board                          acq board
 ┌────────────────────────┐   P9_31/29/28 SCLK/MOSI/CS ┌────────────────────┐  BA0,2-7,11-28, BD0-15,
 │ PRU0: queue, polls,    │──────────────────────────▶│ LC4256ZE CPLD       │  strobes, PP, BWT, CK32K,
 │ scripts, serial frames │◀── P9_24 MISO ── U4 ◀──────│ 68k bus cycles,     │◀═══ inputs (5 V tolerant) ═══▶ J1/J6500
 │                        │◀── P9_15 IRQ ─── U4 ◀──────│ DSACK/timeout,      │──▶ U2 74AHCT541 ──▶ BA1, BA8-10,
 │                        │                            │ address counter     │       (5 V)         _RESET, BCK, _BCK
 │  P9_30/27 _SCKA, SDWA  │──────────────────────────────── U3 74AHCT541 (OE from CPLD) ──────────▶ serial lines
 │  P9_11/13 _STRA, _SCBA │──────────────────────────────▶      (5 V)
 │  P9_26 SDRA            │◀── U4 ◀─────────────────────────────────────────────────────────────── SDRA
 │ Linux: SPI0 + GPIO+PWM │──▶ U9 16T245 (VCCA = BBB 3.3 V) ──▶ J2 front panel (68HC05)
 │ I2C2                   │──▶ DS3231 RTC (32 kHz → CPLD → CK32K), 24LC256 cape EEPROM
 └────────────────────────┘
```

- **CPLD drives the backplane directly.** LC4256ZE I/O is 5 V tolerant when VCCO = 3.3 V (DS1022). At most
  64 pins may see more than 3.6 V; this design has 27 (BD0–15, 10 inputs, `_FIN`). The 9615 audit
  ([hw_notes.md](hw_notes.md) §3) shows TTL-threshold receivers everywhere, except:
  - 74HC4351 on BA8–10;
  - 74HC125 on `_RESET`;
  - PCD8584 A0 on BA1, whose thresholds are not confirmed.
  These lines, plus BCK/`_BCK` for clean 5 V clock edges, go through U2 (74AHCT541, 5 V).
- **BA29 = 1, BA30 = BA31 = 0** for every firmware address (0x23…, 0x28–0x2B…, 0x34…), so they are tied
  with 1 k resistors. This saves three CPLD pins.
- **PRU0 = sequencer.** The command set of doc 10 §3.3 (PAGE/RD/WR/RDBLK/POLL/SER/DELAY/WAIT_IRQ/SYNC)
  runs in PRU firmware, with the queue in PRU RAM fed by Linux (remoteproc/rpmsg or shared memory):
  - **Bus cycles:** the PRU talks to the CPLD over a bit-banged SPI link (§4). The CPLD has no RAM, so
    the queue cannot live there.
  - **Serial frames:** the PRU clocks `_SCKA`/SDWA itself from fast PRU pins. `_STRA`/`_SCBA` go out on
    GPIO0 pins, which the PRU drives over OCP (~0.1–0.3 µs latency, uncritical for strobes). SDRA is read
    back through U4. Before a frame the PRU sends SETADDR to the CPLD, so BA10–16 select the device as on
    the original board. U3 gates the serial lines onto the backplane; its OE comes from the CPLD, so the
    lines are tri-stated (5 V pull-ups → idle high) until the host enables the backplane.
- **Front panel on Linux.** SPI0 (`_SFPR`, SDWD, SDRD, `_SCKD`), GPIO (`_CPFP`, `_FPRT`, `_RESET`, `_SLED`,
  `_FPCP`, `_BOOT`) and EHRPWM2A for the 4 MHz CK4M, at 5 V levels through U9.
- **Power sequencing.** The acquisition board drives 5 V into CPLD inputs as soon as it is powered, and the
  CPLD must not see 5 V while unpowered (hot-socket spec: V_IN − VCCO ≤ 3.6 V). So the 3.3 V and 1.8 V LDOs
  run from J1 +5 V **unconditionally**. Every signal into the BBB passes through U4 (74LVC125A, powered from
  the BBB's own 3.3 V, Ioff), so the BBB is never back-powered. BBB → board signals are plain 3.3 V outputs.

## 3. Board

- 100 × 100 mm, 4 layers: F.Cu, In1 GND, In2 +3V3 plane with a +5V region (right part: U2/U3, power entry,
  J1 VCC, P9_5/6), B.Cu. The board has the cape notches over the BBB RJ45/DC jack.
- **Top:** J1 on the bottom edge; U1 CPLD directly above J1 (pins 1–2 mm from the connector rows); U2/U3 to
  its right; LDOs, polyfuse, TVS and bulk capacitor at the right; J2 + U9 at the top left; LA headers J3/J4
  on the left edge; RTC/EEPROM/coin cell, JTAG J5 and debug J6 over the BBB area.
- **Bottom:** resistor arrays and decoupling only, outside the BBB outline. P9 (pins 1–32, 2×16) and P8
  (pins 1–20, 2×10) headers have their bodies on the bottom (footprints `BBB_Header_2x16/2x10_BottomMount`).
  Short headers keep the area between the BBB rows free. The BBB is held by M3 standoffs at H1–H4.
- BBB geometry from the FlyingBone BBB module — **[verify]** with a 1:1 print and a real BBB.

## 4. CPLD ↔ PRU link (to be detailed with the RTL)
- SPI mode 0, PRU master, bit-banged at about 20 MHz (PRU 200 MHz, ~10 instructions per bit).
- Commands, all byte-oriented:
  - SETADDR (BA0–28 + PP1/PP2 mode);
  - WR8/WR16 (optional address post-increment);
  - RD8/RD16, where the CPLD returns a status byte with a ready bit, then data, and the PRU keeps clocking
    until ready;
  - RDBLK (streamed 16-bit reads with prefetch);
  - REG read/write: CTRL = backplane enable / `_RESET` release / SER_OE / timeout / BWT taps;
    STATUS = BERR, IRQ raw/pending.
- `F_IRQ_N` (via U4 → P9_15) signals interrupts (`_ITMB`, `_INT4`, `_FAST`) and is level-sensitive.
- The CPLD has 3 spare lines to the BBB (P9_12/14/16) and 6 debug pins on J6.

## 5. Pin plans
- CPLD pins: generated by `circuit.py`, which matches nets to pins by angle around the package and keeps
  the 10 input-only pins for inputs. Saved in `hw/lc584bbb/assign.json`; this also gives U2/U3 channels.
- BBB pins (**[verify]** every mode against the BBB SRM pin-mux tables):

| P9 | Use | P8 | Use |
|---|---|---|---|
| 31 / 29 / 28 | PRU r30_0/1/3: link SCLK / MOSI / CS | 7–10 | GPIO2_2/3/5/4: CPLD JTAG TCK/TMS/TDI/TDO (TDO via U4) |
| 30 / 27 | PRU r30_2/5: `_SCKA` / SDWA | 11–14 | GPIO: FP `_CPFP`, `_FPRT`, `_RESET`, `_SLED` |
| 24 | PRU r31_16: MISO (via U4) | 15, 16 | GPIO: FP `_FPCP`, `_BOOT` (inputs) |
| 11 / 13 | GPIO0_30/31: `_STRA` / `_SCBA` | 19 | EHRPWM2A: CK4M (4 MHz) |
| 15 / 26 | GPIO1_16 / GPIO0_14: IRQ / SDRA (via U4) | 1, 2 | GND |
| 23 | GPIO1_17: CPLD logic reset | | |
| 12 / 14 / 16 | spare BBB ↔ CPLD | | |
| 17 / 18 / 21 / 22 | SPI0: FP `_SFPR` / SDWD / SDRD / `_SCKD` | | |
| 19 / 20 | I2C2: RTC, cape EEPROM | | |
| 3, 4 / 5, 6 | BBB 3.3 V (U4, U9 VCCA) / +5 V to the BBB | | |

- HDMI **audio** must be disabled (P9_28/29/31 are McASP0); HDMI video stays. P9_25 (audio oscillator) is
  not used.

## 6. Logic-analyser headers (5 V levels, 100 Ω isolation at the bus)

| Header | Pins 1–16 | 17–20 |
|---|---|---|
| J3 "LA_BUS" | `_BAS` `_BDS` `_BUD` `_BLD` BR_W `_DSACK0` `_DSACK1` `_BWT1` `_BWT2` `_BWT3` `_BWT4` PP1 PP2 BCK `_RESET` `_FIN` | GND |
| J4 "LA_SER" | `_SCKA` SDWA SDRA `_STRA` `_SCBA` `_ITMB` `_INT4` `_FAST` LINE BA8 BA9 BA12 BA13 BA14 BA15 BA16 | GND |

## 7. Files (`hw/lc584bbb/`)

| File | Role |
|---|---|
| `circuit.py` | single source: parts, nets, MPN/Digi-Key, CPLD and buffer pin assignment |
| `placement.py`, `geom.py` | main-part placement, BBB geometry; pad geometry (checked against pcbnew) |
| `cpld_tq144.json` | LC4256ZE TQFP-144 pin table (from DS1022) |
| `gen_sch.py` / `gen_pcb.py` / `route.sh` / `finish_pcb.py` | schematic / board + placement / Freerouting / silkscreen + stitching |
| `bom.py` → `bom.csv`, `assign.json` | BOM with Digi-Key PNs; pin assignment |
| `cpld/lc584bbb_pins.csv` | CPLD port → pin / bank / GLB-macrocell table for the RTL constraints |

```
cd hw/lc584bbb; T=<KiCad 10 tools>
python3 circuit.py && $T/kpy gen_sch.py && $T/kpy gen_pcb.py && ./route.sh && python3 bom.py
```

## 8. BOM and Digi-Key availability (checked 2026-10-23, digikey.com.mx)

| Item | Part | DK PN | Stock |
|---|---|---|---|
| CPLD | Lattice LC4256ZE-7TN144C | 220-1376-ND | 100 ($27.45) |
| 5 V buffers ×2 | TI SN74AHCT541PWR | 296-1120-1-ND | 46,226 |
| BBB input buffer | TI SN74LVC125APWR | 296-1222-1-ND | 6,363 |
| FP translator | TI SN74LVC16T245DGGR | 296-20631-1-ND | 1,805 |
| LDOs | Diodes AP2112K-3.3TRG1 / -1.8TRG1 | …DICT-ND | 423 k / 100 k |
| DIN 41612 C96 male R/A | Harting 09031966921 | 1195-1155-ND | 10,065 |
| BBB headers | Samtec TSW-116-07-G-D (P9) / TSW-110-07-G-D (P8) | 612-TSW-116-07-G-D-ND / 612-TSW-110-07-G-D-ND | 282 / 2,549 |
| RTC, EEPROM, osc, passives, headers | as in rev A (DS3231SN#, 24LC256, SiT8008 64 MHz, Yageo/Murata/KEMET caps, Panasonic ERJ-3EKF, Bourns CAY16) | see `bom.csv` | in stock |

`hw/lc584bbb/bom.csv` has every line. Not on the board: the CR2032 cell, 4 M3 standoffs (about 11 mm
**[verify]**), and the BBB.

## 9. Status of checks
- ERC: no errors. 5 warnings, all from unused front-panel input channels deliberately tied to GND.
- Placement DRC: no courtyard, clearance or pad conflicts.
- Routing: see §10.

## 10. Routing
(filled in after the Freerouting run)

## 11. Open items before ordering
1. Check the BBB geometry and every P8/P9 pin-mux mode (SRM). Disable HDMI audio in the device tree.
2. Check J1's position on the board edge, mechanical support, and J2 keying.
3. The missing TIMEBASE 1/6 sheet: confirm on the real board that nothing on `_BDS/_BUD/_BLD/_BWT`/BA26–31
   needs CMOS levels (a meter probe from J6500 to the receiving IC is enough).
4. CPLD RTL and PRU firmware: protocol §4 and command set doc 10 §3.3.
