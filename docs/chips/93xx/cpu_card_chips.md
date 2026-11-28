# CPU-card chips seen by 6.7.0: MDS410, MNX401 (CPU side), others

Status: reference, 2026-11-16; §4 checked against LeCroy's PAL listings 2026-11-27. View: 6.7.0 I/O references (`extracted/93xx670/io_refs.txt`), docs/15 §2, the 9304
manual 4-1/4-3. Tags: **[read]**, **[schematic]**, **[inferred]**, **[open]**.

These chips sit on the original CPU card, so they never reach main-board J1. The BBB adapter replaces them (HDMI
display, software min/max). They are listed so that 6.7.0 accesses to 0x01xx_xxxx are not mistaken for main-board
registers.

## 1. MDS410 display processor, 0x0150_0000..0F

- Graphics gate array (manual 4-1; 9374: 48 MHz pixel clock) [schematic].
- 6.7.0 accesses every byte offset 0x00..0x0F; +0x0F is written 33 times (`3d84`, `453a`, …), +0x0A/+0x0B are
  polled ("MD_wait_st_reg():MDS410 stuck", "RA_wait_feedback_complete():MDS410 stuck") [read].
- Debug strings name its timing registers: "Hsync w s e" (+0x03..), "Vsync w s e" (+0x06..+0x08), "PP0..PP3"
  (+0x06..+0x09), "Bitmap l r d u", "Out ctr" (+0x0C) [read].
- 6.7.0 `3420` probes 0x0150_0000 at boot; silent → hard option 0x2 [read].
- Not needed on the BBB [inferred].

## 2. MNX401 on the CPU card, 0x0160_0000..0E

- Min/max with 16 KB histogram memory (manual 4-1). On the 9304 it serves channels C/D; channels A/B have their
  own MNX401 on the main board at 0x0310_0000 (mnx401.md) [schematic].
- 6.7.0: +0x00 R/W, +0x02/+0x04/+0x06/+0x08 read, +0x0C written, +0x0E read; users `CW_MinMax` / `CW_MinMax_MDS`
  (`326f4`, `4f408`, `4f712`, `4f756`, `4fa66`, `857ce`, `8943a`, `8a1fe`) [read].
- The same 8-word shape as the main-board MNX401 (A1..A3) [inferred].

## 3. Others (docs/15 §2)

| Address | Device | Tag |
|---|---|---|
| 0x0110_0000/01 | card control/status; front-panel handshake (bit 7 = `-FPCP`, 0x80/0x00/0x40 writes; 0x40 = a ≈10 µs `_FPRT` panel reset, cpu_card_pals.md §4.1) | [read], [listing] |
| 0x0120_0000.. | Bt475 video DAC | [inferred] |
| 0x0130_0080.., 0x0130_00C0.. | RS-232 (2661A, IRQ 2), GPIB (µPD7210, IRQ 3) | [read], [schematic: manual 4-9] |
| 0x0130_0100..0240 | printer, Centronics, floppy (MCS3201, IRQ 4) | [read], [schematic: manual 4-9/4-10] |
| 0x0140_C000 | RTC 68HC68T1 (IRQ 5), serial device 1 | [read], [schematic] |
| 0x0140_D000 | option GAL ("CLEFFF"), serial device 2 | [read] |
| 0x0140_E000 | front panel 68HC05C4, serial device 3 (docs/16 §2) | [read], [measured] |

## 4. CPU2 PALs read on the T48 (2026-11-16)

**Checked 2026-11-27 against LeCroy's own ABEL listings** (cpu_card_pals.md §2): CORAIL-B, COPRIN-B and INTIME-B
below are all right. The listings also cover the other CPU2 and CPU3 PALs.

**Option key "CLEFFF"** (GAL16V8 as PAL16R6, socket A19; tools/gal16v8_dis.py, tools/clefff_sim.py): the array reads
out. Simulated as 6.7.0 `FUN_3b28` reads it (serial device 2), it gives all 12 signatures with option mask 0xFFF:
with that key, 6.7.0 takes the options from NVRAM 0x0100_7CD0. The configuration fuses minipro reports are
wrong (old T48 firmware); the array decodes in registered mode with active-low outputs.

