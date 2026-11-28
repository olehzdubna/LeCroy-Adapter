# Chip register references

Status: 2026-11-27. One file per chip, or per family where the parts are small.

- **`93xx/`**: the 9304 main board (CPU2 firmware 6.7.0 view, class 0) and the 9374 (class 9, firmware 8.2.2),
  both measured through the rev C adapter; notes on the other 93xx classes. This index covers it. The 9374 facts
  come from the bring-up log docs/19, which each file cross-references.
- **`lc584/`**: the LC584 acquisition board (firmware 9.3.0). See [lc584/README.md](lc584/README.md); the 93xx/LC584
  pairing is in [lc584/93xx_counterparts.md](lc584/93xx_counterparts.md).

Tags, in order of trust: **[measured]** on the user's 9304 (with the date), **[read]** from the working firmware
(`sw/model/`, `sw/host/mock9304.c`) or the 6.7.0 decompile (`extracted/93xx670/`, function addresses = ROM file
offsets), **[schematic]** (SCHEMA-9304A-3 and the 9304 manual text unless marked 9374/9314), **[inferred]**,
**[open]**. LC584 facts in the 93xx files are marked [LC584]. Measurements on the user's 9374 carry the date and,
where the file covers both, "9374" or "937x".

## 1. Index (9304 / 93xx)

