# Serial status inputs: devices 11, 12, 13, 19, 25, 27

Status: register reference, 2026-11-19. View: 6.7.0 and the BBB adapter on the user's 9304; for the 937x (class
9), 8.2.2 and the user's 9374L (docs/19 §2, §2.21).
Tags: **[measured]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Function addresses are 6.7.0 ROM
offsets unless named `FUN_1xxxxxxx` (8.2.2). Protocol in serial_bus.md. All of them reach the CPU on SDRA through the main board's 74HCT251 read mux
(S0..S2 = BA12..14) [schematic].

| Dev | Address | Mux input | Width | 6.7.0 use | 9304 value | 9374 value | Tag |
|---|---|---|---|---|---|---|---|
| 11 | 0x0140_4000 | I4 SDROV, 74HCT165 A6 /Q7 | 8 (16 at boot) | status, model ID, overload source | `c0` | `8000` (16 bits) | [read], [measured 2026-11-14; 9374 2026-11-18] |
| 12 | 0x0140_5000 | I5 OVFEOR (74HCT30) | 1 | overload sum, polled every 30 ms | `00` | not read | [read], [measured] |
| 13 | 0x0140_6000 | I6 `_MSTAT` (MST412 NLDOUT) | 1 | trigger comparator during threshold calibration | always 0 | not read | [read], [measured 2026-11-16] |
| 19 | 0x0140_2000 | I2 EOC of the ADC0858 | 1 | end of conversion | not read | polled per channel (§4) | [read], [measured 2026-11-18] |
| 25 | 0x0140_3000 | I3 (9314/9304: GND [scan?]; 9374: VCC) | 1 | classes 8–10 split | not read | `ff`: class 9 | [read], [schematic], [measured 2026-11-18] |
| 27 | 0x0140_1000 | I1 = GND | 1 | boot: 0 → read device 25 | not read | `00` | [read], [schematic], [measured 2026-11-18] |

## 1. Device 11, status register

### 1.1 Bits

| Bit | 9304 schematic (docs/18 part 5) | 9304 / 9374 manual | 6.7.0 use (4-channel board, ROM 0xF0106) | Tag |
|---|---|---|---|---|
| 7 | ADC0858 INT [scan?] | `_INTWD` (watchdog-ADC INT) | model ID: `& 0xF0 == 0xC0` → "930x" (`360e`) | [schematic], [read] |
| 6 | PCD8584 INT through R68 0 Ω [scan?] | `_INTIIC` (PCD8584 INT) | model ID | [schematic], [read] |
| 5 | D5 `_OVFE_T` | `_OVL_T` | EXT trigger overload | [schematic], [read] |
| 4 | D4 `_PPOFF` | `_PPOFF` (probe power) | model ID; at boot, bit 4 = 0 → hard option 0x10 "CAL DAC present" (`331c`, no PCD8584, class 0) | [schematic], [read] |
| 3..0 | D3..D0 `_OVFE_D.._A` | `_OVL_D.._A` | ch4..ch1 overload | [schematic], [read] |

- A bit reads 1 when its input line is low (the value is taken from /Q7) [schematic].
- **The user's 9304 reads `c0`**: bits 7/6 set, nothing overloaded, bit 4 = 0 [measured 2026-11-14]. So 6.7.0
  names it "930x" and sets the CAL DAC option.
