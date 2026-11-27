# CALOSC_BEEP — CAL BNC / oscillator / buzzer / power-down latch (0x2346_0000)

Status: register reference, 2026-11-16. Firmware 9.3.0. Tags: **[read]**, **[schematic]**, **[manual]**,
**[inferred]**, **[open]**.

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
| 0 | `_POWERSD` | power shut-down |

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
- docs/03 §5 reads the user map as if it gave `_CALBNC` codes directly. Through table 0x308B28, user 1/2 gives
  `_CALBNC` 3 ("ground level") and user 4 gives 6 ("trigger enable") [read]. The user-menu names are not
  confirmed [open].

## 5. Related registers

- CAL frequency: MTB411 DV (+0x2C), 12 codes (mtb411.md §3.5) [read].
- SDROV bit 13 events are ignored while the 0.2 s CALOSC timer runs (`probe_wd_poll` d6b60 →
  `FUN_000902fc`) [read].

## 6. Open questions

- Bit 1 and bit 3 [open].
- Whether 0x2346 is really `_SWRG` [open].
