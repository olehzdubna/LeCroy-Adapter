# CALOSC_BEEP — CAL BNC / oscillator / buzzer / power-down latch (0x2346_0000)

Status: register reference, 2026-11-16; measured on the instrument 2026-12-13. Firmware 9.3.0. Tags: **[read]**,
**[schematic]**, **[manual]**, **[inferred]**, **[open]**, **[measured]**.

## 1. The part

- An 8-bit write-only latch on the parallel bus. Firmware name "cc beep" / CALOSC_BEEP [read].
- Chip select: very probably `_SWRG` from MTC428-1 [inferred: 9374 `_SWREG` register has the buzzer on D2 and
  the CAL-mux select on D7..D5 with input 3 = GND and 4 = VCC, the same as here; docs/09 item 17].
- 93xx counterpart: `_SWREG` at 0x0320_0006 (docs/18).

## 2. Address and access

| Item | Value | Tag |
|---|---|---|
| Address | 0x2346_0000 (HA map +0x24, getter `AcqBoardAddrs_CcBeep` bb68c) | [read] |
| Width / dir | 8 bit, write only, no read-back | [read] |
| Class | `ParWrRegN8_ctor` (1 byte, write-on-change) + `HwPresence_ctor` | [read] |
| Owner | `CalOscBeep_ctor` 0x8ffb8, created by `AcqBoard_init` 8b998; deleted if the presence probe fails | [read] |
| Vtable | 0x90638: +0x2C pre-write `90328`, +0x48 set CALOSC `90174`, +0x4C commit `90298`, +0x50 `CalOscBeep_SetBuzzer` 901fc, +0x54 `CalOscBeep_SetCalBnc` 90240 | [read] |

## 3. Bits [read: dump `CalOscBeep_dump` 903c8]

| Bit | Name | Meaning |
|---|---|---|
| 7:5 | `_CALBNC` | CAL BNC source: 0 square wave, 1 25 ns pulse, 2 trigger out, 3 ground level, 4 vcc level, 5 test trigger sync with timebase, 6 trigger enable, 7 illegal |
| 4 | `_CALOSC` | square-wave cal oscillator enable |
| 3 | – | not used [read] |
| 2 | `_BUZZ` | buzzer on |
| 1 | – | pulsed 1 → 0 by `FUN_00090188` (no caller traced) [read]; meaning [open] |
| 0 | `_POWERSD` | power shut-down, see §3.1 |

### 3.1 `_POWERSD` and the supply's two shut-down inputs [schematic]

- The latch is A5511 (74HCT273, clocked by `_SWRG`, cleared by `_RESET`; S9615-3 sheet 59). Q0 drives the MOSFET Q5500
  through 1 MΩ / 0.1 µF, so it switches some 15 to 40 ms after the write and pulls `PSSHUT` low.
- `PSSHUT` goes over JPS2 pin 6 to the PS9611's J3 pin 6, "shut down permanent": it fires an SCR in the supply's
  housekeeping circuit, which holds the main converter off until mains is removed. The housekeeping supply and the
  supply's own fan stay on meanwhile.
- J3 pin 8, "shut down temporary" (`PSDOWN`), switches the converter off only while it is low. It goes to the 2-pin
  header JPS3 (pin 2 ground) and to nothing the firmware can reach.
- The front button switches both mains lines (9601-8): no warning before it cuts the power.
- Our firmware sets the bit only in `lc584_power_off()`, from the `poweroff` command (docs/20 §7).

## 4. Writers [read]

