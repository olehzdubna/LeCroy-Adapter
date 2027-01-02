# 12 — BBB GPMC board, rev D (GPMC + 74-series logic, no CPLD/FPGA; LC584, 9374 and 9314)

Status: **rev D built; first bring-up 2026-12-12 in the user's 9314 and LC584 (§11).** Designed 2026-11-27:
schematic, logic simulation, routed PCB (DRC clean) and fab files (§9). Rev C is built and runs in the user's 9304
and 9374.

**Revision names (2026-11-26).** The board ordered on 2026-10-25 says "rev C" on its silkscreen and on the root
schematic sheet. The docs used to call it rev D after its sub-sheet titles. It is now **rev C** everywhere, and
**rev D** is the next board, this document.

**Rev D (2026-11-26)** turns the rev C bodges into parts:
- **Selectable `_BWT` delay.**
  - **U26 CD74AC153** feeds U24's chain from U11. SEQ1, SEQ2 or SEQ3 gives `_BWT1` 1, 2 or 3 BCK after `_BAS`;
    input 3 is tied low, so `_BWT1..4` are never asserted.
  - The select is CTRL bits 14/15 (BWTS0/1), held at 0 by R17/R18 while BUSEN = 0. 0 = 1 BCK, as on rev C.
  - The 9304's MTB411 needs 3 BCK (select 2). With 1 BCK, PERSIL's `_DSACK0` comes before the MTB411 is selected
    (docs/16 §3.3a).
  - U11 Q3 (SEQ3), unused on rev C, is the third input.
- **U24 is now a CD74AC175 (SOIC-16).** The path U11 → U26 → U24 has to settle within one BCK (62.5 ns). The worst
  case at 4.5 V and −40…85 °C:
  - with U24 an AC175: HC175 clock → Q 38 ns, plus AC153 data → Y 12.1 ns, plus AC175 setup 2 ns = 52 ns;
  - with U24 an HC175, as on rev C, its 25 ns setup alone would push the total past 62.5 ns.

  TI makes the AC175 only in SOIC-16. The AC parts take 5 V CMOS levels from the HC/AHCT outputs that drive them.
- **Bus time-out 4 µs.** U12 Q6 (64 BCK) instead of Q7 (128 BCK, 8 µs). It now ends a dead cycle before the GPMC's
  own 5.11 µs time-out, so that one can be enabled as a backstop (§3.1).
- **R16, 0 Ω: PP1 (U5 Q4) to J1 C21.**
  - Fitted by default. The LC584 needs PP1; on the 9374/9314, C21 is `_CCPU`, the AVENUE-A qualifier.
  - The 1992 9304 main board leaves C21 open, so driving it does no harm there (docs/14 §3).
  - Leave R16 out to isolate C21. On rev C the trace is cut by hand.
- **Silkscreen** "LC584 BBB GPMC board rev D".

New parts got references after the last rev C ones (U26, C29, R16–R18); everything else keeps its reference.
Software: rev C ignores CTRL bits 14/15. A CTRL shadow with them at 0 gives the rev C timing on both boards.

**Rev C (2026-10-25, built)** added what the 9374 and 9314 need ([14_multi_model_compatibility.md](14_multi_model_compatibility.md) §4).
Its odd-byte fix also corrected a bug of the earlier, unbuilt GPMC design on the LC584 itself.
- **U24 74HC175:** drives `_BWT1..4` (J1 C18…C15) 1–4 BCK after `_BAS`, through RN7 (33 Ω). The 9374 and 9314 main
  boards build `_DSACK` from `_BWT1`/`_BWT2`; the LC584 ignores them.
  - **Measured on the 9304 (2026-11-15):** 1 BCK is too early.
    - PERSIL's `_DSACK0` follows `_BWT1` by about 5 ns, before the MTB411 is selected.
    - The MTB411's data comes about 60 ns after `_DSACK0`.
    - So MTB411 reads give `ff` unless the firmware samples late (`bus_read8_fixed()`).
    - docs/16 §3.3a has the rev C bodge (RN7: 3 and 4 BCK onto C18/C17); rev D makes the delay selectable.
- **BA0F = CTRL bit 7:** ORed into BA0 (U17 gate D). The 8-bit acquisition-board chips sit on BD15..8, so an
  odd-address register is reached by an even-lane access with BA0F set (§3, §4).
- **`_DSACK0/1` pull-ups 1 kΩ** (RN8), as on the 9374 CPU board.
- **R15:** the HBCKC series resistor to B31. Fit it for the LC584 only; on the 9314, B31 is VCT, the RTC/NVRAM battery
  rail.
- **CTRL bit 4 (PP1)** drives J1 C21, which is `_CCPU` on the 9374/9314; software sets its level per model.
  - **Correction (2026-11-14), withdrawn 2026-11-17:** C21 was thought to be PERSIL pin 19 on the 9304. That beep
    was B21; C21 is not connected on the user's 9304 (docs/chips/README.md §2.1), so driving it is harmless there.
  - The rev C boards in the 9304 and the 9374 have the U5 pin 13 → C21 trace cut; rev D adds R16.

KiCad project: `hw/lc584gpmc_revD/`. It replaces rev B (doc 11: LC4256ZE CPLD + PRU), which is kept for reference.

## 1. Decisions (from the user, 2026-10-23)

| Topic | Decision |
|---|---|
| Programmable logic | **None.** No CPLD/FPGA; the BBB **GPMC** drives the bus |
| Structure | Like the old breadboard ([hw_notes.md](hw_notes.md) §1): a 16-bit address latch, two more '573-class latches for other lines, four 8-bit bus transceivers |
| Strobes | "A couple of discrete AND/OR gates" turn the GPMC's Intel-style signals (CS/OE/WE/ADV/BE) into 68k strobes |
| References | 9314 service manual (better scans), p. 229 = 9300-1-2 processor card connector; AM335x TRM SPRUH73Q and AM3358 datasheet; the user's BBB footprint `beaglebone.pretty/BEAGLEBONEBLACK.kicad_mod` |
| Unchanged from rev B | J1 = right-angle DIN 41612 C96 male into J6500; BBB below the board; 20-pin front-panel header J2; Digi-Key BOM check. The logic-analyser headers were dropped on 2026-10-24 (probe the chips directly) |

## 2. Architecture

