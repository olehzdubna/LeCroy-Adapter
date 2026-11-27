# LC584 acquisition-board chips — register reference index

Status: 2026-11-16. One file per chip (or per small family). Firmware 9.3.0 (`extracted/main_decompiled.c`,
PPC image at 0x40000), S9615-3 schematic, LC684 service manual. 93xx chips are documented elsewhere under
`docs/chips/`; this folder only maps them (`93xx_counterparts.md`).

Tags: **[read]** firmware, **[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]** on the
user's LC584 (docs/02 §3).

## 1. Index

| Chip | Function | Address | File |
|---|---|---|---|
| MTC428 (×2 ispLSI1048E) | parallel decoder, DSACK, HMM → buffer transfer controller, buffer DRAM | 0x2349_0000 (regs), 0x2800_0000 + ch·0x80_0000 (buffer) | [mtc428.md](mtc428.md) |
| MCG426 | clock generator, sampling clocks, interleave | 0x2344_0000..03 | [mcg426.md](mcg426.md) |
| MTB411A | time base, TDC, pre/post counters, timers T1..T4, CAL divider, `_ITMB` | 0x2343_0000..37 | [mtb411.md](mtb411.md) |
| MST429A | smart trigger | 0x2342_0000..1F; status 0x3440_1000 / 3000 | [mst429.md](mst429.md) |
| MNX427 (×4) | min/max / histogram | 0x2348_x000 (one-hot ch), 0x2348_F000 all | [mnx427.md](mnx427.md) |
| MDA430 (×4) | persistence map / display helper (MTC428 rev > 2.1 only) | 0x234A_x000, 0x234A_F000 all | [mda430.md](mda430.md) |
| MAM424 / HMM436 | acquisition memory | 0x2300_0000 \| ch \| path \| chip<<5; 0x2301_F000 write-all | [mam424_hmm436.md](mam424_hmm436.md) |
| HFE444 / HFE428 (MFE437) | front end: relays, gain step, BWL, output routing | serial 0x3441_0000 + ch·0x1000 (`_TRFE_A..D`) | [front_end.md](front_end.md) |
| MAX549 (×4) | 50 Ω overload thresholds (9615-3 only) | inside the FE frame, 0x3441_x000 | [max549.md](max549.md) |
| MP7610 (×3) | precision DACs: FE gain/offset, trigger levels, CAL ampl, DI cal, MST429 delays | serial 0x3441_B000 / B400 / B800 | [precision_dac.md](precision_dac.md) |
| HTR420 (MTR418) (×5) + 74HC594 | trigger comparator control; TV/EXT register | serial 0x3441_4000 (`_TRFE_E`), 0x3441_5000 (`_TRTV_E`) | [htr420_trigger.md](htr420_trigger.md) |
| HAM435 (MSH437 + MAD422), DAC8800 (×2) | DI gain / offset (10 bit ×8 per channel), DI delay (8 bit) | serial 0x3440_8000 + ch·0x1000; 0x3441_9000 / A000 | [ham435_digitizer.md](ham435_digitizer.md) |
| HSY425 / HSY430 | switchyard path word; `digitizerInSel` | serial 0x3441_6000 (`_TRSY`); 0x3441_8000 (`_TRAD`) | [hsy425_inputsel.md](hsy425_inputsel.md) |
| AD9850 | DDS "NCO", 125 MHz clock | serial 0x3441_BC00 (`_TRCAL`) | [ad9850.md](ad9850.md) |
| CALOSC_BEEP latch | CAL BNC source, CAL oscillator, buzzer, power-down | 0x2346_0000 | [calosc_beep.md](calosc_beep.md) |
| PCD8584 + 74HC4351 + 24LC16 (×2) | I²C to probes and board EEPROM; board ID and factory calibration | 0x2341_0000 + 0x100·bus; EEPROM bus 6, 0xA0..0xAE | [pcd8584_eeprom.md](pcd8584_eeprom.md) |
| 74HCT251 + 74HCT165 (×3) | serial read mux; overload word SDROV, straps SDRPS, DIP SDRPJ | serial 0x3440_0000..7000 | [strap_status_165.md](strap_status_165.md) |
| ADC0858 | "watchdog ADC": probe sense, temperature | serial 0x3441_7000 (`_TRPRG`), EOC 0x3440_2000 | [adc0858.md](adc0858.md) |
| MTR408, MFE409, MDX416/407, MDS410, MNX401 | 93xx parts | – | [93xx_counterparts.md](93xx_counterparts.md) |

