# CPU board <-> acquisition board interface (from schematics)

Sources: CPU board `manuals/Schematics/S9601-11.pdf` (9601-1 processor card rev H, 9 sheets),
acquisition main board `manuals/Schematics/9615-3/F9615-3 Schematic.pdf` (S9615-3, 58 of 60 sheets;
sheets "Timebase 1/6" and "ADC memory channel B 1/2" are missing). These are LC684 / LC554-564
drawings; the LC584 uses the same architecture (firmware addresses match exactly — see §3).

## 1. Physical connector

CPU board **J7** = 5x32 DIN 41612 male (rows Z,A,B,C,D). Acquisition board **J6500** = 3x32 female
(**rows A,B,C only**). Rows D and Z (raw PPC 60x bus BE0-31, TT0-4, _TS, _TA, _TEA, _BR/_BG, _ABB,
SIZ0-2, JTAG, INT0/_INT1) are therefore **not used by the acquisition board** (they serve a test probe).

| Pin | Row C | Row B | Row A |
|---|---|---|---|
| 32 | _CPU (GND on acq side = CPU present) | GND | GND |
| 31 | BD15 | HBCKC (CPU bus clock C) | BD14 |
| 30 | BD13 | _FIN | BD12 |
| 29 | BD11 | _FAST | BD10 |
| 28 | BD9 | _ITMB (timebase IRQ, L6) | BD8 |
| 27 | BD7 | _INT4 | BD6 |
| 26 | BD5 | BA0 | BD4 |
| 25 | BD3 | _DSACK0 | BD2 |
| 24 | BD1 | _DSACK1 | BD0 |
| 23 | _BAS (address strobe) | _BUD (upper data strobe) | BR_W |
| 22 | _BDS (data strobe) | _BLD (lower data strobe) | _RESET |
| 21 | PP1 | BA1 | BA30 |
| 20 | BA28 | BA2 | BA29 |
| 19 | BA26 | BA3 | BA27 |
| 18 | _BWT1 | BA4 | _TA (CPU side: _AACK) |
| 17 | _BWT2 | BA5 | _DBB |
| 16 | _BWT3 | BA6 | PP2 |
| 15 | _BWT4 | BA7 | BA31 |
| 14 | BCK | BA8 | BA17 |
| 13 | _BCK | BA9 | BA18 |
| 12 | CK32K (RTC 32 kHz) | BA10 | BA19 |
| 11 | LINE (mains sync) | BA11 | BA20 |
| 10 | _SCBA (serial, "CBA") | BA12 | BA21 |
| 9 | SDRA (serial read data, acq->CPU) | BA13 | BA22 |
| 8 | SDWA (serial write data) | BA14 | BA23 |
| 7 | _SCKA (serial clock) | BA15 | BA24 |
| 6 | _STRA (serial strobe) | BA16 | BA25 |
| 5 | VCC (+5 V, from acq board) | VCC | VCC |
| 4 | VEE | VEE | VEE |
| 3 | +15 V | +15 V | +15 V |
| 2 | -15 V | -15 V | -15 V |
| 1 | GND | GND | GND |

(Row assignment for C6..C9 read from CPU-side J7: C9 SDRA? — on CPU side C10=SCBA, C9=SDRA, C8=SDWA,
C7=_SCKA, C6=_STRA; acq side buffers them through A6513 74ABT244. Verify with a meter.)

Power flows **from the acquisition board to the CPU board** (Vcc, ±15 V). All logic is 5 V TTL.

## 2. Bus protocol (what a replacement must generate)

- 68030-style asynchronous bus produced by the MC68150 bus sizer: address BA0..BA31 (only ~BA0-25
  + BA26-31 decoded), 16-bit data BD0..15, strobes _BAS / _BDS, byte lanes _BUD/_BLD, direction BR_W,
  acknowledge **_DSACK1/_DSACK0** driven by the acq board (MTC428 CPLDs), 16 MHz bus clock (BCK/_BCK, HBCKC).
