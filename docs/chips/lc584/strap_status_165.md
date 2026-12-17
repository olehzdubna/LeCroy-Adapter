# Serial read mux and the 74HCT165 status / strap / DIP registers

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**, **[measured]**.

## 1. The parts

- **74HCT251 A6501** read mux: S = BA12..BA14, /OE = BA15, Y → SDRA (J6500 C9) [schematic].
- **74HCT165 ×3** ("IC 8-BIT SHIFT REG 74HCT165" ×3 [manual: parts list]) [schematic]:
  - A6504 → SDROV: `_OVFE_A..E`, `_PPOFF` and others;
  - A6531 → SDRPS: straps T1..T9 (board population);
  - A6532 → SDRPJ: 10-position DIP switch S6503.
- On the 9374 the '165 SH/LD is wired to raw `_STRA`, so **any** strobe reloads it, and the output is taken
  from /Q7 (inverted) [manual 9374, docs/09 §2.3, §3.1]. The same wiring on the LC584 is [inferred].
- Reads use `ser_shift` flags 0x39: lock, strobe `+0x200` (parallel load), N clocked reads at `+0x100` (D7),
  end access 0x3440_F000, unlock [read].

## 2. Mux map (0x3440_0000 + sel·0x1000)

| Address | Sel | Signal [schematic] | Firmware objects | Access | Tag |
|---|---|---|---|---|---|
| 0x3440_0000 | 0 | OVFEOR = OR of `_OVFE_A.._E` | `Ser_SDRAD` (8 bit, `fab94`), `Ser_OVFEOR` (8 bit), `Ser_OVFEOR_fe9615<ch>` (1 bit, plain `lbz`, `faa48`) | see §3 | [read] |
| 0x3440_1000 | 1 | MSTVAL (MST429) | `Ser_OVHAMOR` (8 bit), `mst429_status_MSTVAL` (1 bit, `fa8c8`) | 8 clocks, bit 7 | [read] |
| 0x3440_2000 | 2 | watchdog-ADC INT / EOC | `Ser_WDOGINT` (8 bit); 1-bit poll `wdadc_wait_eoc` 11eae0 | 1 clock | [read] |
| 0x3440_3000 | 3 | MSTTR or MSTODDTR (jumper S6500) | `mst429_status_MSTTR` (1 bit, plain `lbz`, `9ca84`) | no clock | [read] |
| 0x3440_4000 | 4 | SDROV ('165 A6504) | `Ser_SDROV` (16 bit, `fad00`, `ser_SDROV_init` d7074) | 16 clocks | [read] |
| 0x3440_5000 | 5 | SDRPS ('165 A6531) | `Ser_SDRPS` (8 bit) | 8 clocks | [read] |
| 0x3440_6000 | 6 | SDRPJ ('165 A6532) | `Ser_SDRPJ` (8 bit) | 8 clocks | [read] |
| 0x3440_7000 | 7 | MSTTR / ODDTR via S6500, per docs/06 | – | – | [schematic] / [open] |

- The 1-bit "plain `lbz`" reads sample SDRA at offset +0x000 without a clock or strobe [read]. On the 9374
  this returns the current SDRA level (docs/09 §2.3 item 2) [inferred].
- The ADC0858 data are read at 0x3441_7100 (BA16 = 1 is ignored by the mux) = sel 7 [read: adc0858.md].
  This conflicts with docs/06's "MSTTR/ODDTR" label for sel 7 [open].

## 3. OVFEOR (0x3440_0000)

- `probe_wd_poll` 0xd6b60 runs every 30000 µs (`FUN_0019e4b4(30000, …)`, armed by `d6af0`) [read]:
  1. 1-bit read with flags 0x39 (strobe, one clock);
  2. if 1: read Ser_SDROV (16 bit);
  3. handle SDROV bit 13 / probe events (`probe_wd_irq_treat` d6c20) and channel overloads
     (`Overload_channel_trip` d6cdc).
- The FE9615 object reads the same input as `Ser_OVFEOR_fe9615<ch>` (no clock) and re-arms the latch
  (max549.md) [read].

## 4. SDROV (0x3440_4000, 16 bit) — bit map [read]

Bit 15 is the first bit clocked out.

| Bit | Meaning in firmware | Function | Likely input [inferred: 9374 layout] |
|---|---|---|---|
| 15 | probe watchdog event (arg 1 of `DAT_0030c6dc` vt+0x38) | d6c20 | `_INTWD` (watchdog-ADC INT) |
| 14 | "TreatProbeWatchdogInterrupts: unexpected I2C interrupt" | d6c20 | `_INTIIC` (PCD8584 INT) |
| 13 | probe event (arg 2); ignored while the CALOSC 0.2 s timer runs | d6b60, d6c20 | `_PPOFF` (probe power) [open] |
| 12 | "OVERLOAD on External Trigger Input." → EXT coupling set to 2 | d6cdc | `_OVFE_E` |
| 11..8 | overload ch D..A (mask table 0xD7222 = 0x0100, 0x0200, 0x0400, 0x0800) | d6cdc | `_OVFE_D.._A` |
| 7 | **HSY switchyard present** (`FUN_000d6ca8`, stored by `BoardConfig_read` 8c9bc; selects `InputSelHsy_ctor`) | 8c9bc | second '165 or chained input [open] |
| 6..0 | not used | – | [open] |

- Channel index → mask: 4-ch mode: ch; 2-ch: ch + 2; 1-ch: 3 [read: d6cdc].
- Overload response: channel coupling ← 2 (DC 1 MΩ), message, front-panel code 'E'+ch (`192e64`) [read].
- docs/05 §2.8 gives the channel bits as 0..3 and EXT as 4. The code tests the **high byte** (`local_1e._0_1_`)
  and the mask table holds 0x0100..0x0800, so docs/01 (bits 8..11, 12) is right [read].
- Which physical register supplies the low byte was [open]; the measurement below says none does.
- [measured 2026-12-13] The high byte reads 80. The low byte is no status: it read ff, 60, 12, 0a, df and 09 in
  one session.
  - It reads ff after `_RESET` and after most write frames. It read 12 after each write of the HSY path word
    EDEEF5F6, and 0a or 09 on some second reads.
  - So the eight extra clocks shift in whatever the serial read line carries behind the '165, not a second
    register. An earlier note here called it the complement of the HSY word; the later reads don't fit that.
  - Bit 7 reads 1 after `_RESET`, which is when the firmware samples it for "HSY fitted".
  - One read gave 00ff, with bit 15 clear.

## 5. SDRPS straps (0x3440_5000, 8 bit) [read: `BoardConfig_read` 8c9bc]

| Bit | Meaning | Effect |
|---|---|---|
| 5 | 1 = 4963-32 production tester, 0 = normal 9614-3 board | tester creates the "4963 HAD/HAM" registers (`Tester4963_ctor` 8a144) |
| 6 | 1 → constant 5, 0 → 10 (`DAT_00309308` via `Mcg426_ctor`) | timebase uses 4000 − x; meaning [open] |
| others | not read by 9.3.0 | [open] |

## 6. SDRPJ DIP switch (0x3440_6000, 8 bit) [read: `AcqBoard_identify` 8b30c]

| Value | Meaning |
|---|---|
| bit 0 = 1 | option 0x32 CKTR (rear-panel clock/trigger BNCs) |
| (SDRPJ & 0xFE) = 0x00 | LC584A |
| 0x02 | LC584AM / AL / AXL (variant from memory size) |
| 0x04 | DDA-120 / 125 |
| 0x08 | DDA-110 |
| 0x20 | LC564A |
| 0x26 / 0x2A | LC554DL / LC564DL |
| other | "%02x is an illegal jumper combination for %dM MAMs" |

- Each value sets model flags in struct 0x30B630 (+0x10..+0x48) [read].
- User's LC584AL: SDRPJ & 0xFE = 0x02 [measured: docs/02 §3].
- The switch has 10 positions [schematic]; only 8 bits are read [read]. Positions 9–10 [open].

## 7. Open questions

- SDROV bit 13 source, polarity of each input [open]. What the low byte shifts in (§4) [open].
- Remaining SDRPS straps T1..T9 [open].
- Sel 7 contents [open].