**A24 CORAIL-B** (C16R4L, sheet 5): read-protected (array reads all 1s, signature "c?rail_b"). Recovered by
driving it (tools/pal_learn.py: 11 reachable states x 256 inputs, 2816 cases, no inconsistencies; the rebuilt
GAL16V8 fuse map reproduces all of them). It is the PSRAM controller, window BA25..22 = 0001 (0x0040_0000..
0x007F_FFFF). Pins: 1 `_BCK`, 2-5 BA22-25, 6 BA_W, 7 `_BAS`, 8 CK32K, 9 PSAS, 11 /OE = GND; 14, 15, 17 unconnected
registers (Q0, Q1, Q3, a CK32K refresh sequencer), 16 `_WPS`. Equations (pin levels, `:=` on `_BCK`):

```
/_SPS2 = SEL * /_BAS * PSAS * (/Q0 * Q1 * Q3 + Q0 * Q1 * /Q3 + /_WPS)       SEL = BA22 * /BA23 * /BA24 * /BA25
/_SPS1 = SEL * /_BAS * /PSAS * (/Q0 * Q1 * Q3 + Q0 * Q1 * /Q3 + /_WPS)
/Q0   := /CK32K * /Q0 + /Q1 * Q3 + SEL * /Q0 * Q3 + /_WPS * Q3
/Q1   := /_WPS + Q0 * Q1 * Q3
/_WPS := Q1 * /_WPS + SEL * /_BAS * /Q0 * Q1 * Q3 + SEL * /_BAS * Q0 * Q1 * /Q3
/Q3   := CK32K * /Q3 + SEL * Q0 * /Q3 + Q0 * /Q1 + Q0 * /_WPS
/_PSGF = BA_W * /_WPS + Q0 * Q3                                              (PSRAM OE/RFSH)
/_DSACK1 = /_BAS * /_WPS,  _DSACK1.OE = SEL                                  (driven high otherwise)
```

**A31 COPAIN-B** (label "COPRIN-B", C16L8L, sheet 5): read-protected too (signature "c?prin_b"). It is
combinational with **latches through I/O feedback**, and pin 17 `_SPER` (drawn as an output, net from SESAME) is
an input: it is never driven, and with it driven every pull-up and pull-down read agrees (`pal_learn.py --comb
--drive 17`; 10 walks of 20000 single-bit steps; the rebuilt complex-mode fuse map, run asynchronously,
reproduces all 399980 recorded steps). Pins: 1 FC0, 2 FC1, 3 BA16, 4 BA17, 5 BA31, 6 `_BAS`, 7 `_BGACK`, 8 `_BOOT`,
9 `_RESET`, 11 `_BWT1`, 17 `_SPER` in; 12 `_CYRST` (read as `_CYAST` before the listing), 13 `_CCPU` (R35 22 Ω → J1 C21), 14 `_CFPC`, 15 `_AVEC`,
16 NVBOT, 18 `_SPS`, 19 EMNX out, all always driven. With CS = FC1 * FC0 * `_BGACK` (a CPU-space cycle, FC = 7,
while the 68020 owns the bus):

```
/_CCPU = CS + /_BAS * /_CCPU                  low for CPU-space cycles, held to the end of the cycle
/_CFPC = CS * BA17 * /BA16 + /_BAS * /_CFPC    CPU-space type 2: coprocessor (68881 chip select)
/_AVEC = CS * BA17 * BA16 * /_BAS + /_BAS * /_AVEC    type 3: interrupt acknowledge -> autovector
EMNX   = BA31 * /CS                           MNX401 enable
/_SPS  = /_BAS * /_SPER * /_BWT1 + /_BAS * /_SPER * /_SPS    peripheral strobe, latched for the cycle
/NVBOT = _BOOT + _RESET * /NVBOT              NVBOT = /_BOOT * (/_RESET + NVBOT)
_CYRST = _RESET * _BAS + _RESET * /_BOOT * /NVBOT
```