- CPU side times out with bus error after ~153 wait states (GAL RETINE). _BWT1..4 = wait-state count
  lines from CPU decode.
- Address decode on the CPU board: GAL A20 GRANDS-B decodes BA23, BA25–29 into the acquisition-board window
  selects PP1/PP2 and the CPU-board selects. The bit-serial window 0x3440_xxxx is a CPU-board peripheral
  (`_SSER`) and does not use PP1/PP2. See §3.1.
- Interrupts to CPU: _ITMB (timebase, uPD71059 level 6), _INT4 (level 4), plus level 0 acq board
  (which pin: probably _FIN or _INT4 — confirm on CPU sheet 9 uPD71059 inputs: INTP0.._INTP7 are
  _INT1, _INT2, _INT3, _INT4, _IRTC, _ITMB, _ITST, ...).

## 3. Acquisition-board address decode (sheet uP CONTROL 2/4) — matches firmware getters

### Bit-serial READ (74HCT251 A6501, sel = BA12..BA14, /OE = BA15) -> SDRA
| Firmware addr | sel | Signal | Source | Firmware object |
|---|---|---|---|---|
| 0x3440_0000 | 0 | OVFEOR | OR of _OVFE_A.._E (50 Ω overload) | Ser_OVFEOR / Ser_SDRAD |
| 0x3440_1000 | 1 | MSTVAL | MST429 validation status | mst429_status_MSTVAL / Ser_OVHAMOR |
| 0x3440_2000 | 2 | (WDOG ADC INT/DO) | ADC0858 watchdog ADC | Ser_WDOGINT |
| 0x3440_3000 | 3 | MSTTR (jumper S6500: MSTODDTR A / MSTTR B) | MST429 trigger status | mst429_status_MSTTR |
| 0x3440_4000 | 4 | SDROV | 74HCT165 A6504: _OVFE_A..E, _PPOFF | Ser_SDROV |
| 0x3440_5000 | 5 | SDRPS | 74HCT165 A6531: straps T1..T9 (board population) | Ser_SDRPS |
| 0x3440_6000 | 6 | SDRPJ | 74HCT165 A6532: DIP switch S6503 (10 pos) | Ser_SDRPJ |
| 0x3440_7000 | 7 | (MSTTR/ODDTR via S6500) | | |

### Bit-serial WRITE strobes (74HCT138 A6503: A=BA12..14, E1=_STRA, /E2=BA15, E3=BA16)
| Addr | Strobe | Target |
|---|---|---|
| 0x3441_0000..3000 | _TRFE_A.._TRFE_D | front-end shift registers ch A..D (relays, gain, BWL) |
| 0x3441_4000 | _TRFE_E | external-trigger front end |
| 0x3441_5000 | _TRTV_E | TV trigger |
| 0x3441_6000 | _TRSY | HSY430 switchyard (channel combine) |
| 0x3441_7000 | _TRPRG | -> A6518 gates -> _SCBA (program/config strobe; Ser_TRPRG) |

### Bit-serial WRITE strobes (74HCT138 A6524: A0=BA12, A1=BA13, A2=BA16, E1=_STRA, /E2=BA14, E3=BA15)
| Addr | Strobe | Target |
|---|---|---|
| 0x3440_8000..B000 | _TRAD_A.._TRAD_D | ADC/HAM435 per channel |
| 0x3441_8000 | _TRAD | ADC common |
| 0x3441_9000 / 0x3441_A000 | _TRAD_AB / _TRAD_CD | ADC pairs |
| 0x3441_B000.. (Y7) | -> 74HCT139 A6530 (A0=BA10, A1=BA11): | |
| 0x3441_B000 | _TRDAC_AB | precision DAC / S&H array ch A/B |
| 0x3441_B400 | _TRDAC_CD | DAC ch C/D |
| 0x3441_B800 | _TRDAC_E | DAC ext/trigger |
| 0x3441_BC00 | _TRCAL | calibration source |

