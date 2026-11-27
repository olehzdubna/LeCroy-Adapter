# Serial register bus: protocol and device map (0x0140_xxxx / 0x0141_xxxx)

Status: reference, 2026-11-16. View: 6.7.0 and the BBB adapter on the user's 9304.
Tags: **[measured]**, **[read]**, **[schematic]**, **[inferred]**, **[open]**. Function addresses are 6.7.0 ROM
offsets. The chains themselves are in fe_register.md, trigger_register.md, serial_9374.md and
status_devices.md.

## 1. Protocol

- **Write a frame** (`7d558` → `7db78`) [read]:
  1. n bits, MSB first: for each bit, a byte write to dev + 0x100 with the bit in D7 (DD15). One `_SCKA` per write.
  2. One write to dev + 0x200: `_STRA`, decoded into the device's strobe; the 74HC594 output latches load on its
     trailing edge.
  3. A write to 0x0140_F000 (device 0, "deselect"): `_SCBA`.
- **Read** (`7db36`): n × 8 reads of bit 7 at dev + 0x100, then the deselect. **No strobe before a read** [read].
- **1-bit devices 12, 13, 19** (and 27, 25 at boot): one read of bit 7 at the base address, no clock, then the
  deselect [read].
- The whole transfer runs with the interrupt mask at level 5 (`FUN_324c(5)`) [read].
- The device address comes from a RAM copy of the ROM table 0x0010_573C at **0x0040_AD7E** [read].
- On the CPU card the serial window is `_SSER`; the strobe, clock and select logic is in SERMON/SERAIL and SOLDAT/
  SERVAL (9374: §2.3 of docs/09). Every shift register on the main board sees every `_SCKA`; only the strobe picks
  the target [schematic 9374].
- **Receivers shift on the rising edge of `_SCKA`** (74HC594, 74HCT165, DAC8800) [schematic 9374].

Special frames in `7d558` [read]:

| Device | Frame |
|---|---|
| 14 | per byte i: 24 bits = [register index (reg + i), data byte, common byte] |
| 17 | 16 bits = [reg, data] |
| 18 (ADC0858) | select by a write to dev + 0x200 first; optional dummy read (reg bit 11); 4 command bits from reg; then read or write n bits; deselect with a write to 0x0140_F200 (adc0858.md) |
| 1 (RTC), 2 (option GAL), 3 (front panel), 9 | CPU-card devices, own routines |

## 2. Device map

| Dev | Address | 9304 target | 9374 target | 6.7.0 frame on class 0 | Tag |
|---|---|---|---|---|---|
| 0 | 0x0140_F000 | deselect, `_SCBA` | same | – | [read] |
| 1 | 0x0140_C000 | RTC (CPU card) | same | – | [read] |
| 2 | 0x0140_D000 | option GAL (CPU card) | same | 8 reads | [read] |
| 3 | 0x0140_E000 | front panel 68HC05 (CPU card) | same | docs/16 §2 | [read] |
| 4–7 | 0x0141_0000/1000/2000/3000 | FE ch1–4, `_TRFE_A.._D`, 2 × 74HC594 | FE ch1–4, 24-bit | 16 bits | [read], [schematic], fe_register.md |
| 8 | 0x0141_4000 | trigger, `_TRFE_T`, 2 × 74HC594 | trigger, 40-bit | 16 bits | [read], [schematic], trigger_register.md |
| 9 | 0x0141_7000 | (same address as 18) | – | read by `51c3e` | [read], purpose [open] |
| 10 | 0x0141_5000 | TV/EXT, `_TRTV_T`, 2 × 74HC594 | TV + MST412 osc, 16-bit | 16 bits | [read], [schematic] |
| 11 | 0x0140_4000 | status, 74HCT165 A6 | status | 8 or 16 bits read | [read], [measured], status_devices.md |
| 12 | 0x0140_5000 | overload sum OVFEOR | same | 1 bit | [read], [measured] |
| 13 | 0x0140_6000 | `_MSTAT` (MST412 NLDOUT) | same | 1 bit | [read], [measured: always 0] |
| 14 | 0x0141_6000 | **A4 Y6 not connected** | `_TRCAL` | not sent on class 0 | [read], [schematic] |
| 15, 16 | 0x0141_1000, 0x0141_2000 | (FE ch2/ch3 addresses) | – | class 6 (9320) only | [read] |
| 17 | 0x0141_5000 | (TV/EXT address) | – | 16-bit [reg, data], class 6 | [read] |
| 18 | 0x0141_7000 | `_TRPAG`/`_TRPRG` → ADC0858 /CS latch | same | adc0858.md | [read], [schematic] |
| 19 | 0x0140_2000 | ADC0858 EOC | same | 1 bit | [read] |
| 20, 21 | 0x0141_9000, 0x0141_A000 | – (BA15 = 1 disables A4) | `_TRAD_AB`, `_TRAD_CD` | not on class 0 | [read], serial_9374.md |
| 22 | 0x0141_8000 | – | `_TRIB` | not on class 0 | [read], serial_9374.md |
| 23 | 0x0141_B000 | – | `_TRIB_T` | **not on class 0** | [read], [schematic: BA15 = 1 disables A4] |
| 24 | 0x0141_6000 | (device 14 address) | `_TRCAL` | class 8–10 | [read] |
| 25 | 0x0140_3000 | read mux I3 (GND on the 9314) | I3 = VCC | 1 bit, classes 8–10 test | [read], [schematic] |
| 26 | 0x0140_B000 | – | – | – | [open] |
| 27 | 0x0140_1000 | read mux I1 (GND) | I1 = GND | 1 bit, boot test | [read], [schematic] |

- **9304 write strobes: one 74HCT138 A4** (A0..2 = BA12..14, /E = BA15 and `_STRA`, E = BA16): Y0..Y3 =
  `_TRFE_A.._D`, Y4 = `_TRFE_T`, Y5 = `_TRTV_T`, **Y6 not connected**, Y7 = `_TRPAG` [schematic, docs/18 part 5].
  The 9374 has a second '138 for 0x0141_8000..B000 [schematic 9374].
- **9304 read mux A7 74HCT251** (S0..S2 = BA12..14, /OE = BA15, Y → SDRA): I0, I1, I3 = GND, I2 = EOC [scan?];
  I4 = SDROV (status '165), I5 = OVFEOR, I6 = `_MSTAT`, I7 = PRADC (ADC0858 DO) [schematic 8-19]. 9374: I3 = VCC.
- **All 9304 chains are 74HC594s cleared by `_RESET`** [schematic].

## 3. What our firmware does

- `bus_serial(bus, dev, tx, rx, nbits, flags)` (`sw/bus/bus.h`): `SER_STROBE_BEFORE` (pulse `_STRA` first; used to
  load the status register), `SER_STROBE_AFTER` (latch a written frame), `SER_END` (finish with the 0x0140_F000
  deselect), `SER_LSB_FIRST` [read].
- `bus_serial_bit(bus, dev)`: one sample of a 1-bit device, no clock, no strobe, no deselect [read].
- Writes: `ser_write16()` in `sw/model/m93xx_fe.c` = 16 bits MSB first, `SER_STROBE_AFTER | SER_END`, as 6.7.0.
- Reads of device 11: **8 bits with `SER_STROBE_BEFORE`**, which 6.7.0 does not do (status_devices.md §1).
- Shell: `ser dev nbits [hexdata] [flags]`, `bit dev [n]`, `trace on|off|dump` (adapter bus trace).
- Mock: devices 4..8 and 10 latch on the rising edge of `_STRA` (`sw/host/mock9304.c`); device 11 loads on the
  falling edge of its own strobe.