So **`_CCPU` is a "not CPU space" flag: high on every ordinary cycle, low only during IACK/coprocessor cycles**,
and the CPU card drives it all the time. That fits MNXE = BA31 * `_CCPU` on the main board, and PERSIL using it
as an input so the main board ignores CPU-space cycles. It contradicts docs/16's reading of PERSIL pin 19 as a
fixed output (that came from the 16L8 type; a GAL16V8 in simple mode can use pin 19 as an input). The BBB makes
no CPU-space cycles, so the right level for C21 on the 93xx is a constant high.

**A32 INTIME** (C16R4L, a registered PAL; no fuse read was tried, since the GAL read algorithm puts programming
voltage on the pins): `pal_learn.py --regs 14,15,16,17` (pin 12 `_BERR` depends on the registers only and would
otherwise be taken for one); all 16 register states, 3424 cases, the rebuilt GAL16V8 map reproduces all of them.
Pins: 1 `_BCK` (steps on the falling edge of BCK), 2 `_ITST`, 3 `_IRTC`, 4 `_INT4`, 5 `_ITMB`, 6 `_INT3`, 7 `_INT2`,
8 `_INT1`, 9 `_BAS`, 11 /OE = `_CPU`; 14-17 `_BWT1..4` (registered), 12 `_BERR`, 13/18/19 `_IPL2/1/0`.

- **Wait sequence:** every register term contains `/_BAS`, so the counter sits at HHHH between cycles and
  returns there on the first clock after `_BAS` rises. With `_BAS` low, `_BWT1..4` step through, per BCK:

  | BCK | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 on |
  |---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
  | `_BWT1..4` | LHHH | LLHH | LLLH | LLLL | HLLL | HHLL | HHHL | HLHL | HLHH | HLLH | HHLH | LHLH | LHLL | LHHL | LLHL (stays) |

  So `_BWT1..4` fall 1, 2, 3, 4 BCK after `_BAS` (as our U24 does), but each wait count has its own code:
  `_BWT1` rises again at BCK 5 and falls again at 12. Our U24 (a thermometer) holds them low until the cycle
  ends, so codes after BCK 4 never appear.
- **Bus time-out:** `_BERR` = low at BCK 15 (code LLHL with `_BAS` low), about 940 ns at 16 MHz.
- **Interrupt levels** (a priority encoder, inputs active low): `_ITST` 7, `_ITMB` 6, `_IRTC` 5, `_INT4` 4,
  `_INT3` 3, `_INT2` 2, `_INT1` 1.

```
/_BERR = /_BAS * /_BWT1 * /_BWT2 * _BWT3 * /_BWT4
_IPL2  = _ITST * _IRTC * _INT4 * _ITMB
_IPL1  = _ITST * _ITMB * (/_INT4 + /_IRTC + _INT3 * _INT2)
/_IPL0 = /_ITST + /_IRTC * _ITMB + _INT4 * _ITMB * /_INT3 + _INT4 * _ITMB * _INT2 * /_INT1
/_BWT1 := /_BAS * (/_BWT1 * _BWT2 + /_BWT1 * _BWT3 + /_BWT1 * _BWT4 + _BWT2 * _BWT4)
/_BWT2 := /_BAS * (/_BWT1 * /_BWT2 + _BWT3 * /_BWT4 + /_BWT2 * _BWT3 + /_BWT1 * _BWT3)
/_BWT3 := /_BAS * (/_BWT2 * /_BWT3 + /_BWT3 * _BWT4 + /_BWT2 * _BWT4)
/_BWT4 := /_BAS * (/_BWT3 * /_BWT4 + /_BWT1 * /_BWT4 + /_BWT1 * /_BWT3 + _BWT2 * /_BWT4)
```

The minipro logic test runs the vectors twice (pull-ups, then pull-downs, the second pass continuing from the
state the first one ended in) and merges the two; tools/minipro_raw.patch makes `--logicic_out` write both passes,
which pal_learn.py needs (environment MINIPRO = the patched binary). The T48 does not switch several pins at
once cleanly, so latching parts are walked one input bit at a time.