Serial clock _SCKA is fanned out per group: _SCKA_UP, _SCKA_FE, _SCKA_HSY, _SCKA_TR, _SCKA_DAC,
_SCKA_ADC (sheet 2/4, A6513 + resistors). Protocol (manual §4.1): each CPU access to the serial window
shifts one bit (byte MSB, read bit returns on BD15), _STRA latches/strobes the selected device.

### 3.1 Parallel windows: PP1/PP2 and MTC428-1 (added 2026-10-25)

Sources: CPU board S9601-11 sheet 7 ("PERIPHERALS SELECTOR"); acquisition board 9615-3 uP CONTROL 3/4
(PDF page 4); firmware address map from docs/01 §4 and §6.

**CPU board.** PP1 and PP2 are outputs of GAL **A20 GRANDS-B**.
- Inputs: MAP1, BA29, BA28, BA27, BA26, `_ABB` (RC-delayed, R271/C145), BA25, BA23, MAP0, SWAP. BA24 is not an input.
- Outputs: PP1 (pin 12), PP2 (13), `_CPUPER`, `_SDRAM`, `_SVGA`, `_SMCD`, `_SFEP`, DRASD.

**Where MAP0, MAP1 and SWAP come from (traced 2026-10-28, S9601-11 sheets 5–7):**
- **MAP1 = net BP98, MAP0 = BP96.** Both are outputs of **A16 74HCT174** (sheet 6, memory-card area).
  - Clock: `_SCONM`. Clear: `_RESET`, so MAP = 00 after reset.
  - D0..D5 = BD15..BD10. It is an 8-bit port on BD15..8, written at **0x3470_0001**.

  | Bit of 0x3470_0001 | BD | A16 | Signal |
  |---|---|---|---|
  | 7 | BD15 | Q0 | EPPP (memory-card Vpp) |
  | **6** | BD14 | Q1 | **MAP1** |
  | 5 | BD13 | Q2 | MCIEN → CARDAN-B |
  | 4 | BD12 | Q3 | MCIO → CARDAN-B |
  | 3 | BD11 | Q4 | → A15 HCT02 inverter → `_MCREG` |
  | **2** | BD10 | Q5 | **MAP0** |

- **The boot code confirms it [read]:** `FUN_2c74` keeps a shadow at 0x1B92C and changes only mask 0x44 (bits 6 and 2).
  `boot_dram_size` (0x2CA0):
  1. sets MAP = 11;
  2. writes markers 8/16/32/64/128 at n MB and checks address 0 for aliasing;
  3. probes 0x0800_0000 with 0x55AA, then sets MAP:

  | Result | MAP | DRAM size |
  |---|---|---|
  | 0x0800_0000 does not hold 0x55AA | 00 | n MB |
  | alias at 8 MB | 01 (0x04) | 16 MB |
  | alias at 32 MB | 10 (0x40) | 64 MB |
  | otherwise | 11 (0x44) | 256 MB |

  So **MAP1:MAP0 is the DRAM bank-size code**: where slot B starts, for `_SDRAM`/DRASD **[inferred]**. It is not
  an acquisition-window setting.
- **SWAP = net BC29** (sheet 5, "Debug option").
  - Normally pulled low through solder jumper S9 position A (510 Ω). J6 jumper D (pins 7–8) ties it to VCC.
  - S9 position B would take it from A69 HCT74. That flip-flop, push-button S10 and R280/R281/C149 are all "NO"
    (not fitted) parts.
  - SWAP reads back on **0x3470_0001 bit 6** through A12 74HCT244 (`_STATM`). The same status byte has
    bit 7 `_BYIR`, bit 5 `_MON` (J6 F, the debugger jumper) and bit 4 CK32K.
  - It probably swaps the boot/flash mapping (`_SFEP`) **[inferred]**.
- **For a GRANDS-B dump:** in normal running, MAP is one of 00/01/10/11 by DRAM size, and SWAP = 0. Sweep all 10
  inputs anyway (1024 vectors). PP1/PP2 should not depend on MAP or SWAP; the dump will show whether they do.