| Chip | Function | Address | File |
|---|---|---|---|
| MTB411 (A425) | time base: arm/stop, pre/post blocks, ring length, EA, RT/IT, FD, CAL divider, T1/T2, `_ITMB` | 0x0330_0000..3F, 8-bit on D15..8; **reads need the 400 ns fixed-time read** | [93xx/mtb411.md](93xx/mtb411.md) |
| MST412 (A413) | smart trigger (glitch/interval), 400 MHz oscillator | 0x0320_0000..05, write-only | [93xx/mst412.md](93xx/mst412.md) |
| `_SWREG` A439 74HCT273, ADC-BUF | RMIE, SEXTCK, buzzer, ext-clock thresholds, CAL BNC source; ADC-BUF control | 0x0320_0006, 0x0320_0007, write-only | [93xx/swreg.md](93xx/swreg.md) |
| MNX401 (A224) | min/max for channels A/B (docs/18's "MMC413") | 0x0310_0000 (16-byte block, repeats) | [93xx/mnx401.md](93xx/mnx401.md) |
| MCL404 (A22) + DAC703 | precision DAC refreshing 16 S/H: gain, offset, 2 thresholds, VCAL, VPCAL | 0x0300_0000..1E (alias +0x40), 16-bit, write-only | [93xx/mcl404.md](93xx/mcl404.md) |
| Serial bus | protocol, device table, write strobes, read mux | 0x0140_xxxx / 0x0141_xxxx | [93xx/serial_bus.md](93xx/serial_bus.md) |
| FE register (MFE409 control), 2 × 74HC594 per channel | relays, attenuator, gain cell, ADC inversion, pick-offs, BWL, 50 Ω | serial devices 4–7, 0x0141_0000..3000, 16 bits | [93xx/fe_register.md](93xx/fe_register.md) |
| Trigger register (MTR408 ×2), TV/EXT register | coupling, slope, source, CAL40/TRAC50; EXT relays, TV select, ST bits | serial devices 8 and 10, 0x0141_4000 / 5000, 16 bits each | [93xx/trigger_register.md](93xx/trigger_register.md) |
| Status '165 and 1-bit inputs | overload status, model ID, overload sum, `_MSTAT`, EOC, board straps | serial devices 11, 12, 13, 19, 25, 27 | [93xx/status_devices.md](93xx/status_devices.md) |
| Devices 14, 20–24 | `_TRCAL`, `_TRAD_AB/CD`, `_TRIB`, `_TRIB_T` (9374 and others; no hardware on the 9304) | 0x0141_6000, 0x0141_8000..B000 | [93xx/serial_9374.md](93xx/serial_9374.md) |
| ADC0858 (A3) | probe sense, CALMON, temperature ("watchdog ADC") | serial device 18 (0x0141_7000), EOC device 19 | [93xx/adc0858.md](93xx/adc0858.md) |
| PCD8584 (A51) + 74HC4351 + EEPROM (A52) | I2C to probes and the board EEPROM (ProBus option; **not fitted on the user's 9304**) | 0x0308_0000 + 0x100·bus | [93xx/pcd8584.md](93xx/pcd8584.md) |
| HSH410, SP97508B, MDX407, SRAM9314-3, PSRAM | digitizer chain and buffer memory; 0x02D0_0000 class probe | 0x0200_0000 + 0x40_0000·ch | [93xx/digitizer.md](93xx/digitizer.md) |
| MDS410, MNX401 (CPU card), others | CPU-card chips that 6.7.0 touches (not on J1) | 0x0110_0000..0x0160_000F | [93xx/cpu_card_chips.md](93xx/cpu_card_chips.md) |
| CPU2/CPU3 and I/O-card PALs | LeCroy's ABEL listings: CPU-card decode and DSACK timing, `_BWT`, serial port, panel reset, CPU3 bus interface, `_CCPU` | CPU card (not on J1) | [93xx/cpu_card_pals.md](93xx/cpu_card_pals.md) |

### 1.1 Index (9374, class 9)

The same addresses, mostly the same chips. What differs, and where it is written down:

| Part | 9374 use | Address | File | State |
|---|---|---|---|---|
| MTB411 | time base, plus the TDC: RT (32 ns ticks), DRT (2 ns, read at 0x0320_0006), IT (interpolator); ITTEP clear before every arm; mode 0x08; CAL divider +0x2C | 0x0330_0000 | [93xx/mtb411.md](93xx/mtb411.md) | measured 2026-11-19 |
| MST412 | row 0 must be `bf ff ff ff ff 00` for the edge trigger | 0x0320_0000..05 | [93xx/mst412.md](93xx/mst412.md) | measured |
| `_SWREG`, `_SVCON` | CAL BNC mux (bits 7..5); DRT read-back; ADC-BUF = `_SVCON` (MDINC/MDCPL, TYP, EN_AC/EN_BD/EN_PP), 0x64 normal | 0x0320_0006 / 07 | [93xx/swreg.md](93xx/swreg.md) | measured |
| MDX416 ×4 | per-channel demux/min-max register blocks (8.2.2: byte 0x04 = 8-sample rows) | 0x0310/0314/0318/031C_0000 | [93xx/mnx401.md](93xx/mnx401.md) | read, partly measured |
| HSH423 + TDA8718 + MDX416, buffer | 4 ns per channel, 4 MB window per channel, records up to 1,048,544 points | 0x0200_0000 + 0x40_0000·ch | [93xx/digitizer.md](93xx/digitizer.md) | measured |
| MCL404 DACs | gain, offset, thresholds (0x0300_0018 + 2·src, EXT 0x0300_0010), CAL level 0x0300_0056 | 0x0300_0000.. | [93xx/mcl404.md](93xx/mcl404.md) | measured |
| HFE419 front end | 24-bit word: ENA/ENB/ENC, G1G0, BWL, RSH, attenuators, coupling, VOFF3 | serial devices 4–7 | [93xx/fe_register.md](93xx/fe_register.md) | measured |
| Trigger coupling, TV word | 40 bits, one byte per source; TBWL row; TV off 0x00F0 | devices 8, 10 | [93xx/trigger_register.md](93xx/trigger_register.md) | measured |
| `_TRCAL`, `_TRAD_AB/CD`, `_TRIB`, `_TRIB_T` | CAL square inject; ADC trims per rate; PLL / divider / DISFD; trigger source | devices 14, 20–23 | [93xx/serial_9374.md](93xx/serial_9374.md) | measured |
| Identification, status | serial reads 0x0140_1000 / 3000 / 4000 → class 9 | 0x0140_xxxx | [93xx/status_devices.md](93xx/status_devices.md) | measured |
| ADC0858 | temperature, probe sense, CALMON (`wdadc`) | device 18 | [93xx/adc0858.md](93xx/adc0858.md) | measured |
| PCD8584 + calibration EEPROM | fitted on the 9374: per-channel tables, ADC trims | 0x0308_0000 | [93xx/pcd8584.md](93xx/pcd8584.md) | measured |
| GALs CHEMIN-A, ARTERE-B, AVENUE-A, RUELLE-A | buffer/ADC-memory access, decode | — | docs/19 §2.2 | not read (T48), not in LeCroy's CPU-card listings [open] |

## 2. Main-board decode in one place [schematic 8-19, checked]

- PERSIL A21 (BA21..25, `_BAS`, `_BDS`, `_BWT1`, `_BWT2`, BA_W) → `_DSACK0/1`, `_EBA`, `_CCPU`, `_MDINC`, `_SPER`,
  `_SADC` [1994 schematic]. The 1992 board's chip differs; see §2.1.
- `_SPER` → A20 74HCT139 (BA20, BA21): **0x0300 `_SFEP`, 0x0310 `_SMNX`, 0x0320 `_SMST`, 0x0330 `_SMTB`**.
- `_SFEP` → PRISME → `_SDAC` (MCL404, 0x0300_0000) or `_SIIC` (PCD8584, 0x0308_0000).
- `_SMST` → RESINE (BA0..2, DD8/9) → SMST0..2 (MST412) and `_SWREG` (0x0320_0006).
- `_SADC` → PRISME/CORNAC → buffer memory, MDX407 output enables.
- PERSIL acknowledges from `_BWT1`: devices that drive data late (the MTB411) need the fixed-time read
  [measured 2026-11-15].

### 2.1 PERSIL_C read on the T48 (2026-11-17)

The user's 1992 board, A21, desoldered. It is a GAL16V8 with UES `PERSIL_C`, read-protected. It was read
functionally with `tools/pal_learn.py learn --comb --drive 14,17`: 10 walks × 20000 single-bit steps, all 4096
input words. Recordings are in `scratch/gal/persil1417/`.

- **Pins.**
  - Inputs: 1 BA21, 2 BA22, 3 BA23, 4 BA24, 5 BA25, 6 `_BAS`, 7 `_BDS`, 8 `_BWT1`, 9 `_BWT2`, 11 BA_W
    (high = read). Also pin 14 (BA20 through R9 1 kΩ) and **pin 17 (`_MDINC`, driven by RESINE pin 15)**,
    which the chip never drives.
  - Outputs: pins 15, 16, 18 and 19, always driven; pins 12 and 13, tristate.
  - The chip has no latches: in the pull-up pass every pin is a pure function of the 12 inputs.
- **Equations.** SEL0 = /BA22 · /BA23 · BA24 · BA25 (0x0300–0x033F); BUF = /BA24 · BA25 (0x02xx).
  ```
  /P19 (_SADC)   = BUF * /_BAS                                    buffer memory 0x0200-0x02FF
  /P15 (_EBA)    = BUF * /_BAS + SEL0 * /_BAS                      main-board cycle, address strobe
  /P16           = BUF * /_BDS + SEL0 * /_BDS                      same, data strobe (1994 schematic: "_CCPU")
  /P18 (_SPER)   = SEL0 * /_BDS * /BA_W                            writes to 0x0300-0x033F
                 + SEL0 * /_BDS * BA20                             any access to 0x0310 / 0x0330
                 + SEL0 * /BA21 * BA20                             0x0310 (MNX401) even without a strobe
  /_DSACK0 (12)  = SEL0 * /_BAS * /_BWT1 * BA21 * (BA20 + /BA_W)   0x0330 MTB411; 0x0320 MST412 writes only
  /_DSACK1 (13)  = /_BAS * /_BDS * /_BWT2 * /BA21 *
                   (BUF * (/BA_W + _MDINC) + SEL0 * BA20)          buffer memory (not reads with _MDINC low), 0x0310
  ```
- **What this means.**
  - 8-bit blocks acknowledge on `_BWT1` (1 BCK); this is why the MTB411 read is early (§2).
  - 16-bit blocks (buffer memory, MNX401) acknowledge on `_BWT2` (2 BCK) and need `_BDS`.
  - Reads of 0x0300 and 0x0320 assert neither `_SPER` nor DSACK, so the DAC is write-only, as measured.
  - The buffer-memory reads that RESINE flags with `_MDINC` low are acknowledged elsewhere (CORNAC).
  - **No `_CCPU` input**: nothing in this chip looks at CPU space.
- **Not settled.** Pins 12 and 13 are tristated outside their blocks; when they are driven, they are low exactly as
  above. Where they are actively driven high cannot be read reliably: a released pin keeps its level in the
  T48's pull-down pass, and the GAL's I/O pull-ups and switching glitches fight it. The equations from the data
  are:
  - `_DSACK0`: driven high in SEL0;
  - `_DSACK1`: driven high in the two decoded regions during `_BAS`.

  `_DSACK1`'s set takes two product terms, which a 16V8 OE term cannot do, so part of it is retention.
- **Min/max is split** [user + schematic 8-38, 2026-11-17]:
  - A224 MNX401 on the main board does channels A/B: CS = `_SMNX` (0x0310), MME = MNXE, AS = `_DAS`, CLK = BCK, DD_AB0..15.
    Its DSACK (pin 24) is not connected; PERSIL `_DSACK1` on `_BWT2` answers for it. This is the 16-byte repeat
    measured at 0x0310.
  - The CPU2 card's MNX401 (0x0160_0000, COPAIN EMNX) does channels C/D.
  - **Open:** MNXE is BA31 · `_CCPU` (A28) in the 1994 drawing, but C21 is open on this board. Traced 2026-11-18 [user]:
    A15 74HCT00 pin 1 = BA31 (J1 A15), pin 2 = A8 pin 8, pin 3 → A13 74HCT02 pin 2; A13 pin 3 = `_SADC` (PERSIL
    pin 19); A13 pin 1 → A224 pin 60. So **MNXE = BA31 · X · /`_SADC` = BA31 · X · BUF · /`_BAS`**, X = A8 pin 8.
    The `_SADC` qualifier replaces the 1994 `_CCPU` term. A8 is a 74HCT20; gate 2 has inputs VCC, VCC, BA23 and
    one untraced (Y), so X = /(BA23 · Y) and **MNXE = BA31 · /`_BAS` · BA25 · /BA24 · (/BA23 + /Y)**. With Y high
    that is BA31 reads of 0x0200–0x027F = channels A/B, as 8-38 says. Y is probably a strap or "CPU card has
    min/max" line; Y low would make A224 snoop all four channels [inferred]. Check: Y's level on the running board.
    **Decision (2026-11-18): hardware min/max is not used.** Min/max and histograms are done in software on the BBB; firmware keeps BA31 (PAGE) = 0, so A224 never snoops.
- **J1 C21 on this board is not connected** to PERSIL or RESINE, and does not trace anywhere obvious [user,
  2026-11-17]. The earlier "C21 → PERSIL pin 19" beep was B21 (BA1 → RESINE pin 2).

## 3. Contradictions between sources

1. **0x0310_0000 is the MNX401, not an "MMC413".** The 9304 decode gives `_SMNX` → A224 MNX401 [schematic,
   checked]. docs/16 §3.3 and docs/18 §3/§6 call the block "MMC413 acquisition control". 6.7.0 uses "MMC413" only
   for class 7, and "MDX command"/"MDX622[5]" on classes 8–10 [read]. The measured 16-byte repeat matches the
   MNX401's three address lines [measured], [schematic].
2. **Threshold DAC slots.** The 9304 manual (4-7) and docs/14 put the EXT threshold at 0x0300_0010 and per-channel
   thresholds at 0x18..0x1E. 6.7.0 on class 0 uses 0x12 (path A) and 0x10 (path B) [read], the schematic has only
   VTH_MTR1/2 on SSH8/9 and nothing on SSH12..15 [schematic], and the trigger works with 0x12 [measured].
3. **Trigger register width.** The 9304 manual (4-6) and docs/14 say a 40-bit MTR408 chain; the board has two
   74HC594 (16 bits) and two MTR408s, and 6.7.0 sends 2 bytes on class 0 [schematic], [read], [measured].
4. **TV/EXT word (device 10).** The manual (4-7) puts TVS2..0 in bits 14..12 and nothing in bits 3..0; the 9304
   drawing has the EXT relays (TEXT_ON_MTR2/1, EXT10) in bits 14..12 and ST0..3 in bits 3..0, and 6.7.0 follows the
   drawing [schematic], [read].
5. **FE word OF/10 (bit 2).** The manual (4-5) sets OF/10 at 2, 5, 10 mV and 200 mV; 6.7.0's ROM table sets it only
   at 2 and 5 mV (10 mV = `4840`, 200 mV = `0840`) [read]. Not measured.
6. **Trigger slope names.** The drawing names bit 0 SPOS and bit 1 SNEG; 0x02 triggers on a rising edge on a
   non-inverting range [measured 2026-11-15].
7. **Overload sum bit.** The manual (4-5) says "OVLSUM bit 5"; 6.7.0 and our firmware read bit 7 (DD15, the read
   mux output) and it works [read], [measured].
8. **Status bit 4.** The schematic and the manual call it `_PPOFF` (probe-power overload); 6.7.0 `331c` takes bit 4
   = 0 to mean "CAL DAC present" (hard option 0x10) [read]. Bits 7/6 (`_INTWD`/`_INTIIC`) are also 6.7.0's "930x"
   signature `c0`; on this board they probably just reflect the missing ProBus option [inferred].
9. **MTB411 ST bit 4.** The LC584 reading (docs/04, lc584/mtb411.md) is "triggered/done"; on the 9304 it sets once
   PE + 1 blocks are written, before any trigger, and 6.7.0 waits for it after arming [measured], [read].
10. **The "forced trigger" (MTB411 +0x0C ← 1).** docs/18 names it so after 6.7.0 `2be4a`; measured, it only clears
    ST bit 1 and never ends an acquisition; the LC584 name of the register is ITTEP [measured], [LC584].
11. **Device 11 read protocol.** 6.7.0 reads the status '165 without a strobe; our firmware strobes it first
    (`SER_STROBE_BEFORE`). Both give `c0`. With S/L on the raw `_STRA`, 6.7.0 sees the value latched at the last
    strobe of any device [read], [schematic], [inferred].
12. **docs/16 §3.3a internal staleness.** It first says "0x0300_0000: the MCL404 DAC is on the 9304's CPU card" and
    "0x0310_0000 silent"; later in the same section both answer on the main board. It also calls 0x0300_0000 "ch1
    offset"; 6.7.0, the manual and the schematic make it ch1 **gain** (offset is 0x0300_0002) [measured], [read].
13. **docs/15 §3 on 0x0320_0006.** It says "time-to-digital fine count, read only for classes 8–10". That is the
    read side on 9374-class boards; on the 9304 the address is the write-only `_SWREG` (buzzer, RMIE, CAL source)
    [read], [measured].
14. **MST412 addressing.** 6.7.0 writes six bytes (+0..+5), but the chip has three strobes CK0..CK2 and no address
    pins (9374 and 9304) [read], [schematic]. RESINE's equations are not printed [open].
15. **docs/18 §3 detail.** It says the MST412 bytes go "one byte per call"; `286b0` writes all six in one loop with
    `FUN_3070(1)` before each [read].
16. **Mock details.** `mock9304.c` comments that MTB411 data appears "120–135 ns after `_BAS`", while its own
    `MOCK_MTB_DATA_NS` and the measurement say 320 ns into the GPMC cycle; its default status is `c5`, the 9304
    reads `c0` [read], [measured].

## 4. Most important open questions

1. **Device 13 (`_MSTAT`) reads 0 always.** It blocks 6.7.0's way of calibrating thresholds and is the only MST412
   feedback; `tcal` works around it with `_ITMB`.
2. **MTB411 register semantics**: the +0x0C and +0x08 writes, MODE bits, ST bits 2/6/7, IT scale, +0x2D..3F.
   Needed for sub-sample trigger time and for a real (non-forced) auto mode.
3. **MNX401 on 0x0310_0000**: its register map, and whether the 0x043E write that we copy from `2be4a` is needed at
   all for a normal acquisition.
4. **MST412 byte-to-strobe mapping** (RESINE) and the meaning of the pattern rows: needed for any smart trigger.
5. **The fixed-time-read workaround vs the `_BWT` hardware fix** (U24 stage 3/4) for the next adapter revision.
6. **FE OF/10 at 10 mV and 200 mV** (manual vs 6.7.0): check the offset scale on those ranges.
7. **ADC-BUF (0x0320_0007) and the MDX407 `_SADC` region**: whether the 9304 has hardware there and whether 6.7.0
   writes it on a 64 K board.
8. **Status bits 7/6 and the "930x" test** on a 9304 with the ProBus option fitted.