| Function | Action |
|---|---|
| `CalOscBeep_ctor` 8ffb8 | bits 7..5, 4 and 2 ← 0, commit → **0x00** at power-up |
| `CalOscBeep_SetBuzzer` 901fc | bit 2 ← arg, commit |
| `beep_ms` fca2c (power-on beep via prop+0x54) | buzzer on, wait n µs (short: busy loop on 0x3480_0000; long: 0x160 delay or timer), off. Power-on: 100 ms (docs/02 §2.3 #4, #21) |
| `CalOscBeep_SetCalBnc` 90240 | bits 7..5 ← table 0x308B28[arg], commit |
| `90174` / `90298` | bit 4 ← arg; commit; if bit 4 = 1 start a 0.2 s timer |
| `90328` (pre-write) | bit 4 going 0 → 1 adds a settle time of 1000 |
| `CalOscBeep_PowerShutdown` 90380 | bit 0 ← 1, commit (overheat, `TempMonitor_Poll` bac9c) |

### 4.1 CAL BNC mode tables [read]

Logical index → `_CALBNC` code (table 0x308B28):

| Logical | 0 | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|---|
| `_CALBNC` | 0 square | 1 pulse | 2 trig out | 6 trig enable | 3 ground | 4 vcc |

User menu mode (`DAT_0030b6e0`) → logical (`calBncUserModeToHw` fd668):

| User | 0 | 1, 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| Logical | 0 or 1 (square / pulse by `DAT_0030b6e2`) | 4 | 2 | 3 | 5 |

- `wa_cal_pulse` fcc58 sets logical 5 (vcc), busy-waits, then logical 4 (ground): a DC step [read].
- The DC level of the CAL BNC comes from the precision DAC "CAL out ampl" (0x3441_B800 addr 1) [read].
- The rebuild's `lc584_calbnc()` and the `calbnc` command follow these tables (user modes in the order of the
  operator's CAL BNC Setup menu: CAL signal, Off, Pass/Fail, Trigger Out, Trigger Rdy, DC Level; docs/22 §4).
- docs/03 §5 reads the user map as if it gave `_CALBNC` codes directly. Through table 0x308B28, user 1/2 gives
  `_CALBNC` 3 ("ground level") and user 4 gives 6 ("trigger enable") [read]. The user-menu names are not
  confirmed [open].

## 5. On the instrument [measured 2026-12-13]

- The latch is a byte port in the register window (PP1 = 1), like the other chips there. It holds 0 after `_RESET`.
- **Bit 4 gates the calibration signal to the four front ends.**
  - With bit 4 set and the DDS not loaded, every record rises by 36 to 45 counts (front-end gain DAC 0x1000) and
    shows no edges.
  - With the DDS loaded (ad9850.md §4) the records show its square wave.
  - With bit 4 clear the records are back at their idle levels.
- **The DDS works only with bit 4 set.** Left with the bit clear, it loses its tuning word:

  | Bit 4 clear for | Bit set again, no new load |
  |---|---|
  | 0.1 s, 0.2 s | square wave back (3 of 3 each) |
  | 0.3 s | back in 1 of 3 |
  | 0.5 s, 0.7 s, 1 s, 5 s, 20 s | DC level only |

  - A word loaded 5 s after the bit was cleared is lost: the bit set afterwards gives the DC level only. A word
    loaded 0.2 s after it was cleared is kept.
  - A word loaded 0.4 ms, 10 ms, 50 ms or 300 ms after the bit is set (it was clear for 3 s) gives the square wave,
    3 of 3 each.
  - An acquisition, a front-end frame or a register read during a short time with the bit clear changes nothing.
  - So: bit 4 first, then the DDS word, and the word again after every time the bit was clear.
  - This fits the settle time that 9.3.0 adds when bit 4 goes from 0 to 1 (§4) [read].
  - What the bit switches at the DDS (supply, clock or reset) is [open].
- Bits 7..5 (codes 1 to 6), bit 3 and bit 1, each written alone, don't change the records of the internal signal.
- With bit 4 set, the MTB411 DV divider (codes 00, 3e, 3a, 2a, 1a, 08) and the precision DAC E address 1 don't
  change them either. DAC E address 2 was stepped with bit 4 clear only: no change.
- **Bits 7..5 select the CAL BNC source.** Seen with a cable from the CAL BNC to the channel 2 BNC (front-end
  frame 1 at ÷10), DV 0x3A (1 kHz), DAC E address 1 at 0x3FFF, bit 4 clear:

  | Code | Latch | At the BNC |
  |---|---|---|
  | 0 square wave | 0x00 | 1 kHz square wave between the low and the high level, high for 50.00 % |
  | 1 25 ns pulse | 0x20 | one pulse in the 1 ms record, 3 samples of 10 ns wide, up to the high level |
  | 2 trigger out | 0x40 | low level |
  | 3 ground level | 0x60 | low level |
  | 4 vcc level | 0x80 | high level |
  | 5 test trigger | 0xA0 | high level |
  | 6 trigger enable | 0xC0 | high level |

  - The low level is 0 V: the idle level of the record. The high level comes from DAC E address 1: none up to
    code 0x2000, 1.00 V at 0x3FFF by the user's second scope (precision_dac.md §6).
  - The square wave comes from the MTB411 divider DV, not from the DDS (mtb411.md §3.5). Bit 4 is not needed.
  - Codes 2, 5 and 6 were looked at with no trigger running [open].
  - After `_RESET` and `lc584 init` the BNC stays at 0 V in every mode: nothing writes DAC E.
  - **The pulse at 8 GS/s** (docs/12 §11.12): with DV 0x08 (2 MHz) it is 26.4 ns wide at half level and
    reaches the high level. With DV 0x00 (8 MHz) it is 11.05 ns wide and reaches 88 % of it. Its edges are
    those of the square wave (mtb411.md §3.5).
- **With bit 4 set and the DDS not loaded, a BNC signal shrinks in its record.** A 3 V square wave at ÷10 goes
  from −5.6 / 101.3 counts to 38.2 / 102.1; the CAL BNC signal at ÷10 from 17.7 / 49.7 to 55.9 / 69.3. The low
  level rises like the idle level, the high level less. The cause is [open].
- Bit 2 (buzzer) was not tried. **Bit 0 (power shut-down) switches the instrument off (§3.1); works on the LC584 (2026-12-22).**
- Our software: `lc584_calosc()` in `sw/model/lc584.c` refuses a value with bit 0 set. `lc584_init()` writes 0.
  `lc584_cal()` sets bit 4, waits 10 ms if it was clear, then loads the DDS. Shell: `lc584 calosc <byte>`,
  `lc584 cal <Hz>|off`.
  - Firmware 1213-1458 loads the DDS before it sets the bit. After a pause with the bit clear its `lc584 cal`
    gives the DC level only; `lc584 calosc 10` in front of it, or a second `lc584 cal`, gives the square wave.
  - Firmware 1213-1523 has the new order. Its `lc584 cal` gives the square wave after 3 s and after 10 s with
    the bit clear, and as the first command after `_RESET`.

## 6. Related registers

- Square-wave frequency for the front ends: the AD9850 DDS (ad9850.md) [measured].
- CAL BNC frequency: MTB411 DV (+0x2C), 12 codes, 500 Hz to 2 MHz (mtb411.md §3.5) [measured].
- CAL BNC high level: precision DAC E address 1 (precision_dac.md §6) [measured].
- SDROV bit 13 events are ignored while the 0.2 s CALOSC timer runs (`probe_wd_poll` d6b60 →
  `FUN_000902fc`) [read].

## 7. Open questions

- Bit 1 and bit 3 [open].
- What bit 4 switches at the DDS, and why the word lasts about 0.3 s without it [open].
- The CAL BNC in codes 2, 5 and 6 with a trigger running [open].
- Why a BNC signal shrinks in the record while bit 4 is set [open].
- Why the pulse of code 1 is 11 ns wide at DV 0x00 and 26 ns at DV 0x08 (§5) [open].
- A 32 kHz ripple of about 2 mV shows in the record of the channel that has the CAL cable, in every mode and at
  every level. It is ground noise that follows the cable, not the CAL signal (docs/12 §11.7, §11.8). What
  makes the 32 kHz is [open].
- Whether 0x2346 is really `_SWRG` [open].