```
 BBB GPMC (3.3 V)                      74AHCT (5 V, TTL inputs)                        J6500
 AD15..0 ──┬── ALE ─► U1,U2 '573  ───────────────────────────────────────► BA1..BA16
           ├── CS5 PAGE ► U3,U4 '574 ──────────────────────────────────────► BA17..BA31
           ├── CS5 CTRL ► U5 '574 ─────────────────────────► SDWA _SCKA _STRA _SCBA PP1 PP2 _RESET
           │              U6 '574 ─► SER_N, BERR_CLR_N, panel FPRT/RESET/SLED, LED
           ├── U7,U8 74LVC245 (lanes swapped) ◄──────────────────────────► BD15..0
           └── U9 74LVC245 ◄─ STATUS: SDRA _ITMB _INT4 _FAST LINE _FIN BERR BOOT
 CS0 OE WE ADV BE0 BE1 ─► U15 '08, U16 '02, U17 '32, U18 '04 ─► REQ, ALE
                         U11 '175 (BCK) ─► _BAS, _BDS ─► U10 '541 ─► _BAS _BDS _BUD _BLD BR_W BA0
                         U13 '74: BR_W hold, BERR flag     U12 '4040: 8 µs timeout
 WAIT0 ◄─ U20 74LVC244 ◄─ U19 1G11 BUSY ◄── _DSACK0/1, _BAS, timeout
 GPIO IRQs ◄─ U20 ◄─ _ITMB _INT4 (and panel FPCP/SDRD, SDRA, _FAST)
 SPI0/GPIO/PWM ─► U21 '541 ─► J2 front panel          X1 16 MHz ─► U18 ─► BCK _BCK HBCKC
```

The chips follow the breadboard: two address latches, two page latches and four transceivers
(U7/U8 data, U9 status, U10 strobes). Rev C adds a 16-bit CTRL register (U5/U6), the 3.3 V input
buffer U20, a front-panel buffer U21, and nine small gate/flip-flop chips.

- **Levels.** The 5 V side is 74AHCT, TI TSSOP (PW) parts. TTL inputs accept 3.3 V from the BBB, and the outputs give full
  5 V CMOS levels, which the 74HC4351 (BA8–10) and 74HC125 (`_RESET`) on the acq board need (hw_notes §3).
  - U11 '175 and U12 '4040 are plain HC: every input of theirs comes from 5 V logic.
  - U19 is a single 74LVC1G11 3-input AND at 5 V (SOT-23-6); its inputs are 5 V CMOS.
  - Option, not taken: almost every acq receiver is TTL-threshold (ABT, HCT, ispLSI; hw_notes §3), so most
    lines could be driven by 3.3 V LVC directly, leaving only BA8–10 and `_RESET` on a 5 V buffer
    (e.g. SN74LV1T34 / SN74LV4T125). This was not taken because the receivers on the missing timebase 1/6
    sheet are unknown.
  Every chip that drives a BBB pin is 74LVC powered from the **BBB 3.3 V** (P9_3/4). LVC inputs are 5 V
  tolerant and have Ioff, so the BBB is never back-powered.
- **Power.** +5 V from J6500 rows 5 → F1 2 A → BBB P9_5/6 (VDD_5V) and all 5 V logic. There is no
  regulator on the board; the 3.3 V parts use the BBB's rail.
- **BUSEN** (P9_15, 10 k pull-down) enables every backplane driver (latches, registers, U10, U21).
  While it is 0, pull resistors hold the strobes inactive, acq `_RESET` low, the panel in reset,
  `SER_N` = 1 and BERR clear.

## 3. Bus cycle (Intel → Motorola)

| Signal | Logic | Why |
|---|---|---|
| ALE | CS0 & !ADVn (U16) | U1/U2 are transparent during the address phase of CS0 only. CS5 register cycles do not disturb BA1..16, which keeps the serial device select stable |
| REQ | CS0 & (!OEn \| !WEn) (U15, U16) | Data phase of a CS0 cycle |
| REQ_AS | REQ & SER_N (U15) | In serial mode, no strobes |
| `_BAS` | U11 '175 Q1 (2nd BCK edge after REQ_AS), cleared asynchronously when REQ_AS drops | Gives BR_W, address and write data ≥ 1 BCK of setup, and keeps the strobes in step with BCK as on the original 68030 bus |
| `_BDS` | U11 Q2 (3rd BCK edge) | One BCK after `_BAS`, for reads too (the original asserts DS with AS on reads; slaves only wait longer) |
| `_BUD` / `_BLD` | `_BDS` \| BE0n / `_BDS` \| BE1n (U17) | GPMC low byte (AD7..0, even address) = 68k even byte = BD15..8 |
| BA0 | BE0n \| BA0F (U17 gate D, via U10) | 1 for odd-byte accesses; with BA0F set, an even-lane (BD15..8) access to an odd register of an 8-bit port |
| BR_W | U13 FF2: preset (1) while CS0 is idle, cleared by WE falling | Stays 0 until CS0 ends, i.e. after `_BAS`/`_BDS` have negated (R/W hold) |
| BUSY → WAIT0 | REQ_AS & !(`_BAS` asserted & any `_DSACK`) & !TO (U15, U17, U19, U20) | `_DSACK` counts only after `_BAS`, so a slowly negating `_DSACK` from the previous cycle cannot end the next one early |
| TO, BERR | U12 '4040 counts BCK while REQ_AS; Q6 after 64 BCK = 4 µs (rev C: Q7, 8 µs); U13 FF1 latches BERR | Bus probe (firmware service 0x180) without a kernel external abort. Original: ≈153 wait states |
| `_BWT1..4` | U24 '175 chain, ~Q outputs via RN7; input from U26 = SEQ1/2/3 or 0 (CTRL bits 14/15) | Wait-state lines the 9374/9314 main boards build `_DSACK` from: 1, 2 or 3 BCK after `_BAS`, or off (rev C: always 1 BCK) |
| Data | U7/U8: DIR = OEn, OE = CS0n; AD7..0 ↔ BD15..8, AD15..8 ↔ BD7..0 | Write data is held until CS0 ends; byte lanes are already in 68k order |

The acq board's 8-bit ports answer `_DSACK0` on BD15..8. Use byte accesses for them; the byte appears
at the even GPMC address.

**Correction, measured 2026-11-14:** a 16-bit word does **not** read in 68k order. Byte addresses match the 68k,
so the 68k high byte (BD15..8) is the GPMC *low* byte of a halfword: `rb 0x02C0_0010` = `0b`, while `rh` gives
`000b`. `sw/board/adapter.c` swaps the bytes in its 16-bit accesses, so the bus layer sees 68k values.

### 3.1 GPMC settings (GPMC_FCLK = 100 MHz, 10 ns per tick) **[verify on hardware with the LA]**