Parallel addresses without a known user: 0x2340_0000 (getters `bb608`..`bb64c`, +ch·4, +0/+2/+0x10/+0x12),
0x2345_0000 (`bb684`), 0x234B_0000 (`bb600`) [read]. Their chips are [open].

## 2. Conventions used in all files

- **Parallel registers** (0x2300_0000–0x234B_FFFF): 8- or 16-bit, big-endian, multi-byte values written MSB
  first at consecutive addresses. 8-bit chips sit on DD8..15 (odd offsets need BA0F on the adapter, docs/14
  §4.2) [read][inferred].
- **Bit-serial registers** (0x3440_0000–0x3441_FFFF): one bit per byte access, data on D7, MSB first, engine
  `ser_shift` 0x192b50 (docs/01 §3):
  - write frame flags 0x3A: N bits to `base+0x100`, strobe `base+0x200`, end access 0x3440_F000;
  - read frame flags 0x39: strobe `base+0x200` (parallel load), N clocked reads at `base+0x100`, end access.
- **Shadow registers:** most objects write only when the value changes (request / manual / loaded scheme,
  docs/01 §2). A replacement must force one initial write of every register.
- "Default" means the value written by the constructor at power-up. Many registers have none: they are first
  written by the first apply or calibration.
- Function addresses are main-image addresses; names come from the annotated decompile.

## 3. Board type matters

| Item | 9614-3 (user's board) | 9615-3 (our schematic) |
|---|---|---|
| FE frame | 24 bit (front_end.md §3) | 40 bit with MAX549 (front_end.md §4) |
| Overload DAC | none in the frame [open] | MAX549 |
| MST429 layout | by revision letter: user's board is Rev. D → "≠ B" layout | same rule |
| Range table | 0x95964 | 0x97C1C / 0x97BF4 |

[measured: docs/02 §3; read: `Channel_ctor` 97fac, `MST429_ctor` ad8e0]

## 4. Corrections to earlier docs found while writing these files

| Topic | Earlier doc | What the code shows | File |
|---|---|---|---|
| SDROV bit map | docs/05 §2.8: ch A..D = bits 0..3, EXT = bit 4 | ch A..D = bits 8..11, EXT = bit 12 (high byte; mask table 0xD7222) — docs/01 is right | strap_status_165.md |
| SDROV bit 7 | docs/01: "capability flag" | selects the HSY425 input selector | hsy425_inputsel.md |
| DI gain/offset frame order | docs/03 §3.1: a, b, c, d | a, d, b, c | ham435_digitizer.md |
| Range table 0x95964 | docs/03 §3.5: 9615 board | 9614/9616 boards; 9615 uses 0x97C1C/0x97BF4 | front_end.md |
| I²C base | docs/01 Q4, docs/03 §7.1: 0x2308_0000 or 0x2341_0000 | always 0x2341_0000 on the LC584 | pcd8584_eeprom.md |
| Acquisition IRQ | docs/01 §8, docs/02 §2.4: "level 1" | dispatcher index 1 = uPD71059 level 6 (`_ITMB`), as docs/04 says | mtb411.md |
| HA map labels | docs/02 §3.2: +0x18 MCG426, +0x1C MTB411 | +0x18 = 0x2343 MTB411, +0x1C = 0x2344 MCG426 | mcg426.md |
| digitizerInSel values | docs/04: 0x66 / 0xA5; docs/01: 0xAA/0x55/0x5A/0x66 | both: plain vs HSY variant | hsy425_inputsel.md |
| Precision DAC | manual / docs/03: one DAC + circular memory + S/H | three MP7610 octal 14-bit DACs | precision_dac.md |
| 9614 FE frame | docs/05 §2.9: bits not analysed | bit map decoded; matches the 9374 HFE419 layout | front_end.md |
| CAL BNC user modes | docs/03 §5: user → `_CALBNC` directly | user → logical → table 0x308B28 → `_CALBNC` | calosc_beep.md |