PP1/PP2 are therefore pure address decodes, gated by the boot-map inputs (MAP0/1, SWAP). The CPU-board
peripherals are decoded in three stages:

| Stage | Part | Enable | Address input | Outputs |
|---|---|---|---|---|
| 1 | A20 GRANDS-B (GAL) | – | BA23, BA25–29 | PP1, PP2, `_CPUPER`, … |
| 2 | A29 PETITS-C (GAL) | `_CPUPER` | BA20–24 | `_SLCP`, `_SNVR`, `_SCST`, `_SMCD`, `_SFEP`, `_MCRDY`, `_DSACK0` |
| 3 | A30 74F138 | `_SLCP` | BA20–22 | `_SINTC` 0x3400, `_INTA` 0x3410, `_SDST` 0x3420, `_SPER` 0x3430, **`_SSER` 0x3440**, `_SPRF` 0x3450, `_SFEP2`, `_SFEP1` |
| 3 | A22 74F138 | `_SCST` | BA0, BR_W | `_SCONF`, `_SCONM`, `_STATF`, `_STATM` |

These are exactly the CPU-board addresses in docs/01 §7.

**Acquisition board.** PP1 (pin 84, IN6) and PP2 (pin 110, IN7) go only to **MTC428-1 (A6528)**, which is the
board's parallel address decoder.
- Inputs: PP1, PP2, BA0–25, `_BAS`, DR_W.
- Chip selects: `_SIIC`, `_SMST`, `_SMTB`, `_SMCG`, `_SWRG`, `_GDE`.
- Bus acknowledge: `_DSACK0`, `_DSACK1`.
- Selects passed to MTC428-2 (A6526): SMAM, SBUF, `_SSP`.
- Buffer-DRAM controls: BMEM, BMDATA, BMD0/1, MDPA, BMREF, CEAD, IAMEM, MCH0/1, AL1–14.

MTC428-2 does not see PP1/PP2.

The firmware uses exactly two parallel windows on the acquisition board:

| Firmware window | BA29 28 27 26 25 \| 24 | CPU decode | MTC428-1 output → device (firmware use) |
|---|---|---|---|
| 0x2300_0000–0x234B_FFFF | 1 0 0 0 1 \| 1 | PP (one of the two) | SMAM → HMM436/MAM424 acquisition memories 0x2300–0x231F [inferred from the name]; `_SIIC` → PCD8584 0x2341; `_SMST` → MST429A 0x2342; `_SMTB` → MTB411A 0x2343; `_SMCG` → MCG426 0x2344; `_SWRG` → CALOSC/BEEP write register 0x2346 [inferred]; MTC428 internal registers 0x2349 (signature 0x96 at +7); `_GDE`, `_SSP` → probably MNX427 0x2348 / MDA430 0x234A or the unused 0x2340/45/4B getters [open] |
| 0x2800_0000–0x29FF_FFFF | 1 0 1 0 0 \| x | PP (the other) | SBUF + BMEM… → buffer DRAM, 4 MB per channel (BA23/BA24 = channel) |
| 0x3440_0000–0x3441_FFFF (bit-serial) | 1 1 0 1 0 \| 0 | `_CPUPER` → `_SLCP` → `_SSER` | none: a CPU-board peripheral that drives `_SCKA`/SDWA/`_STRA`/`_SCBA` and BA12–16 |

The `_SIIC`…`_SMCG` order (nets 171–174) matches 0x2341–0x2344, and the firmware getters for both windows
(`bb5dc`…`bb894`, docs/01 §6) cover nothing else. So **PP1/PP2 are the "register window" and "buffer-memory
window" selects**. On the 9374, C21 (`_CCPU`) was the sole enable of the main-board decoder (docs/09).

