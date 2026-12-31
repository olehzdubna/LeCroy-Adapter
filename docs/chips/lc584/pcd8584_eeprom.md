# PCD8584 I²C controller, 74HC4351 bus selector, 24C16 board EEPROM

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**, **[measured]**.

## 1. The parts

- **PCD8584** I²C controller A6510, chip select `_SIIC` from MTC428-1, data on DD8..15, A0 = BA1 [schematic].
- **74HC4351** analog selector A6509, S0..S2 = BA8..BA10 → SSDA_A.._D (probes A..D), SSDA_E, SSDA_P,
  SSDA_I, SSDA_S [schematic].
- **Two 24LC16** EEPROMs (2 KB), on SSDA_S and SSDA_I [schematic]. docs/03 calls them 24C16.
- 93xx: same PCD8584 + 74HC4351 + 24LC16 design at 0x0308_0000 (docs/09 §3.5, docs/14 §5).

## 2. Address

| Item | Value | Tag |
|---|---|---|
| Base | **0x2341_0000** + 0x100·bus (bus 0..7 → BA8..BA10) | [read] |
| S0 (data / own address / clock) | base + 0 | [read] |
| S1 (control / status) | base + 2 | [read] |
| Bus table | 0x10687C = {0x000, 0x100, …, 0x700}; default (init) bus 6 (`DAT_00106888` = 0x600) | [read] |
| Base pointer | `DAT_0030b620`, initial value 0x2308_0000 | [read] |

`i2c_init` 0x106704 replaces the base with 0x2341_0000 (`hw_par_i2c_alt` bb89c) when MODEL_FAMILY
(`DAT_003a9f22`) = 0x0B [read]. AcqPanel_Identify sets MODEL_FAMILY = 0x0B **before** it calls
`HA_ReadBoardOptions` → `i2c_init` (docs/02 §3 steps 3–4), and 0x0B is the only family 9.3.0 supports
[read]. So the LC584 always uses **0x2341_0000**; 0x2308_0000 is a dead default. This answers docs/01 §10 Q4
and the doubt in docs/03 §7.1.

## 3. PCD8584 registers as used [read]

| Access | Register | Value | Function |
|---|---|---|---|
| W S1 | control | 0x80 | PIN = 1, select S0' (own address) — `i2c_pcd8584_init` 105f44 |
| – | – | wait 10 ms (0x160(10000)) | |
| W S0 | own address S0' | 0x55, bus-probed (service 0x180), must read back 0x55 | presence |
| W S1 | control | 0xA0 | select S2 (clock register) |
| W S0 | clock S2 | 0x18, read back (& 0x1F) must be 0x18 | clock / SCL select |
| W S1 | control | 0xC1 (`i2c_pcd8584_ctrl` arg 4) | idle, ACK on |

- Control codes `i2c_pcd8584_ctrl` 105ef8: arg 0 → 0xC5, 1 → 0xC4, 2 → 0xC3, 3 → 0xC0, other → 0xC1 [read].
  Usual names: 0xC5 START, 0xC3 STOP, 0xC1 idle, 0xC0 NACK; 0xC4 is used as repeated start [inferred].
- S2 = 0x18: with the PCD8584 clock-register coding this is 8 MHz input clock, 90 kHz SCL [inferred from the
  datasheet coding]. On the 9374 the PCD8584 clock is CK8M = BCK/2 = 8 MHz (scratch/l9374), which fits; the
  LC584 clock source is not checked [open].
- Status polling: `i2c_wait_bus_free` 105cc0 (BB), `i2c_wait_pin` 105d30 (PIN) [read].
- Byte I/O: `i2c_read_byte` 105db0, `i2c_write_byte` 105e68 [read].
- Transactions: `i2c_read(bus, addrmode, dev, buf, n)` 106008 writes the word address then a repeated-start
  read; `i2c_write` 106158 [read].
- Slave byte = dev | table 0x10688C[addrmode] = {0xA0, 0x40, 0xA2, 0xA0} [read].
- Success of `i2c_init` sets options 0x36 (I2C), 0x2C (CLBZ), 0x05 (CKIO) [read].
- The PCD8584 interrupt is reported in SDROV bit 14 ("unexpected I2C interrupt") [read].

## 4. Board EEPROM (24C16 on bus 6)

| Item | Value | Tag |
|---|---|---|
| Bus | 6 | [read] |
| Slave addresses | 0xA0, 0xA2, …, 0xAE (block << 1), 8 × 256 bytes | [read: `8ea20`] |
| Reader | `BoardId_get` 8cd68 → `BoardId_ctor` 8ce04 → `8ea20`; accessor `8cd28` | [read] |
| Writes | **none** in normal firmware; factory only, through `$$I2C` | [read] |
| Which net (SSDA_S or SSDA_I) is bus 6 | – | [open] |

### 4.1 Header (little-endian) [read: `8d670`]

| Offset | Field |
|---|---|
| +0 | board type, 4 ASCII: "9614" / "9615" / "9616" → type 1 / 2 / 3 (bytes 63 14 58 FF are taken as "9614") |
| +4 | u16 test-software version |
| +7 | revision letter (selects the MST429 layout, mst429.md) |
| +8 | u16 ECO |
| +0xA | u16 WO year/number |
| +0xC | u16 WO item |
| +0xE / +0xF / +0x10 / +0x11 | minute / hour / day / month |
| +0x12 | u16 year |

Two boards were read: "9614-3, Rev. D, ECO 89, WO 28-0065, tested 23-10-2001 14:45, version 114" by 9.3.0 on 2026-10-29, and WO 28-0068, tested
25-10-2001 08:54, the rest alike, by the adapter [measured].

### 4.2 Records (from +0x14: 12-char tag + payload; tag table 0x8ECC0; stop at the first unknown tag, max 21)

| Tag | Size | Content | Consumer | Tag |
|---|---|---|---|---|
| "9614-3 A".."D" | 192 | prop delays, attenuations 50Ω/10, 1MΩ/10, 1MΩ/100, 4 × 5-point Voff curves | `9b6cc`, `9b7a4`, `9ba04` | [read] |
| "9614-3 E" | 88 | EXT prop delays, attenuation, 2-point trig/vali curves | `9bb18` | [read] |
| "9614-3 STd1".."4" | 204 | MST429 delay curves (pulse/interval, 10/100 ns) | `c7b88` | [read] |
| "9615-3 OvlA".."E" | 20 | MAX549 overload DAC A/B | `9693c` | [read] |
| "9615-3 S23D" | 16 | square-wave delay ch3 → ch2 | `77830` | [read] |
| "9616-3 FU_A".."D", "FU_E", "F_EX" | 204/96/36 | Fusion board data | dump only | [read] |

Full offsets: docs/03 §7.2.

## 5. Other buses

- Probe EEPROMs and ProBus devices use the other buses (`e37e4`, `i2c_prom_program_verify` e399c, `eff7c`,
  `f0788`, `f2190`, `fc3b0`) [read]. Buses 0 to 3 are the ProBus of BNC 1 to 4 (bus 2 = BNC 3 [measured, AP020]), 4 EXT, 5 the CAL
  connector, 6 the board's EEPROM [read]. What is in an AP020 and how it is set: docs/12 §11.43.
- Each bus needs the initialisation of §3 before its first use; without it the status register gives a bus error [measured].
- No firmware access to the second 24LC16 was identified [open].

## 6. Open questions

- Which of SSDA_E, _P, _I and _S are buses 4 to 7 [open]; A to D are 0 to 3 (§5).
- PCD8584 clock source on the board (to confirm S2 = 0x18) [open].