- Manual (4-5): "A low state indicate that overload or interrupt is detected" [schematic: manual text].
- On the user's 9304 A51 (PCD8584) is not fitted [measured 2026-11-14]. So D6/D7 read as "active" because their
  INT lines are not driven high, not because they are straps [inferred]. Then **6.7.0's "930x" test (`& 0xF0 ==
  0xC0`) is really "no ProBus option fitted"** [inferred]; a 9304 with the option would read differently [open].
- The 74HCT30 OVFEOR is drawn as a NAND of all eight lines, yet device 12 reads 0 while device 11 reads `c0`
  [measured]; D6/D7 must not reach it, or the drawing is wrong [open].
- **The user's 9374 reads `8000`** (16 bits, 2026-11-18): bit 7 set, bit 6 clear, nothing overloaded [measured,
  docs/19 §2]. Its PCD8584 is fitted and answers (pcd8584.md §6), so a clear bit 6 fits an INT line that is driven
  high [inferred]. What drives bit 7 on the 9374 [open].
- 8.2.2 raises error 0x20 when 0x0140_4000 reads `ff`; the 9374's `8000` does not [read],
  [measured].

### 1.2 Read protocol

- 6.7.0 reads device 11 **without a strobe**: 8 (or 16) reads at +0x100, then the deselect (`3420`, `331c`, `360e`,
  `LAB_3d53a`) [read]. So the '165 holds what the last `_STRA` loaded.
- **9304: A6 S/L = `_STRA` (the raw serial strobe), SI = jumper S50 (VCC or GND), CLK = `_SCKA`, output /Q7 →
  SDROV** [schematic 8-19]. As on the 9374, **any** device strobe reloads it [schematic]. So 6.7.0 reads the value
  latched at the last strobe of any device, and the 8 shifts after D0..D7 bring in the S50 level [inferred].
- **Our firmware strobes device 11 first** (`SER_STROBE_BEFORE`, `m93xx_identify()`, `m93xx_overload_poll()`), and
  gets the same `c0` [read], [measured].
- At boot `3420` reads 2 bytes; `0xFF` sets hard option 0x200 [read]. With hard option 0x2000 (ProBus), `360e`
  reads 2 bytes and expects 0xFF [read].

### 1.3 Overload poll [read `LAB_3d53a`, `3d3a8`]

- Every 0.03 s (scheduled from init step 18, `3a8a8`): 1-bit read of device 12; only if set and the hardware is
  real (`0x0041_8A14` = 0), one byte of device 11, to `36b84` when the ProBus option is present, then `3d3a8`.
- `3d3a8`: bits 0x01..0x08 = ch1–4. Once per channel (flag `0x0041_7356` + 32·ch + 0x15): coupling 2 (DC 1 MΩ) in
  NVRAM (`0x0100_6264` + 12·ch + 0x0A) and RAM, event 0x44 + ch. Bit 0x20 = EXT: trigger coupling 2, "OVERLOAD on
  External Trigger Input.", event 0x48. Then `3d5b8` and the front-end apply `3bf5e`.

## 2. Device 12, overload sum

- Bit 7 of a read at 0x0140_5000 [read]. 1 = some status line is active [schematic 9374: OVLSUM].
- Measured `00` on the 9304, 169 polls in 5 s, 9,390 polls during the relay test [measured 2026-11-15].
- The 9304 manual (4-5): "0140 5000 - 0140 50ff read overload sum. OVLSUM bit 5, 0 = OK, 1 = problem occurred"
  [schematic: manual text]. 6.7.0 and our firmware use bit 7 of the read: the 74HCT251 output reaches the CPU as
  SDRA on DD15 [read], [schematic]. See README.md §3.

## 3. Device 13, `_MSTAT`

- MST412 NLDOUT, read as bit 7 [schematic 9374].
- 6.7.0 `a7222` reads it 3 times per threshold code in the trigger calibration; `be080` reads it after the
  set-up `bdc6c(3)` [read].
- **Reads 0 on the user's 9304 for every threshold, with or without the MTB411 armed** (`bit 1406000`,
  2026-11-16) [measured]. Cause [open]. Our `tcal` uses `_ITMB` as the detector instead.

## 4. Devices 19, 25, 27

- 19: ADC0858 end of conversion, polled ≤ 400 × `FUN_3070(30)` (`36c0e`, "WA_watch_dog_adc_EOC: time out")
  [read]. Only with hard option 0x2000 (adc0858.md).
- **19 on the 9374:** bit 7 of a 1-bit read is EOC. Per channel EOC goes low (conversion started) and then high;
  a read while it is low aborts the scan. `m93xx_wdadc_scan()` (`wdadc`) waits for both [measured 2026-11-18,
  adc0858.md §5, docs/19 §2.21].
- 27 then 25: `331c` on a board where 0x0370_0000 answers: device 27 bit 7 = 0 → read device 25; the bits pick
  class 8, 9 or 10 [read]. Not reached on the 9304.
- **937x identification, 8.2.2 `FUN_10037bd8` → `FUN_10037a7c`** [read, docs/19 §2]: 0x02C0_0000 must answer
  (else option NO_3); 0x0370_0000 silent → class 7; else 8 bits of device 27 (0x0140_1000, `_STRA` before,
  deselect after, MSB first): bit 7 = 1 → class 10; else device 25 (0x0140_3000): bit 7 = 0 → class 8, 1 → class
  9. Class 8 = 9350, 9 = 9370, 10 = 9380.
- **User's 9374** [measured 2026-11-18, docs/19 §2, §2.6]: 0x0370_0000 answers, device 27 = `00`, device 25 =
  `ff`: **class 9, 9370 family**. These match the straps (I1 = GND, I3 = VCC) [schematic].

## 5. What our firmware does

- `M93_SER_STATUS`, `M93_SER_OVERLOAD`, `M93_SER_ID27`, `STATUS_OVL_CH()`, `STATUS_OVL_EXT` (`sw/model/model.h`).
- `m93xx_identify()`: when 0x0370_0000 answers, 8 bits of device 27 (`M93_SER_ID27`) and then device 25
  (`M93_SER_ID25`) with a strobe before, as 8.2.2: class 10 "938x", 9 "937x", 8 "935x"; then ADC-BUF ← 0x64.
  Device 11 is not read there. Class 0: device 11, 8 bits with a strobe; `& 0xF0 == 0xC0` → "9304", else "931x".
- `m93xx_wdadc_scan()` (`sw/model/m93xx_wdadc.c`, `wdadc`): device 19 (EOC) per channel (adc0858.md §5).
- `m93xx_overload_poll()` (task OVLD, every 30 ms, `ovl`): `bus_serial_bit()` of device 12, then device 11 only when
  set; latches each input once; `m93xx_overload_action()` as 6.7.0 `3d3a8`.
- Device 13: not used (`bit <dev> [n]` reads any 1-bit device).
- `init9374` does not start the overload watch; devices 11/12 as overload status on the 9374 are not tried
  (docs/19 §3 item 5).
- Mock: device 11 = `status_reg` (default `c5`, loaded on the falling edge of its own strobe), device 12 =
  `overload` flag.