| CS0 (backplane) | Value | CS5 (registers) | Value |
|---|---|---|---|
| CONFIG1 | 16-bit, MUXADDDATA = AD-mux, async read/write, WAITREADMONITORING = WAITWRITEMONITORING = 1, WAIT pin 0 | CONFIG1 | 16-bit, AD-mux, async, no wait monitoring |
| CSONTIME / ADVONTIME | 0 / 0 | CS / ADV on | 0 / 0 |
| ADVRD/WROFFTIME | 2 | ADV off | 2 |
| WRDATAONADMUXBUS | **5** (address held 30 ns after ADV for the '573 via U16) | data on bus | 5 |
| OEONTIME / WEONTIME | 6 / 6 | WE / OE on | 6 |
| RDACCESSTIME | **≥ 16**: WAIT must not be sampled earlier than 100 ns after OE/WE (4 gate delays + LVC; with AHCT the margin grows) | access | 12 |
| OEOFFTIME = CSRDOFFTIME = RDCYCLETIME | 18 (+ wait extension). **CS off together with OE** so U7/U8 stop driving the moment DIR turns | WE off / CS off / cycle | 12 / 14 / 15 |
| WEOFFTIME / CSWROFFTIME / WRCYCLETIME | 18 / **25** / 25: CS0 stays low ≥ 60 ns after WE so BR_W and data outlast the strobes | | |
| CYCLE2CYCLEDELAY | **10** (15 until 2026-12-29, §11.39), same-CS and different-CS enabled: the slave releases BD before the adapter drives it again | | |
| GPMC_CONFIG WAIT0PINPOLARITY | **active high** (BUSY = 1 stalls) | | |
| GPMC_TIMEOUT_CONTROL | **disabled** (corrected 2026-11-13, see the note below) | | |

**GPMC time-out note (2026-11-13, from the TRM while writing `sw/board/adapter.c`):**
- The GPMC time-out counter runs from the start of the access until data arrives (TRM 7.1.2.3.8,
  ERRORTIMEOUT). Its maximum is 511 GPMC_FCLK = **5.11 µs**.
- On rev C, U12 ends a dead cycle only after **8 µs** (Q7, 128 BCK).
- So an enabled time-out would fire first on every silent address and raise an interconnect error, i.e. a CPU
  abort. The 93xx identification relies on silent addresses (docs/15 §5).

The firmware therefore disables the GPMC time-out and relies on U12. The WAIT0 pad gets the internal
pull-down, so a BBB without the adapter cannot stall on CS0.

**Rev D takes U12's Q6** (64 BCK = 4 µs), so the GPMC time-out can be enabled as a backstop
(`ad gpmcto on`). It did not keep the BBB from hanging without BCK, though (2026-12-29, §11.38). The originals time out in about 1 µs (docs/14 §4.5).

**The same change as a bodge on a built rev C board:**
- **Where:** U12 is a 74HC4040, TSSOP-16, on the top side at (135, 78). Net `TO` leaves **pin 13 (Q7)**.
  **Pin 4 (Q6)** is unconnected and sits opposite pin 13 across the package.
- **How:** lift pin 13 (or cut its trace right at the pad), then wire pin 4 to the `TO` trace.
- **Software:** after `ad init`, `ad gpmcto on` in `adaptertest` turns the 5.11 µs backstop on.
- **When it matters:** only if U12 cannot end a cycle (BCK stopped, U11–U13/U19 fault, 5 V side unpowered).
  Silent addresses are handled by U12 either way.

The values above are the ones the simulation uses (§6). Base addresses: CS0 128 KB is enough, but
16 MB is the smallest GPMC region. CS5 needs RS = gpmc_a1, which is word address bit A16 in AD-mux mode
(TRM table 7-5), so its registers sit at CS5 + 0x00000 (RS 0) and CS5 + 0x20000 (RS 1).

## 4. Register map

| Access | Register | Bits |
|---|---|---|
| CS0 + 0x00000..0x1FFFF | Backplane window | BA16..1 = offset, BA0 = byte lane, BA31..17 = PAGE |
| CS5 + 0x00000, write | PAGE (U3/U4) | 14..0 = BA31..17 (e.g. 0x1A20 for 0x3440_0000), 15 spare |
| CS5 + 0x20000, write | CTRL (U5/U6) | 0 SDWA, 1 `_SCKA`, 2 `_STRA`, 3 `_SCBA`, 4 PP1 (9374/9314: `_CCPU`, through R16), 5 PP2, 6 `_RESET` (acq), 7 BA0F · 8 SER_N, 9 BERR_CLR_N, 10 panel FPRT_N, 11 panel RESET_N, 12 panel SLED_N, 13 LED_N, 14–15 BWTS0/1 (rev D: `_BWT1` 1/2/3 BCK after `_BAS`, 3 = off; spare on rev C) |
| CS5 + 0x00000, read | STATUS (U9, AD7..0 only) | 0 SDRA, 1 `_ITMB`, 2 `_INT4`, 3 `_FAST`, 4 LINE, 5 `_FIN`, 6 BERR, 7 panel BOOT_N |

The registers are write-only; software keeps a shadow copy of CTRL. **Init order:** write CTRL (with
BERR_CLR_N = 0, then 1) and PAGE while BUSEN = 0 (the '574s clock independently of OE), then set
BUSEN = 1, then release `_RESET` through CTRL bit 6.

### 4.1 Bit-serial window (replaces GALs SEVERE/SAVEUR, docs/07 §5.5)
1. PAGE = 0x1A20 (0x3440_0000), CTRL.SER_N = 0.
2. A CS0 write to the device base (e.g. +0x3000 for 0x3440_3000) latches the address. BA16..12 select the
   device; the LC584 also decodes BA11..10 for its DACs and DDS at 0x3441_B000..BC00. In serial mode the write
   finishes at once with no `_BAS`.
3. Per bit, two CTRL writes: {SDWA = bit, `_SCKA` = 0}, then {SDWA = bit, `_SCKA` = 1}. Receivers shift on
   the rising edge. For reads, read STATUS.SDRA.
4. Strobe: CTRL `_STRA` = 0, then 1 (`_SCBA` the same way for 0x3440F000).
5. CTRL.SER_N = 1.

Each CTRL write takes about 150–300 ns, so a bit takes ≈ 0.5 µs. This matches the conservative rate in
07 §5.5. Because every step is a GPMC access, all serial and parallel traffic stays in program order;
mixing GPIO writes with GPMC writes would not guarantee that.

## 5. BBB pins **[verify against the BBB SRM and the device tree]**

| Pin | Function | Pin | Function |
|---|---|---|---|
| P8_25,24,5,6,23,22,3,4 | gpmc_ad0..7 | P8_19,13,14,17,12,11,16,15 | gpmc_ad8..15 |
| P8_26 | gpmc_csn0 | P8_7 / P8_8 / P8_10 / P8_9 | advn_ale / oen_ren / wen / be0n_cle |
| P9_12 | gpmc_be1n | P9_11 | gpmc_wait0 |
| P9_13 | gpmc_wpn ball, **mode 2 = gpmc_csn5** | P9_23 | gpmc_a1 = RS |
| P9_15 | BUSEN (gpio1_16) | P9_24 / P9_26 | `_ITMB` / `_INT4` IRQ (gpio0_15 / gpio0_14) |
| P9_41 / P9_42 | SDRA (PRU0 r31_16 option) / `_FAST`; set the second ball of each to input | P9_14 | panel CK4M, ehrpwm1A (mode 6) |
| P9_17/18/21/22 | SPI0 → panel SFPR/SDWD/SDRD/SCKD | P9_27 / P9_30 | panel CPFP_N out / FPCP_N in |
| P9_19/20 | I2C2: DS3231 RTC, 24LC256 cape EEPROM | P9_16, 28, 29, 31, P8_18 | spare, reachable on the stack-through sockets |

- **eMMC:** gpmc_ad0..7 are the eMMC data lines. Disable eMMC in the device tree and boot from µSD
  (erase the eMMC, or hold the boot button). Leave P8_20/P8_21 (eMMC CMD/CLK = gpmc_csn2/csn1) unused, so
  the eMMC never sees a clock while the AD bus toggles.
  - **Measured with an eMMC BBB (§11.13): no interference.** The eMMC acts on its command line only, and
    P8_20 stays high.
  - The clock rule is not met yet: the µSD loader leaves a 400 kHz card clock running on P8_21. Stopping it
    needs a firmware change [open, §11.13].
  - The ROM tries the eMMC before the µSD. So the eMMC must hold no boot image.
- **HDMI** keeps P8_27..46. Disable HDMI audio if P9_28/29/31 (McASP0) are used as spares. P9_25 is the
  audio oscillator; leave it open.
- GPMC control lines have 10 k pull-ups to BBB 3.3 V, so nothing toggles before the pin-mux is set.

## 6. Logic simulation (`hw/lc584gpmc_revD/sim.py`)

The simulator reads the **netlist from circuit.py**: chip models by pin name, 33 Ω arrays as joins,
10 k / 1 k as weak pulls, 0 Ω as joins, per-family delays (AHCT 7, AC 6, HC 15, LVC 5, LVC1G 4 ns per stage; `SIM_SCALE` scales them all, and the suite passes from 0.3× to 1.75×). Around it are a GPMC master with the §3.1 timing,
a 68k slave that asserts `_DSACK1` 150 ns after `_BDS` and drives BD on reads, and a 16 MHz BCK.
Result: **all 27 checks pass** (rev D, 2026-11-26, at every corner from 0.3× to 1.75×; rev C had 24).

| Check | Result |
|---|---|
| BUSEN = 0 | strobes idle, `_RESET` low, registers writable |
| PAGE + CS0 write to 0x3440_2468 | BA = 0x3440_2468, BD = 0xCDAB for GPMC 0xABCD (lanes), `_BUD`+`_BLD` |
| R/W and strobe order | BR_W 93 ns before `_BAS`, `_BDS` 62 ns after `_BAS`, BR_W held 44 ns after `_BAS` negates |
| Cycle time | write 690 ns, read 680 ns with a 150 ns slave (≈ 2.9 MB/s for 16-bit reads) |
| Read | BD 0x5678 → AD 0x7856 |
| Odd byte write | BA0 = 1, `_BLD` only |
| `_BWT1..4` (rev C/D, select 0) | 45, 107, 169, 231 ns after `_BAS` (1–4 BCK); released with the cycle |
| `_BWT` select 1 / 2 / 3 (rev D) | `_BWT1` 107 / 169 ns after `_BAS` (2 / 3 BCK), the others 1 BCK apart while the cycle lasts; 3: all stay high |
| BA0F byte write / read (rev C) | BA0 = 1, data on BD15..8, `_BUD` only; read returns BD15..8 on AD7..0 |
| `_BWT1`-gated slave (9374/9314 style, rev C) | answers; 610 ns read |
| Slow slave (300 ns) | honoured |
| No slave | cycle ends after 4.24 µs (rev D, 64 BCK; rev C 8.26 µs), BERR = 1, STATUS bit 6 = 1, cleared by CTRL bit 9 |
| Serial mode | CS0 access without `_BAS`, 400 ns; `_SCKA` pulse and SDWA from CTRL; address kept across CS5 writes |

Faults the simulation found and that are now fixed in the design:
- SER_N/BERR_CLR_N floated while U6 was disabled → added the pull array.
- SDRA had no pull-up; the acq 74HCT251 tri-states it when BA15 = 1 → added.
- A stale `_DSACK` could end the next cycle → BUSY now requires `_BAS`.

Three GPMC timing minimums come from the simulation:
- WRDATAONADMUXBUS ≥ ADV off + 30 ns;
- WAIT sampled ≥ 100 ns after OE/WE;
- CS0 ≥ 60 ns past WE, and 150 ns between cycles.

## 7. 9314 connector comparison (9314 manual p. 229, 9300-1-2 processor card J1/J2, 1994)

Full comparison, with the shared pins and open questions: [13_connector_9314_vs_lc584.md](13_connector_9314_vs_lc584.md).

Rows a/b/c match J6500 (docs/06 §1) on every pin except these, which the LC584 reassigned:

| Pin | 9314 | LC584 J6500 | Pin | 9314 | LC584 J6500 |
|---|---|---|---|---|---|
| C21 | `_CCPU` | PP1 | A21 | `_HALT` | BA30 |
| C20 | `_EXEP` | BA28 | A20 | `_BOOT` | BA29 |
| C19 | `_BERR` | BA26 | A19 | `_WDOF` | BA27 |
| B31 | VCT | HBCKC | A18 | `_BR` | `_TA` |
| B30 | `_TEST` | `_FIN` | A17 | `_BG` | `_DBB` |
| B29 | `_ITST` | `_FAST` | A16 | `_BGACK` | PP2 |

The 9314 also passes the bus through a female J2 (3×32-AA-F-SC) for a second card. `_BWT1..4` sit on
the same pins (C15–C18) in both. On the LC584 no surviving receiver was found (hw_notes §3); the unbuilt first
GPMC design held them inactive with pull-ups, and rev C/D drive them (U24). **[verify]** against the missing
timebase 1/6 sheet. On the LC584, rev D can switch them off (CTRL bits 14/15 = 3).

## 8. BOM (Digi-Key, digikey.com.mx; every line re-checked 2026-11-27) — `hw/lc584gpmc_revD/bom.csv`

Logic is TI in TSSOP (PW) unless noted. Digi-Key numbers are for cut tape. Stock is from 2026-11-27; every part is Active.

| Part | MPN | Digi-Key | Stock |
|---|---|---|---|
| U1, U2 '573 | SN74AHCT573PWR | 296-1121-1-ND | 12,453 |
| U3–U6 '574 | Toshiba 74VHCT574AFT (VHCT = AHCT: TTL inputs, same speed; also the LCSC part). SN74AHCT574PWR is 0 until 2027 and its PW tube is obsolete | 74VHCT574AFTCT-ND | 739 |
| U7, U8, U9 '245 (3.3 V) | SN74LVC245APWR (the reel part, as cut tape; the PW tube is 0 now) | 296-1233-1-ND | 69,205 |
| U20 '244 (3.3 V) | SN74LVC244APW (tube; the PWR reel is 0, 2,000 due 2026-12-14). Low stock: buy early | 296-26609-5-ND | 118 |
| U10, U21 '541 | Nexperia 74AHCT541PW-Q100J (same AHCT part, automotive grade). SN74AHCT541PWR is 0 until 2027; alternative SN74AHCT541PWRG3, 296-40538-1-ND, 916 | 1727-74AHCT541PW-Q100JCT-ND | 4,074 |
| U11 '175 (rev C: also U24) | SN74HC175PWR | 296-8258-1-ND | 4,434 |
| U24 '175 (rev D, SOIC-16) | CD74AC175M96 | 296-31543-1-ND | 1,745 |
| U26 '153 (rev D) | CD74AC153PWR | 296-CD74AC153PWRCT-ND | 2,986 |
| U12 '4040 | SN74HC4040PWR | 296-8325-1-ND | 32,703 |
| U13 '74 | SN74AHCT74PWR | 296-4773-1-ND | 7,102 |
| U14 '139 | SN74AHCT139PWR | 296-4671-1-ND | 1,126 |
| U15 '08 | SN74AHCT08PWR | 296-1107-1-ND | 5,430 |
| U16 '02 | SN74AHCT02PWR | 296-4639-1-ND | 3,202 |
| U17 '32 | SN74AHCT32PWR | 296-1119-1-ND | 3,438 |
| U18 '04 | SN74AHCT04PWR | 296-1106-1-ND | 1,701 |
| U19 3-input AND | SN74LVC1G11DBVR (SOT-23-6) | 296-16810-1-ND | 73,420 |
| X1 16 MHz | ECS-3225MV-160-BN-TR3. Datasheet: 1 = tri-state (high or open = run), 2 GND, 3 out, 4 VDD (1.62–3.63 V, so BBB_3V3 only); the numbering matches the KiCad ASE footprint | 50-ECS-3225MV-160-BN-TR3CT-ND | 7,868 |
| C26, C27 10 µF | Murata GRM21BR61E106KA73L (±10 %; the ±20 % MA73K is 0) | 490-5523-1-ND | 1,506,925 |
| R16 0 Ω (rev D) | Panasonic ERJ-3GEY0R00V | P0.0GCT-ND | 4,036,566 |
| RN8 `_DSACK` pull-ups (rev C) | Bourns CAY16-102J4LF, 4 × 1 kΩ (2 used), same family as the 10 k / 33 Ω arrays; Digi-Key MX 2026-10-25: active | CAY16-102J4LFCT-ND | 146,420 |
| F2 front-panel polyfuse | Littelfuse 1206L050YR (the old number F3470CT-ND no longer exists) | F2112CT-ND | 4,932 |
| J7 BBB headers (rev D) | 2 × 2×23 male header, 2.54 mm, on the top side; **the user has them**. Reference part Samtec TSW-123-07-G-D: 2.54 mm plastic, 5.84 mm mating pins, so the BBB PCB sits about 11 mm up (2.54 + its 8.5 mm sockets). Rev C used 2 × Samtec ESQ-123-14-G-D stack-through sockets (SAM9321-ND) | 612-TSW-123-07-G-D-ND | 566 |
| J2 front panel (rev D) | 3M N2520-5002-RB, 2×10 shrouded header, **right angle** (rev C: N2520-6002-RB vertical, MHC20K-ND). Its mating face is 9.91 mm from the near pin row (3M TS-0770-K), 0.83 mm nearer the pins than the KiCad footprint outline | MHE20K-ND | 2,430 |
| J8 RTC battery | JST B2B-PH-K-S (2 mm, vertical); CR2032 with leads on PHR-2 (455-1165-ND) + 2 × SPH-002T-P0.5S, sold as a strip of 100 (455-1127-100-ND; the cut-tape number is gone). No crimp tool: 455-3082-ND, a lead crimped at both ends, cut in half. Replaces the Keystone 3034 holder (too big) | 455-1704-ND | 315,634 |
| BBB mounting | 4 × Würth 970110321, M3 F-F hex standoff, 11 mm (length = BBB height on J7, verify); 8 × APM Hexseal RM3X6MM 2701, M3 × 6 pan head, 335-1156-ND (72,143) | 732-10550-ND | 23,186 |

TI's 3.3 V-in / 5 V-out LVxT parts are stocked if needed: SN74LV1T34DBVR (296-37176-1-ND) and
SN74LV4T125PWR (296-40545-1-ND). The other lines (J1 1195-1155-ND 8,445; DS3231SN# 872; 24LC256 6,721; F1, D1, the
LEDs, resistors, arrays and capacitors) are in stock with the numbers in `bom.csv`.

**LCSC / JLCPCB BOM** (`bom_lcsc.csv`, from `bom_lcsc.py`, stock read from the JLCPCB library 2026-10-25). Same
C-numbers on lcsc.com; the columns load into JLCPCB's BOM upload. Substitutes where the Digi-Key part has no LCSC
stock, all pin- and footprint-compatible:

| Refs | Digi-Key part | LCSC part | Why it is OK |
|---|---|---|---|
| U10, U21 | Nexperia 74AHCT541PW-Q100J | TI SN74AHCT541PWR (C50989) | same AHCT part |
| U16 | SN74AHCT02PWR | onsemi MC74ACT02DTR2G (C463798) | TTL inputs for the 3.3 V GPMC signals; faster |
| U17 | SN74AHCT32PWR | Nexperia 74AHCT32PW-Q100J (C554657) | same AHCT part |
| U13 | SN74AHCT74PWR | Nexperia 74AHCT74PW,118 (C554714) | same AHCT part |
| U11 | SN74HC175PWR | Nexperia 74HC175PW,118 (C546669) | same HC part |
| X1 | ECS-3225MV-160-BN-TR3 | ECS-2333-160-BN-TR (C2451111) | 3.3 V, 3.2 × 2.5 mm; pin 1 tri-state (high/open = run), 2 GND, 3 out, 4 VDD per the ECS datasheet |
| C25 | T520V107M010ATE050 | KEMET T495D107K010ATE100 (C122321) | 7343 pads; D case is 3.1 mm tall |
| C26, C27 | GRM21BR61E106KA73L | Samsung CL21A106KAYNNNE (C15850) | same value and rating |
| D1 | Littelfuse SMBJ5.0A | Vishay SMBJ5.0A-E3/52 (C61069) | same part number |
| J2 | 3M N2520-5002-RB | ZHOURI DC3-2.54-20PAL (C5156671) | 2 × 10 right-angle shrouded header; check its drawing against the footprint |

J7 is the user's own 2 × 23 headers (LCSC has no 2 × 23 male header in stock). The rev D parts are at
LCSC under their own numbers (2026-11-26): CD74AC153PWR C49259341 (230 in stock), CD74AC175M96 C8180 (only 17),
ERJ-3GEY0R00V C122704.

## 9. Files

`hw/lc584gpmc_revD/`:
- `chips.py`: pinouts.
- `circuit.py`: parts and nets (single source of truth).
- `gen_sch.py` (+ `schlib.py`, `schdraw.py`): produces `lc584gpmc.kicad_sch` and eight sheets, drawn the
  traditional way:
  - stock KiCad 74xx gate symbols and power symbols;
  - real wires, laid out by an A* router in `schdraw.py` (wires only cross at right angles, every T-joint has a junction);
  - buses with entries for AD / BA / BD;
  - global labels only where a signal leaves the page.

  Sheets:

  | Sheet | Contents |
  |---|---|
  | backplane | J1 + strobe drivers + pull-ups |
  | addrdata | address latches, data transceivers |
  | registers | CS5 decode, PAGE, CTRL, STATUS |
  | **glue** | the Intel → Motorola logic, frames A–F |
  | host | BBB + input buffers + RTC/EEPROM |
  | frontpanel | front-panel connector J2 |
  | power | supply, PWR_FLAGs, LEDs |

  `gen_sch.py` re-checks connectivity from the drawn wires.
- `check_kicad.py`: runs KiCad ERC and compares KiCad's exported netlist with circuit.py.
  - Netlist: identical, 200 nets (rev D, 2026-11-26).
  - ERC: 1 warning. U9's B pins are inputs here (DIR tied low), but the stock '245 symbol types them tri-state.
  - Bus-member local labels share names with global labels on purpose; the bus's global label carries them. That ERC rule is set to ignore in the project.
- `sim.py`.
- `bom.py` → `bom.csv` (R15 and R16 carry their fit notes).
- `bom_lcsc.py` → `bom_lcsc.csv` (LCSC/JLCPCB numbers; `--stock` refreshes the stock column).
- `lc584gpmc_sch.pdf`.
- `gen_pcb.py` → `lc584gpmc_placed.kicad_pcb`: placement, layer stack and GND fan-out (run with
  KiCad's python, `$KPY`).
  - 100 × 100 mm, 4 layers:
    - F.Cu and B.Cu: signals plus a GND pour;
    - In1: solid GND plane; every SMD GND pad has a short stub and a via to it;
    - In2: signals and supply traces.
  - **Rev D mechanics (the user, 2026-11-26).** In the LC584, J6500 sits deep in a metal shield. So:
    - J1 hangs over the bottom edge. The board edge is 5.3 mm from row a, the footprint's board-edge line from
      Harting's catalogue, and the body reaches 7.44 mm past the edge. The user measured about 5.5 and 7.5 mm. Rev C
      had the connector's front face at the edge, 7.44 mm too deep.
    - The BBB's edge must be at least 17.5 mm from row c. It is 20.9 mm.
    - **Sides:** under the BBB, all parts are on the bottom (B) side. Below the BBB's lower edge (y 118.7), the bottom
      side is too close to the shield (the user, 2026-11-27), so the parts between the BBB and J1 are on the top (F)
      side: U7, U8, U10, C7–C9, C25, D1, F1, R1, RN1, RN3–RN5. The status LEDs D2/D3 are on the top side too, left of
      the BBB, so they can be seen. Nothing else on the top side is under the BBB: only J1, J2 and the headers J7.
  - The BBB is on the **top** side, upside down: its P8/P9 sockets sit on J7, two 2 × 23 male headers, about 11 mm
    up.
    - The Ethernet / DC-jack end is up, overhanging the top edge by 17.6 mm (rev C: 10 mm, under the board). It is
      moved up 7.62 mm so the first header pins are about 1.2 mm from the top edge (pad edge to board edge).
    - Upside down, P8 and P9 swap sides: `BEAGLEBONEBLACK_FLIP` is the user's footprint mirrored in local y. P8 is
      the column at x ≈ 99, P9 the one at the right edge.
    - The RJ45 (about 13 mm tall) hangs down from the BBB past the top edge, so a 3 mm notch remains under it. The
      USB-A and DC jacks are past the edge.
  - J2 is a **right-angle** 2 × 10 on the top side, at the left edge near the top, toward the front panel.
    - It is rotated 180° so its opening faces the edge (shroud front at x 50.5). The pins are at x 61.2 / 63.8 and
      y 56.0–78.9, pin 1 at the bottom right.
    - Check the cable's key and twist against the panel before ordering.
  - TSSOP logic (bottom side, except U7/U8/U10):
    - address/data latches U1–U5 in a row between the headers (y ≈ 98), over the BA columns of J1;
    - CS5 decoder U14 above that row;
    - left of P8: STATUS U9 and CTRL U6;
    - glue logic (U11–U13, U15–U19, X1, U26, U24) between the headers, near the GPMC pins at the top of P8/P9;
    - BBB input buffer U20 next to P9;
    - data transceivers U7/U8 and strobe driver U10 at the bottom left, over the BD columns of J1, on the top side;
    - the RTC, EEPROM and battery connector J8 at the top left, and the front-panel buffer U21 next to J2.
  - Each IC's rotation is picked by wire length (nearest same-net pad, summed over its signal pins).
  - Passives are placed next to their pins, on the side of their zone (`side_of` in `gen_pcb.py`: bottom side above
    the BBB's lower edge, top side below it), with at least 0.8 mm between courtyards. A 1.27 mm
    band above J1's courtyard is kept free. D1, F1 and the 100 µF bulk capacitor C25 have fixed spots right of
    centre, away from the ICs.
  - Rev D: no passives within 3.5 mm above the U1–U5 row (`LATCH_CLEAR`). The G_AD bus comes down from J7 into the
    latch inputs there. With RN2 placed 2 mm above U1, U1.8 (G_AD6) was boxed in on every layer and could not be
    routed. RN2 now sits below the row, between U1 and U2.
  - GND fan-out: each stub leaves along the pad's own axis, away from the body. Rev D's first placement aimed it from
    the IC centre, which clipped the neighbouring pad at 0.65 mm pitch on mid-row TSSOP pins (U13.12, U26.3, U20.19).
- `route.sh` → `lc584gpmc.kicad_pcb`, the **routed board**:
  1. two Freerouting 2.4.1 passes (`route_prep.py`, `merge_routes.py`);
  2. a grid maze router for what Freerouting leaves open (`finish_export.py` → `finish_route.py` → `finish_apply.py`;
     0.05 mm grid, F/In2/B, through vias, class clearances, octilinear smoothing);
  3. F/B GND pours (`pour.py`);
  4. DRC.

  The finisher stage is `finish.sh`. If a pad has no free path, it rips up the other-net track runs within 1.5 mm and
  re-routes, for up to 3 rounds; this is a last resort, because it can cascade. It keeps the round with the fewest
  unconnected items: on rev D's first try the rip-up rounds went 8 → 17 → 26 open.
  `local_rip.py` removes the given nets' tracks near one point, for a hand-steered retry of a single blocked pad.
- **Channel swaps** (2026-10-25): every channel of an octal latch/buffer is identical, so `gen_pcb.py` picks each
  chip's channel order by minimum total wire length, which uncrosses the BA bus above J1. The choice is saved in
  `swaps.json`, which `circuit.py` applies, so the schematic follows. Swapped: U1–U6, U20. Chips that would gain
  < 2 mm are left as drawn (U9, U21). The logic simulation and the KiCad netlist check pass with the swaps.
  - Result, rev C (2026-10-25): 3623 track segments, 538 vias; about 3.3 m on F, 4.1 m on In2, 2.2 m on B
    (the unbuilt first GPMC layout was 3419 segments, 493 vias). Freerouting left 4 power/ground stubs; the finisher completed them
    without rip-up.
  - DRC: 0 errors, 0 unconnected. 60 silkscreen warnings (reference text over pads and vias). One library-mismatch
    warning on J7, because its silkscreen was moved to F.Fab on purpose.
  - **Result, rev D (2026-11-27, with the parts below the BBB on the top side):** 4021 track segments, 574 vias; about
    2.7 m on F, 5.4 m on In2, 3.3 m on B. Supplies: about 50 cm of +5V and 30 cm of 3V3, as 0.4 mm traces. Freerouting
    left 2 connections open, the 3V3 and +5V links between neighbouring J7 pins (P9_3–4, P9_5–6); the finisher added
    them, without rip-up. DRC: 0 errors, 0 unconnected. 59 silkscreen warnings, plus the J7 library mismatch
    (`BEAGLEBONEBLACK_FLIP`, silkscreen on F.Fab as in rev C).
  - Plots (rev D1): `lc584gpmc_pcb_top.pdf`, `_bottom.pdf` (mirrored, seen from below), `_in2.pdf`.
- `revd1.py` → **rev D1** (the user, 2026-12-14), applied to the routed board in place. No part is re-placed and no
  track re-routed; `gen_pcb.py` and `route.sh` still give rev D.
  - The left and right edges get a cut-out 3 mm wide and 30 mm high, up from the bottom edge (y 120–150). There
    the board is 94 mm wide (x 53–147), the width of J1's mounting flanges (its F.Fab outline). Only the GND pours
    were in those strips. J1's silkscreen outline, 0.26 mm outside the flanges, is trimmed to the new edges.
  - J8, the battery connector, moves to the top side. It is flipped and turned so its pads stay in place (pin 1 VBAT
    at x 91, pin 2 GND at x 93, y 57). The housing ends 0.4 mm short of the BBB's edge.
  - Bottom-side labels:
    - U14 and U26 lay on top of each other between the two chips. U26 is now above its chip, U14 below its own.
    - R3, R18, C20 and U1 lay on the BBB header pads. R3, C20 and U1 are now above their parts, R18 below.
    - R6 moves to the left of R6, to make room for R18's label.
  - Silkscreen clean-up (the user, the same day): the 38 other labels on a pad, another label or a silkscreen line
    move next to their own parts. A search for clear spots placed them, three by hand. C17 and R17 have no room
    for 1 mm text, so their labels are 0.8 mm high.
  - DRC: 0 errors, 0 unconnected, no silkscreen warnings (rev D: 59). Two library mismatches: J7 as before, and J1
    for its trimmed silkscreen. The schematic-parity entries are the same 260 naming differences as in rev D.
- `hw/lc584gpmc_revC/fab/` (2026-10-25, rev C, as ordered; the rev C design is `hw/lc584gpmc_revC/`): `lc584gpmc_revC_gerbers.zip` (gerbers, Excellon drills, job file), placement
  `lc584gpmc_cpl_top.csv`, `drc_final.json` and a `README.md` with the order parameters.
- `hw/lc584gpmc_revD/fab/` (2026-11-27, rev D, built): `lc584gpmc_revD_gerbers.zip` (silkscreen clipped at the mask
  openings), placement `lc584gpmc_cpl_top.csv` / `_bottom.csv` (SMD on both sides), `drc_final.json` (with the
  schematic-parity check: naming differences only) and a `README.md` with the order and assembly notes. The board's
  title block says rev D (set in gen_pcb.py), so the job file does too.
- `hw/lc584gpmc_revD/fab/revD1/` (2026-12-14, rev D1, not ordered): the same set of files for rev D1, `lc584gpmc_revD1_gerbers.zip`.
  J8 is in the top placement file now. The title block says rev D1 (set in `revd1.py`).
- `lib/lc584gpmc.pretty/BEAGLEBONEBLACK.kicad_mod`: the user's footprint. **Pads B1–46 = P8, C1–46 = P9** (confirmed by the user 2026-10-24); M1–M4 are the standoff holes.
  `BEAGLEBONEBLACK_FLIP.kicad_mod` (rev D) is the same footprint mirrored in local y, for the BBB upside down on the top side.

## 10. Open items
1. Check the BBB pin-mux (§5) against the SRM: csn5 on P9_13 in mode 2, gpmc_a1 on P9_23, and the P9_41/42 double balls.
2. WAIT polarity bit and access-time rules in TRM §7.1.2.3. First test: logic analyser clipped on the chips with an empty
   backplane (expect BERR after 8 µs on rev C, 4 µs on rev D), then the real acq board.
3. **Rev D PCB:** placed and routed with the rev D netlist and the user's mechanics, DRC clean; fab files in
   `hw/lc584gpmc_revD/fab/` (§9, 2026-11-27). **Rev D1** (2026-12-14) adds the 3 × 30 mm side cut-outs at J1, J8 on
   the top side and a cleaned-up silkscreen; its fab files are in `hw/lc584gpmc_revD/fab/revD1/` (§9).
   Still to do or check:
   - review the routing by eye. The supply tracks were checked on 2026-11-27 with a DC solve of the copper. All supply
     nets are 0.4 mm traces with no plane. At typical load (BBB 0.5 A, panel 0.2 A, logic 0.14 A) the BBB's VDD_5V is
     146 mV below F1, where rev C, which runs, has 185 mV. At 1 A BBB plus 0.5 A panel it is 280 mV, with about 20 °C
     rise on the outer layers. BBB_3V3 drops 7 mV;
   - clean up the silkscreen (done in rev D1, §9);
   - rev D: the BBB height on the user's headers (about 11 mm) and the M3 standoffs to match;
   - rev D: J1's board-edge distance (5.3 mm to row a) against the real connector and the shield;
   - J1 position against the acquisition-board card guide.

4. Still from rev B: J1 mechanics, J2 keying, `_FIN`/`_FAST`/LINE direction, and the missing timebase 1/6 sheet.
5. PP1/PP2 (CTRL bits 4/5) are the register-window and buffer-memory-window selects into MTC428-1 (docs/06 §3.1).
   **Answered 2026-12-12 (§11.2):**
   - PP1 = 1, PP2 = 0 opens the register window.
   - PP1 = 1, PP2 = 1 opens the buffer window.
   - Neither select alone, nor PP = 00, reaches the buffer.

   So PP1 acts as "acquisition-board access" and PP2 as "buffer rather than registers". Keep PP = 00 for serial
   cycles.
6. **BBB with eMMC (§11.13):** stop the card clock and take P8_20/P8_21 off the MMC function in `adapter_init()`;
   keep P9_24/P9_26 off DCAN1 before `ad init`. No fault was seen without these.

## 11. Bring-up, and how the LC584's functions work

Each section is in a file by its subject since 2027-01-01. The numbers stay: code, tools and documents name them as "docs/12 §11.x".
`docs/log/` is a diary, `docs/lc584/` says how things work and what was measured; where two sections disagree the later one is right.
A new section gets the next number, in the file of its subject and in this list.

| § | Subject | File |
|---|---|---|
| 11.1 | In the 9314 (the "9304" of docs/18) | [log/bringup.md](log/bringup.md) |
| 11.2 | In the LC584 (R15 refitted) | [log/bringup.md](log/bringup.md) |
| 11.3 | First acquisition in the LC584 (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.4 | Front ends, digitizer trims and the calibration square wave in the LC584 (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.5 | Firmware 1213-1458 and a signal on the channel 1 BNC of the LC584 (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.6 | Firmware 1213-1523 and the CAL BNC on the channel 2 BNC of the LC584 (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.7 | The CAL BNC on the channel 3 BNC, and the ripple on its signal (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.8 | The CAL BNC on the channel 4 BNC, and the volt scale from its 1.00 V (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.9 | Two channels and one channel: the routing of the switchyard (2026-12-13) | [lc584/sampling.md](lc584/sampling.md) |
| 11.10 | The interleave clock: one input on two and on four digitizers (2026-12-13) | [lc584/sampling.md](lc584/sampling.md) |
| 11.11 | 2 GS/s on four channels (2026-12-13) | [lc584/sampling.md](lc584/sampling.md) |
| 11.12 | 8 GS/s on one channel (2026-12-13) | [lc584/sampling.md](lc584/sampling.md) |
| 11.13 | A BeagleBone Black with eMMC on the adapter (2026-12-13) | [log/bringup.md](log/bringup.md) |
| 11.14 | Gain calibration with the CAL signal: the channel 2 input (2026-12-13/14) | [log/gain_calibration.md](log/gain_calibration.md) |
| 11.15 | Gain calibration with the CAL signal: the channel 3 input (2026-12-14) | [log/gain_calibration.md](log/gain_calibration.md) |
| 11.16 | Gain calibration with the CAL signal: the channel 4 input (2026-12-14) | [log/gain_calibration.md](log/gain_calibration.md) |
| 11.17 | Gain calibration with the CAL signal: the channel 1 input (2026-12-14) | [log/gain_calibration.md](log/gain_calibration.md) |
| 11.18 | Real signals on the wave port: first run with the screen (2026-12-20) | [log/bringup.md](log/bringup.md) |
| 11.19 | The slow time bases: the MCG426's ÷80 and ÷160 and the MTB411 divider (2026-12-20) | [lc584/sampling.md](lc584/sampling.md) |
| 11.20 | VAR: any V/div from 2 mV to 10 V (2026-12-20) | [lc584/inputs.md](lc584/inputs.md) |
| 11.21 | Roll: reading the memories while the acquisition runs (2026-12-20) | [lc584/acquisition.md](lc584/acquisition.md) |
| 11.22 | Roll on the screen: the roll task, the wave port's roll request (2026-12-20) | [lc584/acquisition.md](lc584/acquisition.md) |
| 11.23 | The hardware trigger (2026-12-22) | [lc584/trigger.md](lc584/trigger.md) |
| 11.24 | Channel Use: two inputs at 4 GS/s, one at 8 GS/s, 8 M records (2026-12-24) | [lc584/sampling.md](lc584/sampling.md) |
| 11.25 | Sequence, and the end of a slow record (2026-12-24) | [lc584/acquisition.md](lc584/acquisition.md) |
| 11.26 | RIS (2026-12-24, firmware 1224-1509) | [lc584/acquisition.md](lc584/acquisition.md) |
| 11.27 | Triggers on pulse width and interval | [lc584/trigger.md](lc584/trigger.md) |
| 11.28 | Dropout trigger | [lc584/trigger.md](lc584/trigger.md) |
| 11.29 | Trigger times below 100 ns | [lc584/trigger.md](lc584/trigger.md) |
| 11.30 | Trigger level by channel | [lc584/trigger.md](lc584/trigger.md) |
| 11.31 | Runt trigger | [lc584/trigger.md](lc584/trigger.md) |
| 11.32 | Slew rate trigger | [lc584/trigger.md](lc584/trigger.md) |
| 11.33 | Peak detect | [lc584/readout.md](lc584/readout.md) |
| 11.34 | Histogram for the parameters | [lc584/readout.md](lc584/readout.md) |
| 11.35 | Level crossings for the times | [lc584/readout.md](lc584/readout.md) |
| 11.36 | The trigger on slow edges, and the comparator's hysteresis | [lc584/trigger.md](lc584/trigger.md) |
| 11.37 | Many sweeps a request | [lc584/readout.md](lc584/readout.md) |
| 11.38 | HBCKC at 32 MHz from an I²C clock generator (in use since 2026-12-29) | [lc584/readout.md](lc584/readout.md) |
| 11.39 | Several words an instruction, and a shorter pause (2026-12-29) | [lc584/readout.md](lc584/readout.md) |
| 11.40 | The samples by the DMA controller (2026-12-30) | [lc584/readout.md](lc584/readout.md) |
| 11.41 | 50 Ω, Grounded and the probes' coding rings (2026-12-30) | [lc584/inputs.md](lc584/inputs.md) |
| 11.42 | The inputs' zeros by the scope itself (2026-12-30) | [lc584/inputs.md](lc584/inputs.md) |
| 11.43 | ProBus: the AP020 FET probe (2026-12-30) | [lc584/inputs.md](lc584/inputs.md) |
| 11.44 | The trigger's mark by input and channel use (2026-12-30) | [lc584/trigger.md](lc584/trigger.md) |
| 11.45 | All segments of a sequence without the margins (2026-12-30) | [lc584/acquisition.md](lc584/acquisition.md) |
| 11.46 | How often the zeros are found again (2026-12-30) | [lc584/inputs.md](lc584/inputs.md) |
| 11.47 | The trigger couplings | [lc584/trigger.md](lc584/trigger.md) |
| 11.48 | Hold-off | [lc584/trigger.md](lc584/trigger.md) |
| 11.49 | Window | [lc584/trigger.md](lc584/trigger.md) |
| 11.50 | The sources EXT and line | [lc584/trigger.md](lc584/trigger.md) |
| 11.51 | The triggers with a signal generator | [lc584/generators.md](lc584/generators.md) |
| 11.52 | EXT with a signal generator | [lc584/generators.md](lc584/generators.md) |
| 11.53 | The first record after a V/div change | [lc584/inputs.md](lc584/inputs.md) |
| 11.54 | The frequency response up to 100 MHz | [lc584/generators.md](lc584/generators.md) |
| 11.55 | The frequency response up to 1.3 GHz | [lc584/generators.md](lc584/generators.md) |
| 11.56 | The edge trigger up to 1.3 GHz | [lc584/generators.md](lc584/generators.md) |
| 11.57 | Channel 4 up to 2.4 GHz, with a Racal 3271 | [lc584/generators.md](lc584/generators.md) |
| 11.58 | Filters and other things between two cables | [lc584/generators.md](lc584/generators.md) |