**Alternative considered (2026-10-28): PP1/PP2 as per-channel buffer-memory selects.** Evidence against:
- The channel lives in BA24:BA23 (0x2800_0000 + ch·0x80_0000).
- GRANDS-B has BA23 but **not BA24**, so it cannot decode four channels.
- MTC428-1 already receives BA0–25, BA23/24 included, and itself produces the buffer-DRAM channel lines MCH0/1.
- GRANDS-B's odd address inputs BA23/BA25/BA27 match the DRAM bank boundaries for MAP = 01/10/11 (8, 32, 128 MB).
  That explains why it needs BA23 without a channel function **[inferred]**.

It is still not proven: the GAL dump or a logic-analyser capture during a 4-channel readout would settle it. **The
rev C/D board works either way**, because PP1/PP2 are software CTRL bits. Only the driver would then set PP per
channel. Bring-up test: with each PP setting, write/read a distinct pattern at 0x2800_0000, 0x2880_0000,
0x2900_0000 and 0x2980_0000, and see which windows answer.

**Answered for the register window (2026-12-12, rev D board in the LC584, docs/12 §11.2): PP1 = 1, active high,
PP2 = 0.** With PP2 alone, or neither, the MTC428 is silent. It answers +06 = 0x1d (the later programming, no 0x96 at
+07) and takes the firmware's 0x0A write test at +08. **The buffer window is PP1 = 1 and PP2 = 1**: PP = 00, 10 and 01
leave 0x2800_0000 silent, and with both set all four channel buffers pass the firmware's pattern test. So PP1 means
"acquisition-board access" and PP2 "buffer rather than registers". That fits GRANDS-B telling 0x23xx from 0x28xx
by BA27. Buffer reads return the previous access's word, the MTC428's read latch (docs/12 §11.2).

**Register width (2026-12-13, docs/12 §11.3):** every chip in the register window is a byte port on BD15..8, and
`_BUD`/`_BLD`/`_BDS` are not used. Word registers are written and read as bytes, high byte at the lower address.

Before that, the open question was which PP is which, and the active level. The GAL equations are not on the
schematic. Three ways to settle it:
1. Read GRANDS-B (A20) in a GAL programmer, if its security fuse is not blown.
2. Capture PP1/PP2 with a logic analyser on the original board. `tools/lc584_test/pp_probe` is a floppy-booted test program that loops reads of the register window and the four channel buffers in timed phases, for a plain scope (README there).
3. Bring-up test on the rev C board, where PP1/PP2 are CTRL bits 4/5:
   - set PAGE = 0x2349 and read 0x2349_0007 with PP = 01, then PP = 10;
   - the right setting answers with `_DSACK` and 0x96 (the MTC428 signature, docs/01 §6);
   - then check the buffer window with a write/read pattern at 0x2800_0000 using the other setting;
   - avoid PP = 11 until the decode is known: two windows could drive DD0–15 at once.

### Other on-board devices on the uP-control sheets
- **I2C**: PCD8584 controller A6510 (_SIIC, DD8..15, A0=BA1) + 74HC4351 selector A6509 (S0..2=BA8..10)
  -> SSDA_A.._D (probes ch A..D), SSDA_E, SSDA_P, SSDA_I, SSDA_S; two 24LC16 EEPROMs on SSDA_S and
  SSDA_I (calibration / board data likely).
- **Watchdog ADC** ADC0858 A6515 (serial, _SCKA_UP/SDWA): inputs PRG_A..E, PRG_P (probe sense via
  78L05 reference) and THAM (thermistor) — probe detection + temperature.
- PIC16C74 A6536 footprint marked NOSM (not mounted).
- **MTC428-1 / MTC428-2** = Lattice ispLSI1048E-125 CPLDs (ISP header J6501) — parallel decode:
  _SIIC, _SMST (MST429A), _SMTB (MTB411A), _SMCG (MCG426), _SWRG, _GDE, _DSACK0/1, buffer-memory
  control (BMEM, BMDATA, BMD0/1, MDPA, BMREF, CEAD, IAMEM, MCH0/1, HRST*, CH_A..D, XST, XCEN, ...),
  32Kx8 SRAM A6533. Parallel data path BD0..15 <-> DD0..15 via 74ABT245 (A6511/A6512).
