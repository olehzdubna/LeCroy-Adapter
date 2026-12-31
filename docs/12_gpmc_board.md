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

## 11. Rev D bring-up (2026-12-12)

### 11.1 In the 9314 (the "9304" of docs/18)
- **Assembly faults found and fixed by the user:** three shorted address pins, and an open RN2 joint on BCK. With
  BCK missing at J1 c14, everything answered except the DACs. The MCL404 is clocked by BCK, so it never refreshed
  its sample-and-holds: writes were acknowledged and had no effect, and the zeros drifted.
- **R15 must stay off** in the 9314 (B31 = VCT). It goes back on for the LC584.
- **Works:**
  - the 4 µs time-out: unanswered cycles take about 5–6 µs each, firmware included, with the GPMC time-out off;
  - `id` (9304 class 0) and `init9304` with the saved calibration;
  - memory sizing (65,536 points per channel);
  - DAC offsets (±2 div ≈ ±50 counts);
  - the relays on all four channels, the front panel, and the DS3231 and EEPROM on the board;
  - bus throughput: 563 ns per 16-bit read, 938 ns per 8-bit read.
- **`_BWT1` delay select:** before the BCK repair, MTB411 reads with WAIT read `ff` at 1 BCK and correctly at 2 or
  3 BCK. Since the repair, memory sizing passes only at 3 BCK, matching the rev C bodge. Use 3 BCK on this
  instrument.
- **Open:**
  - With BCK at the main board, MTB411 reads are only stable around 600 ns into the cycle. Rev C was stable from
    320 ns (docs/16 §3.3a).
  - 3 BCK makes it worse than 1 BCK.
  - `acq` fails ("EA unreadable"), because `m93xx_mtb_read()` samples at 400 ns.
  - Short pulses were seen on J1 b13–b15 (BA9–BA7) during a read loop. Not yet placed against `_BAS`.

### 11.2 In the LC584 (R15 refitted)
- **R15 is required:** with B31 open, nothing in the register window answered. The MTC428 needs HBCKC.
- **Bit-serial reads answer:**

  | Device | Read |
  |---|---|
  | straps (0x3440_5000) | 00 |
  | DIP switch (0x3440_6000) | 02 |
  | overload word (0x3440_4000) | 80ff |
  | MST429A status (0x3440_1000) | 00 |
  | ADC end of conversion (0x3440_2000) | 1 |

- **PP1 = 1 (PP2 = 0) selects the register window**; PP2 alone, or neither, leaves it silent.
- **MTC428 (0x2349_0000):**
  - 8-bit on BD15..8: 16-bit reads give ff in the low byte. Odd registers read through BA0F.
  - +06 = 0x1d. Its high nibble 1 marks the later programming, for which the firmware's board detect writes 0x0A to
    +08 and reads it back instead of checking +07 = 0x96 (docs/02).
  - +08 reads back 0x0A and 0x05; +07 reads 00.
- **MCG426:** status (0x2344_0000) = 0x12.
- **PCD8584** (0x2341_0600, bus 6): the own-address register reads back 0x55 and 0x2A.
- **ID EEPROM** (bus 6, device 0x50), page 0: "9614", then "9614-3 E", with bytes 19 0a d1 07 (probably
  25-10-2001). So this is a 9614-3 acquisition board, rev E.
- **Front panel (J2):** answers version 0c, the same protocol as the 93xx panels.
- **`model_detect()`** now follows this: the 93xx probes first, then the LC584 check with PP1 = 1. The 0x0A write
  test runs only if PP1 gates the MTC428's answer, and the old value is restored. Host test `test_identify_lc584`.
- **MCG426 write/read (docs/14 §7 step 4):** control +1 (odd, BA0F) takes 30 and 08; divider +2 takes 55 and aa.
  Both were restored to 00.
- **Buffer window: PP1 = 1 and PP2 = 1.** PP = 00, 10 and 01 leave 0x2800_0000 silent.
  - All four channels (0x2800_0000 + ch × 0x80_0000) pass the firmware's 0x0000/5500/AA00/FF00 test.
  - Each channel holds its own data, at +0x10 and at +0x100000.
  - Data is in the high byte; the low byte reads 00.
  - A 16-bit read takes 955 ns with WAIT (2.1 MB/s); an 8-bit register read takes 1063 ns.
- **Buffer reads return the previous access's word:**
  - A read gives the word fetched by the previous read; after a write it gives the written word.
  - A second read of the same address is right, and a sequential block is shifted by one.
  - It is the MTC428's read latch, not adapter timing. With fixed sampling, nothing drives the bus before about
    500 ns, and at 600 ns the same shifted data comes back as with WAIT.
  - So a driver reads once more than it needs and drops the first word, or reads a random address twice.
- The original CPU board drives HBCKC with 32 MHz (measured 2026-12-26, §11.38).

### 11.3 First acquisition in the LC584 (2026-12-13)
- **Every chip in the register window is a byte port on BD15..8.**
  - A 16- or 32-bit register is 2 or 4 byte registers, most significant byte at the lower address.
  - A 16-bit write stores its upper byte only: `wh 1234` to a MAM424 SA reads back `1200`. Two byte writes store
    both: `12` to +0 and `56` to +1 read back `12 56`.
  - `_BUD`, `_BLD` and `_BDS` have no receiver on the acquisition board (docs/hw_notes.md). On the original CPU
    board the bus sizer splits a word access into byte cycles. Here the driver does it (`m93xx_write_be()`).
- **MAM424:** all 32 answer (4 channels × 4 paths × chips a and b).
  - SA and MD keep 15 bits: BE EF DE AD written to +0..+3 reads back 3e ef 5e ad.
  - The write-all address 0x2301_F300 + 0x20 × chip reaches the 16 chips of that letter. Checked by writing SA
    through it and reading every position.
- **MNX427:** byte registers; an odd address repeats the even byte. The Format test (ff 55 aa 00) passes on all
  four. Min (+8) and Max (+A) are results, as signed codes; they read 00 until a transfer has run.
- **MTB411A** (CD keeps bit 7). Its registers read with the normal WAIT cycle, unlike the MTB411 of the 9314 (§11.1).
  Status 0e idle, fa while it runs without a trigger.
- **MCG426:** status 12 idle, so the base period is 250 ps (S2EDGE = 1); 1b while it runs.
- **Overload word (0x3440_4000):** the high byte reads 80. The low byte is no status. It read ff, 60, 12, 0a, df
  and 09 in one session, and it changes with the serial frames sent before the read (§11.4). It reads ff after
  `_RESET`, which is where the firmware takes its "HSY fitted" bit 7 from.
- **Acquisition of 10,000 samples per channel at 100 MS/s**, stopped by software after 50 ms, no trigger. The
  sequence is docs/04 §6.

  | Item | Value |
  |---|---|
  | ring the MAMs record into | 160 blocks of 64 samples |
  | MTB411 PE / PO | 78 / 78 |
  | MAM EA while running | counts round the ring (0x78, then 0x99) |
  | stop block (EA) | 0x54, the same on all 16 paths |
  | readout start block / samples skipped | 0x56 / 13 |
  | MTC428 busy flag | clear at the first read after each command, and 2 ms after the count of 10,000 |
  | MTC428 BUFF add after the transfer | 0x4E20 = 2 × 10,000 |
  | buffer words changed | exactly 10,000 per channel, from word 0 |
  | MAM EA after the transfer | 0x52 = 0x56 + (13 + 10,000) / 64, modulo the ring |

- **Data:** the ADC code is in the high byte, signed (the MNX427 minimum and maximum only fit the data as
  signed numbers). The low byte reads 00.
  - Nothing sets up the front end or the digitizer trims yet, so there is no signal.
  - Each channel shows its four interleaved ADCs at four fixed levels, for example channel A: 09 e8 fd ef, repeating
    with ±1 count of noise.
- **Software:** the run above was driven write by write from a host script (`tools/lc584_proto/`). `lc584_init()`
  and `lc584_acq()` in `sw/model/lc584.c` send the same writes. Host tests `test_lc584_init` and `test_lc584_acq`
  run them against a model of the chips in `sw/host/mock9304.c`. Shell: `lc584 init`, `lc584 acq [n] [dump]`.
- **The C version on the instrument (firmware 1213-1359, the same day):**
  - `lc584 init` passes after `_RESET`. MAM status reads 08 there (type bit set), and the overload word 80ff again.
  - Records of 64, 1,000, 10,000, 40,000 and 100,000 samples. The last two need several transfer counts.
  - Each time exactly N words change per channel: markers in the 16 words after the record stay.
  - The MNX427 minimum and maximum equal those of the buffer contents on all four channels.
  - The stop block differs from run to run (77, 97, 34, 127, 62, 154 of 160). The four ADC levels come out in the
    same order every time, so the record always starts on the same ADC.
  - Moving the trigger point by 1, 2 and 3 samples (skip 12, 11, 10 instead of 13) rotates that order by 1, 2 and
    3 places. The skip count is exact to the sample.
- **Open:** the trigger. The front ends and the digitizer trims are in §11.4.

### 11.4 Front ends, digitizer trims and the calibration square wave in the LC584 (2026-12-13)
- **Result:** the internal calibration square wave shows in the records of all four channels.
  - At 4.7 MHz and 100 MS/s: 100 to 120 counts peak to peak with flat tops. The four ADCs of a channel agree
    within 1 to 3.5 counts on the top and on the base.
  - Log: `tools/lc584_proto/stageC_2026-12-13.txt`. Chip notes: docs/chips/lc584/ (front_end, precision_dac,
    ham435_digitizer, ad9850, calosc_beep).
  - The four records, the first 1.3 µs of each:

    ![The calibration square wave, 4.7 MHz, in all four records at 100 MS/s](img/lc584_cal_square_wave.png)
- **Which frame reaches which record** (HSY path word EDEEF5F6, digitizerInSel 66):

  | Front-end frame | Gain, offset DAC | Routing bit used | Record |
  |---|---|---|---|
  | 0 (0x3441_0000) | A/B (0x3441_B000) address 1, 2 | out0 | channel 1 |
  | 1 (0x3441_1000) | A/B address 5, 6 | out2 | channel 3 |
  | 2 (0x3441_2000) | C/D (0x3441_B400) address 1, 2 | out0 | channel 2 |
  | 3 (0x3441_3000) | C/D address 5, 6 | out2 | channel 4 |

  - Digitizer trim frame k (0x3440_8000 + k × 0x1000) belongs to record channel k + 1.
  - The channel 1 BNC is on frame 0 (§11.5). The other three BNCs are open.
- **Digitizer trims** (80 bits per channel: gain and offset of the four ADCs, 10 bits each):
  - With every field at 0x200 the four ADC levels of a channel come together. Channel 1 went from 9, −24, −4, −17
    to 1.1, 0.9, 1.5, 0.4.
  - Offset: −31.3 counts at 0x000, +31.6 at 0x3FF, so 0.062 counts per step. The size fits the nominal curve of
    docs/03 §1.1; the sign in the raw record is the opposite.
  - Gain: ×0.84 at 0x000, ×0.91 at 0x100, ×1.11 at 0x300, ×1.21 at 0x3FF, measured on a level of −16 counts.
  - The fields a, b, c, d move sample 3, 0, 1, 2 of every four in an `lc584 acq` record. So the ADCs sample in
    the order a, b, c, d.
  - Delays: all 16 set to 90, the nominal middle. No effect is visible at 100 MS/s.
- **Front-end word** (24 bits; bit map in front_end.md §3.1):
  - After `_RESET` the latches hold 0 and the hybrid outputs are off: the offset DAC doesn't reach the record.
  - Normal word: 0x107600 (frames 0, 2) and 0x407600 (frames 1, 3): 1 MΩ path, DC, ÷1, ×1, full bandwidth.
  - Calibration position: 0x107402 / 0x407402 (amplifier clamped, 1 MΩ path bit off). The relay order of
    front_end.md §3.2 was used both ways on all four, with no fault.
  - The 50 Ω bit (ctrl8) was never set. It stays off until an overload watch runs.
- **Front-end DACs:**
  - Offset: −0.0228 counts per step in the normal position and +0.0227 in the calibration position. The sign
    changes with the position.
  - Gain: a higher code gives more gain. The calibrator pedestal (below) was 34 counts at code 0x0000, 45 at
    0x1000, 75 at 0x1800 and 128 at 0x2000.
  - Init values: gain 0x1000, offset 0x1FFF.
- **Calibration signal:**
  - CALOSC_BEEP (0x2346_0000) bit 4 switches it on. Every record then rises by 36 to 45 counts, with no edges.
  - The source of the edges is the AD9850 DDS at 0x3441_BC00. It holds no frequency after `_RESET`.
  - After the load of the tuning word for 1 MHz the rising edges are exactly 100.000 samples apart.
  - The signal is AC-coupled with a time constant of about 0.9 µs. The tops droop at 1 MHz and are flat from
    about 5 MHz. The original firmware runs it at 31.25 MHz (ad9850.md §5); that works too.
  - It reaches the ADCs in every relay state: the 1 MΩ attenuator (÷1, ÷10, ÷100) and AC or DC coupling change
    nothing. With the 1 MΩ path bit off it is about 6 % larger. With the front-end outputs off it is gone.
  - So it enters inside the front end, after the input relays. The exact point is open.
  - The other bits of the latch (7..5, 3, 1), the MTB411 DV divider and DAC E addresses 1 and 2 don't change the
    records. Bit 0 (power shut-down) was never written.
- **DDS load** (three write frames, as the firmware does it):
  1. 1 bit of 0, strobe before and after;
  2. 8 bits of 0, strobe after;
  3. 40 bits: the tuning word with bit 0 first, then a zero control byte; strobe after and end of frame.
  - Tuning word = (2³² − 1) × f / 125 MHz, rounded down: 0x020C49BA for 1 MHz, 0x09A02752 for 4.7 MHz,
    0x3FFFFFFF for 31.25 MHz.
- **Centring:** in the calibration position the offset DACs that centre the square wave were 0x14E5, 0x10AE, 0x136F
  and 0x1604 (frames 0 to 3).

  | Record | Front-end frame | Top | Base | Peak to peak |
  |---|---|---|---|---|
  | channel 1 | 0 | 56.4 | −63.8 | 120.2 |
  | channel 2 | 2 | 45.0 | −54.9 | 99.9 |
  | channel 3 | 1 | 50.0 | −54.2 | 104.3 |
  | channel 4 | 3 | 47.0 | −62.7 | 109.6 |

  - With no signal and all trims at the init values the records sit at −5.8, 0.4, 17.7 and −12.4 counts.
- **Firmware 1213-1359 can't address 0x3441_B400, B800 and BC00:** its serial routine latched BA16..12 only. The
  prototype sends those frames bit by bit through `ad ctrl` (`ser_raw()` in `tools/lc584_proto/lc.py`). Fixed in
  `sw/bus/bus.c` (BA16..10), in firmware from 1213-1458 (§11.5).
- **Software** (`sw/model/lc584.c`; on the adapter as firmware 1213-1458, §11.5, and 1213-1523, §11.6):
  - `lc584_init()` now ends with: calibrator off, trims 0x200, delays 90, gain 0x1000, offset 0x1FFF, normal words.
  - `lc584_fe_set()` writes a front-end word with the relay order; it refuses the 50 Ω bit.
  - `lc584_dac()`, `lc584_di_trim()`, `lc584_di_delay()`.
  - `lc584_calosc()` refuses bit 0. `lc584_nco_load()`; `lc584_cal(hz)` sets bit 4 and loads the DDS, 0 = off
    (the order: §11.5).
  - Shell:

    | Command | Action |
    |---|---|
    | `lc584 cal <Hz>` or `off` | square wave on at that frequency (up to 31,250,000), or off |
    | `lc584 calosc <byte>` | the calibrator latch |
    | `lc584 fe` | print the four words and the latch |
    | `lc584 fe <0..3> normal`, `cal` or `<hex word>` | set one front end |
    | `lc584 gain <0..3> <code>`, `lc584 offset <0..3> <code>` | front-end DACs |
    | `lc584 dac <0..2> <1..8> <code>` | any DAC channel: 0 = A/B, 1 = C/D, 2 = E |
    | `lc584 trim <1..4> <gain> <offset>` | digitizer trims of one channel (or eight codes) |
    | `lc584 delay <1..4> <0..3> <byte>` | one digitizer delay |

  - Host tests: `test_lc584_init` checks the end state; `test_lc584_cal` checks the frame sequences, the DDS load
    and the refusals, against models of the DDS, the DACs and the latch in `sw/host/mock9304.c`.
- **Open:**
  - the BNCs of the four channels (found since: §11.5 to §11.8);
  - the bandwidth limit with a fast edge;
  - the trigger, other sample rates and interleaving;
  - the overload inputs: OVFEOR reads all ones.

### 11.5 Firmware 1213-1458 and a signal on the channel 1 BNC of the LC584 (2026-12-13)
- **Firmware 1213-1458** (the software of §11.4) runs on the adapter. `lc584 init` passes.
  - The serial address fix works. `lc584 offset <k> 1bff` moves one record and leaves the others:

    | Front end k | DAC | Record that moves | By (counts) |
    |---|---|---|---|
    | 2 | C/D (0x3441_B400) | channel 2 | +19.3 |
    | 3 | C/D | channel 4 | +21.5 |
    | 1 | A/B | channel 3 | +19.9 |

  - `lc584 trim 2 200 180` moves record channel 2 by −7.8 counts. `lc584 delay` returns without error.
  - `lc584 fe 0 cal` and `lc584 fe 0 normal` run the relay order; the levels come back.
  - Not sent to the instrument: a calibrator byte with bit 0, and a front-end word with the 50 Ω bit. The host
    tests cover both refusals.
- **Signal:** a square wave of about 3 V and 1 kHz from a generator on the channel 1 BNC. Gain DAC 0x1000, offset
  DAC 0x1FFF, 100 MS/s.
- **Result: the channel 1 BNC is on front-end frame 0 and record channel 1, and the normal word connects it.**
  Records 2 to 4 don't change.

  | Word, frame 0 | Setting | Low | High | Step (counts) |
  |---|---|---|---|---|
  | 0x107600 | ÷1, DC | −6 | over range (+127) | – |
  | 0x107E00 | ÷10, DC | −5.81 | 101.69 | 107.50 |
  | 0x106E00 | ÷100, DC | −5.72 | 5.08 | 10.80 |
  | 0x146E00 | ÷100, ×2 | −11.75 | 10.59 | 22.35 |
  | 0x186E00 | ÷100, ×5 | −38.85 | 17.47 | 56.32 |
  | 0x107A00 | ÷10, AC | −59.62 | 48.29 | 107.91 |

  - Attenuator ÷10 to ÷100: 9.95. Gain steps: ×2 gives 2.07, ×5 gives 5.21.
  - Sensitivity at ÷1, ×1: about 2.8 mV per count, if the source gives 3.0 V. (About 3.0 to 3.3 mV with the
    scale of §11.8.)
  - Gain DAC at ÷100: 8.23, 10.79, 18.31 and 29.67 counts at codes 0x0800, 0x1000, 0x1800 and 0x2000.
  - AC coupling centres the square wave on the idle level (mean −5.74).
  - Offset DAC 0x2833 at ÷10: low −53.62, high 53.92. That is −0.0228 counts per step, as at ÷1.
  - Calibration position: the BNC signal is gone from the record. The normal word brings it back.
  - A record of 100,000 samples reads in 0.7 s. Low time 500.73 µs; high for 49.92 % of the record.
  - The 200 MHz and 25 MHz limits show no difference: the edges of this source take several µs.
  - Details: front_end.md §3.4, precision_dac.md §6.
- **The DDS needs calibrator bit 4 before its word.** `lc584 cal` of 1213-1458 loads the word first and sets the
  bit after it. After a pause with the bit clear the records then show the DC level and no edges.

  | Test | Records |
  |---|---|
  | bit clear for 0.1 s or 0.2 s, set again, no new load | square wave (3 of 3 each) |
  | bit clear for 0.3 s | square wave in 1 of 3 |
  | bit clear for 0.5 s to 20 s | DC level only |
  | bit clear for 5 s, word loaded, bit set | DC level only |
  | bit clear for 3 s, bit set, word loaded 0.4 ms to 300 ms later | square wave (3 of 3 each) |

  - So the DDS loses its word about 0.3 s after the bit is cleared, and takes no word while it is in that state.
  - An acquisition, a front-end frame or a register read with the bit clear has no part in it.
  - What the bit switches at the DDS is open (calosc_beep.md §5).
  - Fixed in `lc584_cal()`: bit 4, 10 ms wait if it was clear, then the word. The mock's DDS takes nothing with
    the bit clear, so the host tests fail with the old order. On the adapter as firmware 1213-1523 (§11.6).
  - With 1213-1458: `lc584 calosc 10` first, then `lc584 cal <Hz>`.
- **Left on the instrument:** front end 0 at ÷10 DC (0x107E00), because 3 V is over range at ÷1; the other three
  at the normal word; calibrator off.
- **Open:** the bandwidth limit with a fast edge (the other BNCs: §11.6 to §11.8);
  calibrated gain and offset.

### 11.6 Firmware 1213-1523 and the CAL BNC on the channel 2 BNC of the LC584 (2026-12-13)
- **Firmware 1213-1523** (the `lc584_cal()` order of §11.5) runs on the adapter. `lc584 init` passes.
- **`lc584 cal` gives the square wave after a pause.** Front ends 1 and 3 in the normal position, no BNC signal:

  | Step | Record 3 | Record 4 |
  |---|---|---|
  | first `lc584 cal 4700000` after `_RESET` | −20..127 | −58..118 |
  | `lc584 cal off` | 14..21 | −17..−8 |
  | off for 3 s, then `lc584 cal 10000000` | 0..115 | −26..83 |
  | off for 10 s, then `lc584 cal 4700000` | −17..127 | −62..118 |

- **Signal:** a cable from the CAL BNC to the channel 2 BNC. The 3 V square wave stays on channel 1.
- **Result: the channel 2 BNC is on front-end frame 1.** Its samples are in the buffer at 0x2900_0000, which our
  software calls record channel 3 (§11.4). Record channel 2 shows nothing.
  - So frames 0 and 1 are the BNCs of channels 1 and 2. Frame 2 is channel 3 (§11.7) and frame 3 is
    channel 4 (§11.8).
  - The record numbers 2 and 3 of our software are swapped against the BNC numbers (channel 3: §11.7).
- **The CAL BNC square wave comes from the MTB411 divider DV (+0x2C), not from the DDS.** Calibrator latch 0x00,
  amplitude code 0x3FFF, front end 1 at ÷10 (0x407E00), records of 100,000 samples at 100 MS/s:

  | DV | Period, samples | Frequency |
  |---|---|---|
  | 0x3E | one edge in the record | 500 Hz [inferred] |
  | 0x3A | 100,000 | 1 kHz |
  | 0x38 | 50,000 | 2 kHz |
  | 0x2E | 20,000 | 5 kHz |
  | 0x2A | 10,000 | 10 kHz |
  | 0x28 | 5,000 | 20 kHz |
  | 0x1E | 2,000 | 50 kHz |
  | 0x1A | 1,000 | 100 kHz |
  | 0x18 | 500 | 200 kHz |
  | 0x0E | 200 | 500 kHz |
  | 0x0A | 100 | 1 MHz |
  | 0x08 | 50 | 2 MHz |
  | 0x00 | 12.5 | 8 MHz |

  - Every period is a whole number of samples (12.5 at DV = 0).
  - **The square wave is locked to the sample clock.** Ten records each at 8 MHz and at 2 MHz: in 15 of the 20
    the phase of the square wave falls on one point of the sample grid, within 1.5°. A free source would give
    any phase. Inside one record the phase moves by less than 0.5°.
  - Which clock DV divides is open. The 9374 manual gives BCK, the 16 MHz bus clock; here BCK comes from X1 on
    the adapter. DV = 0 would be BCK ÷ 2. But then the sample clock would be locked to BCK as well.
  - High for 50.00 % of the record. The step is 32 counts at every code (30 at 8 MHz).
  - `lc584 init` writes DV = 0, so the BNC gives 8 MHz after it. At 100 MS/s an alias of a higher frequency is
    not ruled out for this one code.
  - Bit 4 of the latch and the DDS are not needed.
- **Modes** (latch bits 7..5), with DV 0x3A and amplitude code 0x3FFF, bit 4 clear:

  | Code | Latch | Name in the firmware | At the BNC |
  |---|---|---|---|
  | 0 | 0x00 | square wave | 1 kHz square wave, low 17.7, high 49.7 counts |
  | 1 | 0x20 | 25 ns pulse | one pulse in the 1 ms record, 3 samples wide, up to the high level |
  | 2 | 0x40 | trigger out | low level (no trigger runs) |
  | 3 | 0x60 | ground level | low level |
  | 4 | 0x80 | vcc level | high level |
  | 5 | 0xA0 | test trigger | high level |
  | 6 | 0xC0 | trigger enable | high level |

  - The low level is the idle level of the record: 0 V.
- **Amplitude: DAC E address 1** (`lc584 dac 2 1 <code>`). High level above the low level, front end 1 at ÷10:

  | Code | 0x0000 to 0x2000 | 0x2400 | 0x2800 | 0x2C00 | 0x3000 | 0x3800 | 0x3FFF |
  |---|---|---|---|---|---|---|---|
  | Counts | 0 | 3.80 | 7.88 | 11.81 | 15.98 | 23.75 | 31.92 |

  - 0.0039 counts per step above 0x2000. Codes below 0x2000 give no negative level.
  - The square wave and the "vcc level" have the same high level.
  - 0x3FFF is about 0.89 V into 1 MΩ, with the sensitivity of channel 1 (27.9 mV per count at ÷10, §11.5).
    The firmware's nominal value is +1 V. The user's second scope gives 1.00 V; the scale was 12 % off (§11.8).
  - After `_RESET` and `lc584 init` the BNC stays at 0 V in every mode: nothing writes this DAC.
  - So the frames to DAC E arrive. Address 2 at 0x0000, 0x2000 and 0x3FFF changes no record.
- **With bit 4 set and the DDS not loaded** the BNC signals shrink in the records:

  | Record | Bit 4 clear: low, high | Bit 4 set: low, high |
  |---|---|---|
  | channel 1 (3 V square wave, ÷10) | −5.6, 101.3 | 38.2, 102.1 |
  | channel 3 (CAL BNC, ÷10) | 17.7, 49.7 | 55.9, 69.3 |

  - The low levels rise by about 40 counts, as every idle level does (§11.4). The high levels rise less.
  - The cause is open. A BNC signal should be measured with the calibrator off.
- **Left on the instrument:** the CAL BNC gives a 1 kHz square wave of about 0.9 V (latch 0x00, DV 0x3A, DAC E
  address 1 = 0x3FFF, address 2 = 0x2000). Front ends 0, 1 and 2 at ÷10 DC, front end 3 at the normal word.
- **Open:** the record numbers in the software (channels 3 and 4: §11.7, §11.8); the clock that DV
  divides; a CAL BNC command in the firmware; the trigger modes of the BNC; the bandwidth limit, now with the
  25 ns pulse.

### 11.7 The CAL BNC on the channel 3 BNC, and the ripple on its signal (2026-12-13)

- **Signal:** the same cable, moved from the channel 2 BNC to the channel 3 BNC. CAL BNC as §11.6 left it: 1 kHz
  square wave, amplitude code 0x3FFF. 100000-sample records at 100 MS/s.
- **Result: the channel 3 BNC is on front-end frame 2. Its samples are in record channel 2.**
  - Record channel 2, front end 2 at ÷10: low 0.45, high 31.13, step 30.68 counts, high for 50.00 %.
  - Record channel 3 (the channel 2 BNC, now open): 16.8 to 18.4, no signal.
  - So frames 0, 1 and 2 are the BNCs of channels 1, 2 and 3, and the record numbers 2 and 3 of our software
    are swapped against the BNC numbers. Frame 3 is channel 4 (§11.8).
- **The level:** 30.68 counts on frame 2, 31.92 on frame 1 (§11.6), with both gain DACs at 0x1000.
  - With 27.9 mV per count (§11.5) that is 0.86 V and 0.89 V. This scale assumes that the source on channel 1
    gives 3.0 V. With 3.3 V the two values are 0.94 V and 0.98 V.
  - The user's second scope gives 1.00 V for this level. §11.8 has the scale that follows from it.
  - Nothing calibrates the gains or the amplitude DAC yet.
- **The edge:** the level is 0.88 counts above its final value 40 to 200 ns after the rising edge, 0.38 counts
  from 0.2 to 1 µs, and within 0.1 count after that.
- **A raw record looks rough, with or without a signal:**

  | Record | rms, level of each ADC taken out | Raw rms | Raw peak to peak | Levels of the four ADCs |
  |---|---|---|---|---|
  | channel 2, high level, ÷10 | 0.96 | 1.22 | 10 | 31.85, 31.29, 31.38, 29.87 |
  | channel 2, low level, ÷10 | 0.96 | 1.30 | 9 | 1.67, 0.35, 0.31, −0.77 |
  | channel 3, no signal, ÷10 | 0.85 | | 7 | |
  | channel 4, no signal, ÷1 | 0.88 | | 9 | |

  - The noise is about 1 count rms in every record. The four ADCs of a channel differ by 2 to 2.4 counts: the
    digitizer trims are at mid-scale (§11.4).
  - At ÷10 one count is about 28 mV. So a 0.9 V step shows a band about 170 mV wide (6 counts hold 99 % of the
    samples). This is the digitizer, not the signal.
- **Ripple on the CAL line: about 2.3 mV peak to peak at 32.06 kHz.** Front end 2 at ÷1 AC (0x107200, about
  2.8 mV per count), steady levels of the BNC (codes 3 and 4 of §11.6), spectra of 6 to 12 records averaged:

  | Line | 32 kHz | 64 kHz | 96 kHz | 128 kHz | 160 kHz | 192 kHz | 12.0 MHz | 40.0 MHz |
  |---|---|---|---|---|---|---|---|---|
  | Counts peak to peak | 0.44 | 0.27 | 0.17 | 0.11 | 0.07 | 0.05 | 0.19 | 0.10 |

  - One period of 32 kHz, averaged over a record: 0.81 counts peak to peak. The same figure for an open channel
    is 0.20 (noise).
  - **The same at every level:** high level with codes 0x3FFF, 0x3000 and 0x2000, and ground level. So it does
    not come from the amplitude DAC or its reference.
  - The same with DV = 0x3A, 0x2A and 0x00, and with DC coupling.
  - **Only in the channel with the cable:** the open channels 2 and 4 at ÷1 AC, in the same records, have 0.02
    counts at 32 kHz.
  - **The frequency is 32 000 Hz + 52 to 65 Hz** in four runs (from the phase step inside the records, the same
    from the fourth harmonic). 100 MHz ÷ 3125 would give 0 ± 5 Hz. So the line is not derived from the sample
    clock.
  - Nothing at the mains rate: the means of 12 records spread by 0.06 to 0.09 counts (below 0.3 mV).
  - **Shape** (12 harmonics fitted to one record): a pulse once per 31.2 µs. It rises in 2 to 5 µs (10 to
    90 %), falls back in about 10 µs and stays flat for the rest of the period. About 2 mV peak to peak.
  - **Another scope on the CAL signal shows more** (the user's reading): about 40 mV, period about 33 µs,
    triangular, with a rising front of 3 to 5 µs. So it is the same waveform, 20 times larger than at the
    channel 3 input. Most of it is then not between the centre pin and the shell of the BNC, but between the
    grounds of the two instruments or picked up by the probe [inferred]. Test: the probe tip on its own ground
    clip at the BNC shell.
  - The user checked it: the 40 mV was grounding noise of that measurement.
  - **Source: the colour CRT of the LC584** (the user, later the same day). With the CRT disabled the second
    scope shows no ripple at all on the CAL signal. So the 32 kHz is noise of the line deflection and the
    high-voltage circuit of the display, not of a supply regulator.
  - The 2 mV in our record follows the cable (§11.8).
  - **Our record with the CRT disabled: the line is gone** [measured]. Cable on the channel 2 BNC, front end 1
    at ÷1 AC, ground level (8 records) and high level (6 records) of the BNC:
    - 0.01 to 0.02 counts peak to peak at 32, 64, 96 and 128 kHz, the same as in the open channels. That is
      below 0.06 mV. Before: 0.44, 0.27, 0.17, 0.11 on the channel 3 BNC, 0.18, 0.19, 0.17, 0.16 on channel 4.
    - One period of 32 kHz, averaged: 0.19 counts, as in the open channels (0.20 and 0.22). Before: 0.81.
    - The lines at 12.0 and 40.0 MHz are still in the cable channel: 0.08 and 0.05 counts (0.19 and 0.10 before,
      on the channel 3 BNC). So they do not come from the CRT [inferred].
    - The channel 2 BNC was not measured with the CRT on. The comparison is with the two other inputs.
- **Left on the instrument:** as §11.6, with the cable on the channel 3 BNC.
- **Open:** the BNC of channel 4 (found in §11.8); the digitizer trims of each ADC, which would
  take the four-ADC pattern out; a finer range for the CAL signal (÷10 with ×5 and an offset).

### 11.8 The CAL BNC on the channel 4 BNC, and the volt scale from its 1.00 V (2026-12-13)

- **From the user's second scope:** the CAL signal is 1.00 V. The 40 mV ripple of §11.7 was grounding noise of
  that measurement; its source is the CRT (§11.7).
  - A later reading on a 12-bit scope: 0.998 to 1.002 V (the user). So the level at code 0x3FFF is 1.000 V
    within 0.2 %.
- **Signal:** the same cable, moved to the channel 4 BNC. CAL BNC unchanged: 1 kHz square wave, code 0x3FFF.
- **Result: the channel 4 BNC is on front-end frame 3. Its samples are in record channel 4.** Front end 3 at ÷10
  (0x407E00): low −12.44, high 21.21, step 33.65 counts (33.64 to 33.65 in three records), high for 50.00 %.
  At ÷1 the record goes over range (−20 to 127).
- **All four BNCs are found:**

  | BNC | Front-end frame | Record channel of our software | Buffer | Seen in |
  |---|---|---|---|---|
  | 1 | 0 | 1 | 0x2800_0000 | §11.5 |
  | 2 | 1 | 3 | 0x2900_0000 | §11.6 |
  | 3 | 2 | 2 | 0x2880_0000 | §11.7 |
  | 4 | 3 | 4 | 0x2980_0000 | here |

- **Volt scale at ÷10, ×1, gain DAC 0x1000**, from the 1.00 V of the CAL signal:

  | BNC | Counts for 1.00 V | mV per count |
  |---|---|---|
  | 2 | 31.92 | 31.3 |
  | 3 | 30.68 | 32.6 |
  | 4 | 33.65 | 29.7 |

  - The three channels differ by up to 10 %: nothing calibrates the gains yet.
  - This replaces the 27.9 mV per count of §11.5, which assumed 3.0 V for the source on channel 1. That source
    gives 107.4 counts, so it is 3.2 to 3.5 V with the scales above. Channel 1 has no scale of its own yet.
  - At ÷1 one count is then about 3.0 to 3.3 mV [inferred from the ÷10 step]. The millivolt figures of §11.7
    used 2.8 and are 6 to 16 % low.
  - Amplitude DAC (DAC E address 1): 0 V at 0x2000, 1.00 V at 0x3FFF, so 0.122 mV per step. That is the
    nominal value of the firmware.
- **The 32 kHz line follows the cable.** Ground level on the BNC, front ends 2 and 3 at ÷1 AC, 8 records:

  | Record | 32 kHz | 64 kHz | 96 kHz | 128 kHz |
  |---|---|---|---|---|
  | channel 4 (has the cable now) | 0.18 | 0.19 | 0.17 | 0.16 |
  | channel 2 (had it in §11.7, open now) | 0.01 | 0.02 | 0.01 | 0.01 |

  - Counts peak to peak; each line is about 0.5 mV. Smaller at 32 kHz than in §11.7 (0.44), with flatter
    harmonics. It fits a ground noise that depends on what is connected.
- **Left on the instrument:** the CAL BNC gives the 1 kHz square wave of 1.00 V (latch 0x00, DV 0x3A, DAC E
  address 1 = 0x3FFF). All four front ends at ÷10 DC. The cable is on the channel 4 BNC.
- **Open:** the record numbers in the software (2 and 3 are crossed against the BNCs: §11.9); the scale of channel 1
  (the CAL cable on its BNC would give it); gain calibration with the CAL signal; the digitizer trims of each
  ADC; a CAL BNC command in the firmware.

### 11.9 Two channels and one channel: the routing of the switchyard (2026-12-13)

- **The user's explanation of the crossed records:** in the two-channel mode the memory of two adjacent buffers is
  combined for one input, and the channel 1 and 2 BNCs are the inputs that keep the first buffer of each pair.
- **Test:** the square wave on the channel 1 BNC, the CAL BNC at 10 kHz on the channel 4 BNC. Path word, select
  value and front-end outputs from the firmware tables. Table and model: docs/chips/lc584/hsy425_inputsel.md §2.5.
- **Result: an input fills two adjacent buffers with a two-channel path word, and all four with a one-channel
  word.**

  | Path word | Select | Record 1 | Record 2 | Record 3 | Record 4 |
  |---|---|---|---|---|---|
  | 0xEDEEF5F6 (four channels) | 0x66 | BNC 1 | BNC 3 | BNC 2 | BNC 4 |
  | 0xE5FFFFE6 (channels 1 and 4) | 0x5A | BNC 1 | BNC 1 | BNC 4 | BNC 4 |
  | 0xFFFFE6E6 (channel 1 alone) | 0xAA | BNC 1 | BNC 1 | BNC 1 | BNC 1 |
  | 0xE5E5FFFF (channel 4 alone) | 0x55 | BNC 4 | BNC 4 | BNC 4 | BNC 4 |

  - The path word does it. The select value alone, or both outputs of a front end, change nothing.
  - The records of one input have their edges on the same sample ±1: no interleave clock was set.
- **The four digitizers have the same gain within 0.6 %** on the same input. So the 10 % between the volt scales
  of §11.8 comes from the front ends.
- **So records 2 and 3 are not misnumbered.** The buffer order is that of the hardware. Which BNC a buffer holds
  depends on the channel mode; 1, 3, 2, 4 is the four-channel case.
- **Left on the instrument:** as §11.8 (four channels, CAL BNC back at 1 kHz).
- **Open:** the two-channel modes with a signal on the BNC of channel 2 or 3; the interleave clock (MCG ENPP)
  for 200 MS/s and more on a pair (both in §11.10); a channel-mode setting in the firmware.

### 11.10 The interleave clock: one input on two and on four digitizers (2026-12-13)

- **Set-up:** the square wave stays on the channel 1 BNC. The user moved the CAL BNC cable to the channel 2 BNC.
  All front ends ÷10 DC, calibrator latch 00, firmware 1213-1523 (no new build).
  - MCG CS is written from the host: 0x04, 0x14, 0x24 for ENPP 0, 1, 2. It reads back. `lc584 acq` does not
    write CS, so the value stays in force.
  - `lc584 acq` sets the divider code 0x72 (N = 40). For 0x30 (N = 20) and 0xEF (N = 10) the host ran the same
    register sequence itself. At N = 40 both ways give the same records.
  - The time between records comes from the phase of the 8 MHz line of the CAL BNC (DV = 0), three records for
    each case, and from the edges of its 10 kHz square wave.
- **Two more routings of the switchyard are measured** (model: docs/chips/lc584/hsy425_inputsel.md §2.5):
  - A+B (path word 0xFFFFE5E6, select 0xAA, front-end outputs 1, 2, 0, 0): the channel 1 BNC is in records 1
    and 2, the channel 2 BNC in records 3 and 4, as the model gave;
  - B alone (0xFFFFE5E5, 0xAA, outputs 0, 3, 0, 0): the channel 2 BNC is in all four records. Its 1.00 V step
    is 31.7, 31.5, 31.8, 31.3 counts there.
- **Result: ENPP hands the MCG clock round the digitizers.** The clock period is T0·N, with T0 = 250 ps. With
  ENPP 0 every digitizer samples on every clock, with ENPP 1 on every second clock, with ENPP 2 on every fourth.
  The digitizers take turns, so an input that is on two or on four of them is still sampled once per clock.

  | ENPP | N | Rate of a record | Record 2 | Record 3 | Record 4 | Rate of the input |
  |---|---|---|---|---|---|---|
  | 0 | 40 | 100 MS/s | −0.06 ns | +0.04 ns | −0.05 ns | 100 MS/s |
  | 0 | 10 | 400 MS/s | −0.05 ns | +0.03 ns | −0.04 ns | 400 MS/s |
  | 1 | 40 | 50 MS/s | −10.13 ns | +0.06 ns | −10.09 ns | 100 MS/s |
  | 1 | 20 | 100 MS/s | −5.02 ns | +0.01 ns | −5.01 ns | 200 MS/s |
  | 2 | 40 | 25 MS/s | −20.06 ns | +9.89 ns | −10.09 ns | 100 MS/s |
  | 2 | 20 | 50 MS/s | −9.93 ns | +5.05 ns | −5.02 ns | 200 MS/s |
  | 2 | 10 | 100 MS/s | −5.04 ns | +2.21 ns | −2.78 ns | 400 MS/s |

  - The record columns give when a record takes the sample of one index, against record 1. Minus is earlier.
    B alone, mean of three records (two in the second row).
  - **ENPP 1:** records 1 and 3 sample together. Records 2 and 4 sample together too, one clock before them. So
    each pair of a two-channel mode (1+2, 3+4) has one digitizer of each phase.
  - **ENPP 2:** four phases, one clock apart. At one index the order is record 2, 4, 1, 3. Round the cycle this
    is 1, 3, 2, 4: the order of the BNCs in the four-channel mode.
  - The 10 kHz edges give the same order: the sample on the edge has gone further in the later record.
  - The steps are right within 0.5 ns, and single records scatter by up to 0.4 ns. The method may do that:
    harmonics of the square wave fold onto the 8 MHz line, and only records of the same phase share the error
    [open].
  - **On the pair of the channel 1 BNC** (A+B, ENPP 1, N = 40) record 2 is 10.1 ± 0.7 ns before record 1. This
    is a fit over 11 edges; the edge of that source is slow (1.8 µs).
- **ENPP does not raise the rate of an input. The rate is that of the MCG clock in every mode.** It gives the
  input two or four buffers, so two or four times the record length at the same rate. One digitizer took
  400 MS/s alone here. The interleave gives a higher rate only above the 2 GS/s of one digitizer.
  - This fits the firmware, which takes ENPP from the channel mode at every rate (docs/04 §3.1) [read].
- **The acquisition runs unchanged with ENPP 1 and 2:** MCG status 0x1B while running, MTB status 0xFA, all 16
  memory paths stop on the same block, and the transfer gives the full records.
  - The block counts and the latency value 22 were those of ENPP 0. The firmware has other latency values for
    the interleaved modes (docs/04 §2.1). The trigger position was not checked here [open].
- **By-products for the CAL BNC** (docs/chips/lc584/mtb411.md §3.5):
  - its frequency follows neither the divider nor ENPP: the 10 kHz half period is 2500, 5000 and 10000 samples
    at 50, 100 and 200 MS/s. The counts are exact, so it stays locked to the sample clock;
  - DV = 0 is 8.000 MHz: 25.0000 samples per period at 200 MS/s and 50.0000 at 400 MS/s. It is no alias.
- **Left on the instrument:** four channels (0xEDEEF5F6, 0x66), CS 0x04, divider code 0x72, CAL BNC at 1 kHz.
  The square wave is in record 1, the CAL BNC (on the channel 2 BNC) in record 3.
- **Open:** B+C; one record from the buffers of an input, with settings for channel mode, rate and ENPP in the
  firmware (a new build); the firmware's latency values and the trigger position with ENPP 1 and 2; rates above
  400 MS/s, where the delay trims of the ADCs will count (done: §11.11); the 8 GS/s case
  (docs/chips/lc584/mcg426.md §6).

### 11.11 2 GS/s on four channels (2026-12-13)

- **Set-up:** four channels (path word 0xEDEEF5F6, select 0x66), MCG CS 0x04 (ENPP 0), all front ends ÷10 DC.
  Digitizer trims 0x200 and delays 90, as `lc584 init` leaves them. Firmware 1213-1523 (no new build).
  - The square wave stays on the channel 1 BNC (record 1), the CAL BNC on the channel 2 BNC (record 3). The
    channel 3 and 4 BNCs are open.
  - The host ran the register sequence of `lc584 acq` and changed one value in it: the divider code in MCG FD.
    The block counts, the latency value 22 and the stop by hand after 50 ms stayed. MTB FD was not written; the
    firmware uses it for the slow rates only (docs/chips/lc584/mcg426.md §3.4).
  - Records of 20,000 samples, and of 40,000 at 2 GS/s.
- **Result: every divider down to N = 2 works. Each of the four digitizers then runs at 2 GS/s**, the rate the
  front panel names for four channels.

  | N | FD code | Rate of a digitizer | Samples per 8 MHz period | Amplitude of the line, counts |
  |---|---|---|---|---|
  | 40 | 0x72 | 100 MS/s | 12.5000 | 19.79, 19.84 |
  | 10 | 0xEF | 400 MS/s | 50.0000 | 19.72, 19.74 |
  | 8 | 0x6C | 500 MS/s | 62.4999, 62.5002 | 19.76 |
  | 5 | 0x6D | 800 MS/s | 100.0003, 99.9999 | 19.73, 19.72 |
  | 4 | 0x6A | 1 GS/s | 125.0004, 125.0000 | 19.77 |
  | 2 | 0x28 | 2 GS/s | 249.9997 to 250.0014 (four records) | 19.69 to 19.72 |

  - The line is the CAL BNC at DV = 0 in record 3: 8.000 MHz, locked to the sample clock (§11.10). Its period
    comes from the drift of its phase along the record. All 13 records are within 6 ppm of 500 / N samples.
  - While running, MCG ST and CS read 0x1B and 0x04 and the MTB status 0xFA at every rate. All 16 memory paths
    stop on the same block. The transfer through MTC428 and MNX427 gives the full records. 23 acquisitions with
    the host sequence, 13 of them at 2 GS/s, without a fault.
  - **The gain does not change with the rate:** the amplitude of the line stays within 0.8 %.
  - **Nor does the noise:** 0.85 to 0.98 counts rms in the records without a line, at every rate, once the
    levels of the four ADCs are taken out.
- **The four ADCs of a digitizer get an alternating offset at 2 GS/s.** Level of sample 0, 1, 2, 3 of every
  four against the mean of the record, counts:

  | Record | 100 MS/s | 2 GS/s | 2 GS/s less 100 MS/s |
  |---|---|---|---|
  | 1 | +0.04 +0.02 +0.48 −0.53 | +1.37 −1.46 +1.89 −1.80 | +1.33 −1.48 +1.41 −1.27 |
  | 2 | +1.27 −0.05 −0.05 −1.17 | −0.01 +1.08 −1.30 +0.23 | −1.28 +1.13 −1.25 +1.40 |
  | 3 | −0.91 −0.19 +0.39 +0.71 | +0.54 −1.73 +1.83 −0.65 | +1.45 −1.54 +1.44 −1.36 |
  | 4 | −0.90 −0.67 +1.77 −0.20 | −2.16 +0.41 +0.59 +1.16 | −1.26 +1.08 −1.18 +1.36 |

  - Up to 1 GS/s the levels stay as at 100 MS/s within 0.3 counts. In record 1 the alternating part is 0.07,
    0.13, 0.18 and 0.22 counts at 400, 500 and 800 MS/s and 1 GS/s. At 2 GS/s it is 1.1 to 1.5 counts in every
    record.
  - Its sign is one way in records 1 and 3 and the other way in records 2 and 4. These are the two pairs of
    the interleave clock (§11.10). The cause is [open].
  - It is the same with the front ends in the calibration position (fit below), so it comes from the
    digitizers.
  - So the offset fields of the trims (docs/chips/lc584/ham435_digitizer.md §2) need their own values at
    2 GS/s. The step of 0.062 counts is fine enough.
- **The internal calibration square wave at 2 GS/s.** Front ends in the calibration position (offset DACs
  0x14E5, 0x10AE, 0x136F, 0x1604, gain 0x1000), then `lc584 cal`.
  - **Frequencies with a whole odd number of samples per period** put every point of the waveform on all
    four ADCs in turn:

    | Command | Tuning word | Samples per period at 2 GS/s |
    |---|---|---|
    | `lc584 cal 4705882` | 0x09A33CCA | 425 |
    | `lc584 cal 30769231` | 0x3F03F046 | 65 (32.5 at 1 GS/s) |
    | `lc584 cal 31250000` | 0x3FFFFFFF | 64: every point is on one ADC only |

    The records give 424.9997, 65.0000 and 64.0000 samples, so the DDS clock is locked to the sample clock.
  - **Step:** 119 to 120, 99.3 to 99.7, 103.7 to 104.3 and 109.3 to 109.7 counts in records 1 to 4. The
    amplitude of the 4.7 MHz line is the same as at 100 MS/s within 0.3 %.
  - **Edges:** the rising edge takes 0.55 to 0.93 ns (10 to 90 %), one to two samples. The falling edge takes
    1.5 to 2.0 ns.
  - **Each ADC against the mean waveform of its digitizer** (fit of offset, gain and delay; three records at
    30.8 MHz):

    | Record | Offset of sample 0, 1, 2, 3, counts | Later by, ps |
    |---|---|---|
    | 1 | +1.53 −1.52 +2.06 −2.07 | +11 −15 +10 −6 |
    | 2 | +0.14 +0.95 −1.33 +0.25 | +21 −22 +27 −26 |
    | 3 | +0.93 −1.80 +1.73 −0.86 | +29 −24 +19 −25 |
    | 4 | −2.16 +0.42 +0.54 +1.20 | +38 −29 +23 −31 |

    - The offsets agree with the table above within 0.4 counts. The gains agree within ±1.4 %.
    - **Samples 0 and 2 are late and samples 1 and 3 early, by 10 to 40 ps**, in all four records. By the field
      order of the trims these are ADCs b, d and c, a (the order was measured at 100 MS/s). The three records
      agree within 10 ps, and the records at 4.7 MHz give the same within 10 ps.
    - The fit is of first order (the slope of the mean waveform), and the edge is one to two samples long. So
      the times are rough. At 1 GS/s the same fit gives ±20 to ±65 ps from one record [open].
    - The delay DACs reach −150 to +300 ps, so they can take this out. They were not moved here.
- **The internal square wave reaches the four records at different times.** Edge at half level against
  record 1, at 30.8 MHz and 2 GS/s:

  | Edge | Record 2 (frame 2) | Record 3 (frame 1) | Record 4 (frame 3) |
  |---|---|---|---|
  | Rising | −0.78 ns | −0.44 ns | −1.25 ns |
  | Falling | −0.73 ns | −0.47 ns | −1.11 ns |

  - Minus is earlier. At 4.7 and 31.25 MHz and at 1 GS/s the values are the same within 0.15 ns.
  - In the order of the front ends: frame 3 first, then frames 2, 1 and 0, about 0.4 ns apart.
  - The four digitizers sample together within 0.1 ns (§11.10, ENPP 0). So the difference is on the way of the
    signal, probably the run of the calibration line along the front ends [inferred].
  - It does not disturb the trim of the four ADCs of one digitizer. For the time between channels the signal
    needs these values as a correction.
- **The CAL BNC has a slow edge.** At 2 GS/s its 8 MHz square wave rises in about 7.8 ns and falls in about
  6.0 ns (10 to 90 %, with the cable and the ÷10 front end). For a fast edge the internal square wave is the
  one to use.
- **Left on the instrument:** as before the test. Four channels, CS 0x04, divider code 0x72, front ends ÷10 DC
  (offset DACs 0x1FFF, gain 0x1000), calibrator off, CAL BNC at 1 kHz and 1.00 V.
- **Open:** offset, gain and delay trims of the 16 ADCs for each rate (the frames of the delay DACs are still
  not confirmed); the cause of the alternating offset; the latency value and the trigger position at each rate;
  N = 16; N = 1 with ENPP 1 or 2 (4 GS/s, and the 8 GS/s case); a rate setting in the firmware (a new build).

### 11.12 8 GS/s on one channel (2026-12-13)

- **Set-up:** one input in all four records: path word 0xFFFFE6E6, select 0xAA, front end A with both outputs
  (§11.9). Firmware 1213-1523 (no new build); the host ran the register sequence of `lc584 acq`.
  - **Rate:** MCG FD code 0x01 (N = 1, a 4 GHz clock) with ENPP 1 or 2 in MCG CS (0x14, 0x24).
  - **Order of the writes:** ENPP first, then FD (0xEE, 0x01). On the way back FD (0xEE, 0x72) first, then
    ENPP 0. So N = 1 never runs with ENPP 0, where one digitizer would get 4 GS/s. The firmware refuses that
    setting ("Sample period too fast for the ADCs", docs/04 §3.1). It was not tried.
  - The block counts, the latency value 22 and the stop by hand stayed as at 100 MS/s. Records of 40,000
    samples per buffer.
  - **Signal for the timing:** the internal square wave of the DDS, front end A in the calibration position
    (0x507402, offset DAC 0x14E5). `lc584 cal 30651341` gives the word 0x3EC62159: a period of 32,625.00 ps,
    261 points of 125 ps. With this odd number every point of the waveform falls on all 16 ADCs in turn.
  - **Method:** the phase of the 30.65 MHz line, taken for each ADC alone (every fourth sample of a record,
    Hann window), gives the sampling time of that ADC. Three records agree within 3 to 6 ps.
- **Result: N = 1 works.** The MCG runs (ST 0x1B, CS reads 0x14 or 0x24; MTB ST 0xFA), and the stop and the
  transfer are as at the lower rates. More than 110 acquisitions at N = 1 ran without a fault.
  - With ENPP 1 each digitizer samples at 2 GS/s, with ENPP 2 at 1 GS/s.
  - The DDS line is within 0.2 ppm of its tuning word at every setting.
- **Sampling time of records 2, 3 and 4 against record 1** (one buffer index, all delay DACs at 90; minus is
  earlier):

  | N | ENPP | Clock period | Record 2 | Record 3 | Record 4 |
  |---|---|---|---|---|---|
  | 2 | 0 | 500 ps | −31 ps | +46 ps | −21 ps |
  | 2 | 1 | 500 ps | −511 ps | +47 ps | −482 ps |
  | 2 | 2 | 500 ps | −1018 ps | +469 ps | −514 ps |
  | 1 | 1 | 250 ps | −268 ps | +39 ps | −252 ps |
  | 1 | 2 | 250 ps | −513 ps | +227 ps | −256 ps |

  - These are the steps of §11.10 in clock periods: −1, 0, −1 for ENPP 1 and −2, +1, −1 for ENPP 2. On top the
    digitizers differ by 20 to 50 ps (the line N = 2, ENPP 0).
  - **So at N = 1 with ENPP 1 the clock gives two sampling phases only, 250 ps apart:** records 1 and 3
    together, records 2 and 4 one clock before. That is 4 GS/s for the input. The 125 ps for 8 GS/s have to
    come from the delay DACs of the digitizers.
  - Inside a record the four ADCs alternate by ±8 to ±30 ps round their mean (N = 1, ENPP 1).
  - At N = 2 with ENPP 2 the ADCs of a record lie −97 to +76 ps from their mean, in another pattern. Measured
    once [open].
  - For two inputs at 4 GS/s (ENPP 1, records 1 + 2 and 3 + 4) the table gives: record 2 is 268 ps before
    record 1 and record 4 is 291 ps before record 3. That is 18 and 41 ps from the 250 ps wanted. A
    two-channel word was not tried at N = 1.
- **The delay DACs** (`lc584 delay <channel> <ADC> <code>`, 8 bits, all at 90 after `lc584 init`). Each of the
  16 was moved from 90 to 160 alone, at N = 1 with ENPP 1:
  - Channel N of the command is record N (digitizer N), as for the trim frames. ADC 0, 1, 2, 3 of the command
    is sample 3, 0, 1, 2 of every four in the record. These are the ADCs a, b, c, d of the gain and offset
    trims (§11.4).
  - **One DAC moves one ADC**, by +158 to +169 ps. All other ADCs stay within 6.4 ps, the noise of the
    measurement. A larger code samples later. Back at 90 the times return within 6 ps.
  - **Curve**, mean of the 16 DACs against code 90:

    | Code | 0 | 30 | 60 | 90 | 114 | 137 | 160 | 190 | 222 | 255 |
    |---|---|---|---|---|---|---|---|---|---|---|
    | Measured, ps | −112 | −101 | −66 | 0 | +56 | +111 | +164 | +222 | +274 | +305 |
    | Lowest to highest of the 16, ps | 14 | 14 | 8 | – | 8 | 12 | 11 | 9 | 8 | 13 |
    | Nominal curve of the firmware, ps | −150 | −100 | −50 | 0 | +41 | +83.5 | +125 | +180 | +240 | +300 |

    - The slope is 2.2 to 2.4 ps per code from 60 to 160 and 1.6 to 1.9 up to 222. It falls to 0.35 at the low
      end and to 0.95 at the high end. The whole range is 417 ps.
    - Against the nominal curve (docs/03 §1.1) the middle is a third steeper and the low end is shorter.
- **8 GS/s: N = 1, ENPP 1, and digitizers 3 and 4 set 125 ps late.** The targets for records 1 to 4 at one
  index are 0, −250, +125, −125 ps. The order of the samples is then record 2, 4, 1, 3, as for ENPP 2
  (§11.10), now 125 ps apart.
  - **All delays at 90:** the 16 ADCs are 55 ps rms from these targets, 97 ps at most. The records are +58,
    +39, −28, −69 ps off (mean taken out), the ADCs inside a record ±6 to ±29 ps.
  - **Codes from the curves of the single DACs:** 2.9 ps rms, 6.2 ps at most. Five more passes (measure, then
    correct each DAC by its error) stay at 0.8 to 1.7 ps rms and 1.8 to 4.1 ps at most. That is the noise of
    the measurement.
  - **The set of the last pass** (1.3 ps rms, 2.9 ps at most; records at −250.3, +124.4, −125.4 ps), codes in
    decimal (the command takes hex):

    | `lc584 delay` channel | ADC 0 | ADC 1 | ADC 2 | ADC 3 |
    |---|---|---|---|---|
    | 1 | 62 | 49 | 61 | 45 |
    | 2 | 77 | 56 | 74 | 49 |
    | 3 | 104 | 85 | 103 | 87 |
    | 4 | 126 | 101 | 122 | 102 |

    - Only the differences count. The codes 45 to 62 lie where the curve gets flat; all 16 could go up by
      about 30 [not tried].
  - **The same codes with another input** (calibration position; B alone 0xFFFFE5E5 + 0xAA, D alone
    0xE5E5FFFF + 0x55): B 2.0 ps rms and 4.2 ps at most; D 5.8 ps rms and 10.4 ps at most (records −2, +2,
    −6, +6 ps); A again 1.3 ps rms. So one set serves every input within about 10 ps.
- **4 GS/s on one input: N = 1, ENPP 2.** This is the regular fastest setting of the firmware's one-channel
  mode; 8 GS/s is its special case (docs/04 §3.1). The clock gives the four phases: targets 0, −500, +250,
  −250 ps.
  - All delays at 90: 26 ps rms, 41 ps at most. The records are within 12 ps; the ADCs inside a record
    alternate by ±13 to ±36 ps.
  - Calibrated the same way: 1.3 to 1.7 ps rms, 2.7 to 3.8 ps at most (records at −499.5, +250.0, −249.4 ps):

    | `lc584 delay` channel | ADC 0 | ADC 1 | ADC 2 | ADC 3 |
    |---|---|---|---|---|
    | 1 | 93 | 75 | 92 | 74 |
    | 2 | 103 | 78 | 104 | 75 |
    | 3 | 103 | 81 | 105 | 85 |
    | 4 | 93 | 80 | 91 | 81 |

  - The two sets differ, so each interleave mode needs its own. The firmware keeps one set of curves per mode
    ("no", "2c", "4c", docs/03 §1.1).
- **The merged record** (four buffers of 40,000 in the order 2, 4, 1, 3; 158,688 samples = 608 periods of the
  square wave):
  - Internal square wave at 8 GS/s: step 117 counts, rising edge 0.64 ns (10 to 90 %), falling edge 1.41 ns.
    At 2 GS/s the rising edge read 0.55 to 0.93 ns, by where the samples fell (§11.11).
  - Edge time of each ADC against the mean (fit on the edges): −95 to +70 ps with the delays at 90, −10 to
    +13 ps with the codes. The ADC of sample 3 in record 1 stays 12 ps late in every record taken. Probably
    its response differs a little, which the line phase does not see [inferred].
  - Single shots of the merged record. Top: one rising edge of the internal square wave, with the delays at 90
    and with the codes above. Bottom: the CAL BNC's 25 ns pulse through the channel 2 BNC (÷10, ×2), with the
    codes:

    ![8 GS/s, one input: edges before and after the delay calibration; the CAL BNC pulse](img/lc584_8gs_one_channel.png)
  - **Images.** A mismatch between the 16 ADCs puts copies of every harmonic of the signal at multiples of a
    sixteenth of the sample rate from it. Sum of the 15 images of a harmonic against that harmonic:

    | Harmonic of 30.65 MHz | 1 | 3 | 5 | 7 | 9 |
    |---|---|---|---|---|---|
    | 8 GS/s, delays 90 | −38.4 dB | −29.3 dB | −25.5 dB | −22.5 dB | −20.3 dB |
    | 8 GS/s, codes | −45.1 dB | −42.3 dB | −40.2 dB | −39.1 to −40.0 dB | −36.8 to −39.7 dB |
    | 4 GS/s, delays 90 | −41.9 dB | −35.8 dB | −32.1 dB | −29.4 dB | −27.3 dB |
    | 4 GS/s, codes | −44.0 dB | −41.8 dB | −40.9 dB | −40.5 dB | −39 dB |

    - With the delays at 90 the images grow with the frequency, as a timing error makes them. With the codes
      they are flat near −40 dB. What is left is mostly the gain of the 16 ADCs, which differs by −1.3 to
      +1.0 %. Their offsets (−2.6 to +3.2 counts) add fixed lines. The gain and offset trims were all at 0x200.
  - Noise on the flat parts, with the offsets and gains taken out: 0.95 to 1.0 counts rms, as at the lower
    rates.
  - On the edges the samples scatter by 6.4 to 7.5 counts rms round the mean waveform. One record of one
    digitizer shows the same, and neighbouring samples move together (correlation +0.93). So it is jitter of
    the DDS square wave against the sample clock, about 70 ps rms, and not of the sampling [inferred].
- **A signal through a BNC at 8 GS/s.** B alone (0xFFFFE5E5, 0xAA), front end B at ÷10 DC ×2 (0x547E00), offset
  DAC 0x1FFF, the cable from the CAL BNC on the channel 2 BNC. Taken with the 8 GS/s codes, which were made
  with front end A and the internal signal, and with all delays at 90.
  - The calibrator has to be off (latch 0x00 and `lc584 cal off`): its signal reaches the ADCs in every relay
    state (§11.4). A first try with it on was of no use. With it off no DDS line is left (0.05 counts at
    most).
  - The CAL BNC signal is locked to the sample clock (§11.6): 8 MHz is 1000 points per period and 2 MHz is
    4000. So the periods of one record laid over each other give the waveform at 125 ps per point, with a
    noise of 0.1 to 0.3 counts. A point then comes from the same one or two ADCs every time, and the ADC
    offsets make a pattern of 16 or 8 points (up to 3.4 counts). It was taken from the flat parts and
    subtracted.
  - **Record timing from this signal.** On an edge a wrong record time shows as a ripple of four points (0.03
    counts per ps). Each record against its target:

    | Delays | Record 1 | Record 2 | Record 3 | Record 4 |
    |---|---|---|---|---|
    | all 90 | +66 ps | +38 ps | −31 ps | −73 ps |
    | 8 GS/s codes | +4 ps | −6 ps | −2 ps | +4 ps |

    - Mean of four signals (the square wave at 8 and 2 MHz, the pulse at both). A single record is within
      12 ps of it.
    - With all at 90 this is the error that the DDS line gave (+58, +39, −28, −69 ps). **So the codes made
      with the internal signal through front end A hold for a BNC signal through front end B:** 55 ps rms
      becomes 4 ps.
    - The largest step between neighbouring points on the edge is 4.3 to 4.5 counts with the codes and 8.9 to
      9.1 counts with all at 90. The step of the signal is 64 counts.
  - **The CAL BNC edge at 125 ps per point** (÷10 ×2, with the cable), in % of the step against the time after
    half level:

    | Time, ns | −1 | −0.5 | 0 | 0.5 | 1 | 2 | 3 | 5 | 10 | 20 | 30 |
    |---|---|---|---|---|---|---|---|---|---|---|---|
    | Rising, % | 8 | 27 | 50 | 66 | 71 | 72 | 76 | 85 | 91 | 97 | 100 |
    | Falling, % left | 92 | 72 | 48 | 32 | 28 | 29 | 23 | 15 | 9 | 3 | 1 |

    - A fast part of about 70 % of the step (10 to 60 % in 1.1 to 1.2 ns), a flat stretch from 1 to 2 ns, then
      a slow part of 20 to 30 ns. Both edges, both frequencies and the pulse show the same.
    - 10 to 90 % is 10.3 to 10.7 ns. §11.11 gave 7.8 and 6.0 ns at 2 GS/s; the value depends on where the top
      is taken on the slow part.
    - The internal square wave has no slow part, and it does not pass the ÷10 attenuator. Whether the slow
      part comes from the CAL driver, the cable or the compensation of the attenuator is [open]. The same
      signal through ÷1 with a lower CAL level would tell [not done].
  - **Square wave:** step 64.3 to 64.4 counts for 1.00 V; high for 251.0 of 500 ns at 2 MHz and for 63.8 of
    125 ns at 8 MHz.
  - **25 ns pulse** (latch 0x20): with DV 0x08 (2 MHz) it is 26.4 ns wide at half level and reaches the level
    of the square wave. With DV 0x00 (8 MHz) it is 11.05 ns wide and reaches 88 % of it. Why the width
    follows DV is [open].
  - Noise of single samples against the mean waveform at this gain: 1.3 counts rms.
- **Left on the instrument:** as before the test. Four channels (0xEDEEF5F6, 0x66), CS 0x04, divider code
  0x72, front ends ÷10 DC (offset DACs 0x1FFF, gain 0x1000), trims 0x200, all 16 delays at 90, calibrator off,
  CAL BNC at 1 kHz and 1.00 V. `lc584 acq` runs as before.
- **Open:**
  - Which digitizers the firmware delays for 8 GS/s, and its targets for each mode [not read]. The choice
    here (digitizers 3 and 4 late) keeps the order 2, 4, 1, 3 of ENPP 2.
  - The codes are in a host script only. A channel mode with its rate, the merge of the buffers and a delay
    calibration in the firmware need a new build.
  - How the codes hold over time and temperature: they were checked on the same day only.
  - Gain and offset trims of the 16 ADCs at these rates; they set the −40 dB of the images.
  - The latency value and the trigger position at N = 1.
  - N = 16; the ADC pattern at N = 2 with ENPP 2; a two-channel word at N = 1 (4 GS/s on two inputs).
  - The slow part of the CAL BNC edge; the width of the pulse against DV.

### 11.13 A BeagleBone Black with eMMC on the adapter (2026-12-13)

- **Question:** does the eMMC disturb the GPMC bus? The first BBB has no eMMC (the user). The second one has:
  192.168.1.43. It runs the same µSD image, firmware 1213-1523, on the adapter in the
  LC584.
  - The eMMC hangs on gpmc_ad0..7 (data), gpmc_csn1 (clock, P8_21) and gpmc_csn2 (command, P8_20) (§5).
  - On the adapter AD0..7 carry BA1..8 at ALE, PAGE, CTRL, STATUS (SDRA on AD0) and the byte data of the
    acquisition board, BD15..8 (§3, §4). So every bus cycle uses these eight lines.
- **Result: no interference found.** Every result below is that of the first BBB.
- **Boot [measured: registers and RAM read, nothing written]:**
  - CONTROL_STATUS (0x44E1_0040) = 0x0040033C: SYSBOOT[4:0] = 11100. The ROM tries MMC1 (the eMMC) first, then
    MMC0 (µSD), UART0, USB0. S2 was not held.
  - The loader in the internal RAM (0x402F_0400) is the `MLO` of our µSD card: of 109,056 bytes 19 differ, all
    near the end (its variables [inferred]). So the ROM got no boot image from the eMMC and went on to the
    µSD. What the eMMC holds was not read.
  - The image header at 0x8200_0000 names "RTEMS adaptertest 1213-1523".
- **The eMMC port as the loader leaves it [measured before `ad init`]:**
  - Pads: gpmc_ad0..7 = 0x31 (mmc1_dat, pull-up, receiver on), gpmc_csn1 and gpmc_csn2 = 0x32 (mmc1_clk,
    mmc1_cmd). The loader sets these on every BBB [read: U-Boot `board/ti/am335x/mux.c`].
  - Controller MMCHS1 (0x481D_8000): module clock on, bus power on (HCTL 0x0B00), and the **card clock on at
    400 kHz** (SYSCTL 0x000E3C07: CEN = 1, divider 240). The command, argument and response registers are 0:
    no command with an answer since the controller reset. PSTATE 0x01F70000: CMD and DAT3..0 are high.
  - BUSEN is 0 until `ad init`, so the adapter drives nothing to the instrument while the ROM and the loader
    use AD0..7 as MMC lines (§2) [not measured].
- **After `ad init` [measured]:**
  - gpmc_ad0..15 are on the GPMC (0x28, pull off). The pads of P8_20/P8_21 stay on the MMC function, and the
    card clock runs on (SYSCTL unchanged after all tests).
  - The RTEMS device tree disables mmc2 (§5). That keeps the RTEMS driver away; it does not undo the loader's
    set-up.
- **So the eMMC gets a 400 kHz clock all the time, which §5 wanted to avoid.** It still can't answer
  [inferred]: an eMMC acts on its command line only, and CMD stays high. With no command it stays idle and
  leaves its data lines released, whatever the AD bus does on them.
- **Bus tests with the eMMC present [measured]:**

  | Test | Result | First BBB |
  |---|---|---|
  | STATUS after `ad init`, `ad reset 0` (50 reads) | ae / be (LINE toggles) | the same |
  | `id` | MTC428 +06 = 0x1d, +08 takes 0x0A: "LC584 9614-3 board" | the same (§11.2) |
  | Bit-serial reads, 200 each | straps 00, DIP 02, overload 80ff, MST429A 00: 200 of 200 | the same (§11.2) |
  | ADC end of conversion, 2000 reads | 2000 ones | 1 (§11.2) |
  | Buffer: 0000/5500/AA00/FF00 and a walking one on BD15..8 (= AD7..0), 4 channels | 48 of 48 | passes (§11.2) |
  | Buffer: address walk BA1..BA20, 4 channels | 84 of 84 | – |
  | Buffer: random addresses and data | 26,624 words, 0 wrong, 0 BERR | – |
  | `lc584 init` | all eight steps, 11 runs (4 after `_RESET`) | passes |
  | `lc584 acq`, no signal: mean of records 2, 3, 4 | 0.3..0.65, 17.9..18.1, −12.5..−12.25 | 0.34, 17.66, −12.43 |
  | Calibration square wave 4.7 MHz (§11.4), records 1, 2 | −74..73, −68..66 | −71..73, −66..67 |
  | The same, records 3, 4 | −65..67, −74..79 | −63..67, −76..76 |
  | 8-bit register read, 256 at the MCG426 | 1063 ns, 1074 ns | 1063 ns (§11.2) |
  | 16-bit buffer read, 4096 words | 1001 to 1002 ns | 955 ns (§11.2) |
  | 16-bit buffer write, 65,536 words | 966 ns | – |

  - The no-signal means cover about 1400 acquisitions. One record taken straight after the front ends came
    back from the calibration position was 0.6 lower in records 2 and 4.
  - The square-wave figures are the minimum and maximum of two records each.
- **The buffer read is 47 ns slower than the one figure of §11.2.** Not an eMMC effect [inferred]:
  - 1002 ns is 16 periods of HBCKC (62.5 ns, from X1 on the adapter). 1063 ns is 17 periods. 955 ns is a mix
    of 15 and 16.
  - So the MTC428 seems to time its answer on HBCKC, and a few ns of loop time choose between two grid values.
    The 955 ns came from an earlier firmware build.
  - The GPMC counts its own clock and waits for WAIT (P9_11). The eMMC lines take no part in that.
  - A figure from the first BBB with firmware 1213-1523 would settle it [open].
- **Record 1 is no reference here:** the generator of §11.5 is still on the channel 1 BNC (about 3 V, 1 kHz).
  - At ÷1 the record reads −6 (low) or over range (high). At ÷10 the high level is 98..106, as in §11.5. In the
    calibration position (BNC off) the record is quiet, −13..−4.
  - A record of 100 µs holds one level, or one edge. Over 100 s (1347 acquisitions) it was low for about 13 s,
    then high for 13 s, with 3 s of edges between: a beat of 34 s. The acquisitions run on the 1 ms tick of the
    firmware, and the generator is 29 ppm away from it [inferred].
- **Other findings [measured before `ad init`]:**
  - P9_24 and P9_26 (`_ITMB`, `_INT4`) are DCAN1 pins from boot until `ad init` (pads 0x32, 0x12). The RTEMS
    BSP sets them for its CAN driver [read: `bsps/arm/beagle/can/dcan_am335x.c`]. P9_26 is then an output
    against U20. `ad init` makes both GPIO inputs (0x2F). This is the same on any BBB.
  - P9_41 is 0x27: the clkout2 hog is off, so the adapter device tree is in use.
  - GPMC CS0 before `ad init` holds the reset values (CONFIG7 0xF48).
- **Slip:** `bench 23490006 10000 b` read 65,536 bytes upward from the MTC428 and ended with BERR (the count is
  hex). Reads only; the flag was clear afterwards, and `lc584 init` passed after it.
- **State left:** as `lc584 init` leaves it (front ends ÷1 DC, calibrator off, PP1 = 1).
- **Open:**
  - A firmware change in `adapter_init()`: stop the card clock (CEN, or the module clock of MMCHS1) and make
    P8_20/P8_21 GPIO inputs with pull-up. Another one keeps P9_24/P9_26 off DCAN1 from the start. Both need a
    new build.
  - A boot image on the eMMC would start before the µSD, unless S2 is held. Keep the eMMC without one.
  - Long runs with a warm instrument; the 9314; a BBB with another eMMC type.

### 11.14 Gain calibration with the CAL signal: the channel 2 input (2026-12-13/14)

- **Set-up:** the second BBB (192.168.1.43), firmware 1213-1523, no new build. Host scripts send the shell
  commands `lc584 fe`, `gain`, `offset`, `trim`, `dac`, `calosc` and `acq`.
  - The CAL BNC is cabled to the channel 2 BNC: front end 1, record channel 3 (§11.8). Four channels, 100 MS/s,
    records of 100,000 samples (1 ms). The CRT is off (§11.7).
  - Reference: the CAL level at code 0x3FFF of DAC E address 1 is 1.000 V within 0.2 % (§11.8). Every volt
    figure below is a ratio to it.
  - Scale: 32 ADC counts are one division, so a setting of v volts per division wants 32 / v counts per volt.
  - After a power-up: `ad init`, `ad reset 0`, `id`, `lc584 init`; then the front-end words 0x107E00, 0x407E00,
    0x107600, 0x407600, `lc584 calosc 0`, `wb 2343002c 3a` (DV = 1 kHz), `lc584 dac 2 2 2000` and
    `lc584 dac 2 1 3fff`.
  - **Warm-up:** the gain of the channel is 0.40 % high 5 minutes after power-on and 0.17 % high after 11
    minutes. After about 22 minutes it moves less than 0.005 % per minute. All figures are from a warm
    instrument.
- **Method:**
  - The signal is the pair of steady levels of the CAL BNC: latch 0x60 (ground) and 0x80 (the level of DAC E
    address 1). One record at each level; the step between the two means is the reading.
  - Before a step the offset DAC puts the ground level at minus half the step. So the step lies in the middle
    of the ADC range. Most steps are 160 counts high (5 divisions).
  - **A step is read at four places 2 counts apart** (ground level 3 and 1 counts under and over that place)
    and the four are averaged. The reason is the pattern of the ADCs (below).
  - **After a change of the amplitude DAC the script waits 4 s.** The reason is the creep of the level (below).
  - **Ratio of two steps by tiles:** the offset DAC puts the small step n times end to end over the span of
    the big one. The big step is read before and after. The ratio is n plus the sum of the gaps between the
    tiles, divided by the mean small step.
    - Both steps use the same part of the ADC range, so the curve of the ADCs drops out. The size of the offset
      steps does not count either: every level is measured.
    - Each ratio is run from four starting places 2 counts apart.
  - "Hybrid sensitivity" below is counts per volt at the input of the hybrid: the value at the BNC times the
    attenuator factor.
- **How good a reading is [measured]:**
  - The same step read again at once: within 0.01 counts.
  - **The ADCs have a pattern that repeats every 8 counts.** A step of 160 to 200 counts changes by up to
    ±0.1 % when its two ends move by a few counts (scans in steps of 1 count over 16 counts, gain codes 0x251F
    and 0x28A8). Places 8 counts apart read alike.
    - The four ADCs of the record move differently with the place: ADC d from +0.15 to −0.19 %.
    - Four places 2 counts apart give the mean of all 16 places within 0.01 %.
    - A test with places 8 counts apart showed nothing: it met the same phase of the pattern each time.
  - Along the range a step of 20 counts changes by −2.3 to +1.6 % (0.4 counts) with its place. The tiles
    take that out.
  - Noise in a record at the highest gain (×5, gain 0x3000, 17,600 counts/V), ground level on the BNC: 4.4
    counts rms at ÷1 (0.25 mV), with single peaks up to 42 counts, and 3.1 counts rms at ÷10.
    - At ÷1 there are lines at 12.000 MHz (0.11 mV amplitude), 24, 20, 40 and 28 MHz. At ÷10 they are gone.
      So they come in on the cable, as the rare peaks do. The amplifier alone has about 0.17 mV rms.
    - At ×1 and gain 0x1000 the record has 0.97 counts rms: the floor of the digitizer.
- **The CAL source: DAC E address 1 and the DV output [measured]:**
  - Zero: steps at codes 0x2010 to 0x2100 lie on a line that crosses zero at code 8191.8. With 1.000 V at
    0x3FFF one code is 0.12208 mV. Codes up to 0x2000 give the ground level.
  - The ground level itself is 0.36 mV lower while the code is above 0x2000.
  - **Levels**, each as a ratio to a larger one (tiles, 4 starting places, 2 readings each, gain 0x28A8):

    | Code | Level, mV | Against the line, % | Measured as | Single runs |
    |---|---|---|---|---|
    | 0x3FFF | 1000.00 | (reference) | | |
    | 0x2FFF | 500.86 | +0.18 | 0x3FFF / 1.9966, 2 tiles through ÷10 | 1.9961 to 1.9968 (8) |
    | 0x2800 | 250.55 | +0.20 | 0x3FFF / 3.9912, 4 tiles through ÷10 | 3.9904 to 3.9920 (8) |
    | 0x2333 | 100.206 | +0.20 | 0x3FFF / 9.9794, 10 tiles through ÷10 | 9.9768 to 9.9834 (8) |
    | 0x2199 | 49.965 | +0.02 | 0x2333 / 2.0055, 2 tiles through ÷1 | 2.0053 to 2.0058 (8) |
    | 0x20CD | 25.098 | +0.18 | 0x2333 / 3.9926, 4 tiles through ÷1 | 3.9912 to 3.9940 (8) |
    | 0x2052 | 10.130 | +0.93 | 0x2333 / 9.8925, 10 tiles through ÷1 | 9.8901 to 9.8960 (8) |

    - "Against the line": the line from zero at code 8191.8 to 1.000 V at 0x3FFF.
    - So the levels from 25 mV to 0.5 V are 0.2 % above that line, and the 10 mV level 0.9 % (0.76 code). The
      scripts use the measured levels, not the line.
    - 0x2199 is on the line. Bit 9 of the DAC weighs about 1.3 codes too much: the steps of one code into
      0x2200, 0x2600, 0x2A00 and 0x2E00 measure 2.2 to 2.35 codes, the other carries 0.4 to 1.5.
    - The step into 0x3000 is 1.2 ± 0.4 codes. So the bend between 0.5 V and 1 V is not the weight of bit 12.
      Its cause is [open].
  - **The level creeps after a change of the code:**

    | Change, after 20 s at the first code | 1 s | 2 s | 4 s |
    |---|---|---|---|
    | 0x3FFF to 0x2333: step against the settled one, % | +0.10 | +0.05 | +0.005 |
    | 0x2333 to 0x3FFF | −0.065 | −0.04 | −0.015 |

    - A change of the attenuator relay alone leaves nothing (within ±0.02 %).
    - Without the wait the second big step of a level run read 0.045 to 0.05 % under the first. With 4 s the
      two ratios of a run agree within 0.03 %, with no order.
  - **The square wave against the steady levels:** the plateaus of the 1 kHz square wave, from 50 µs after an
    edge, give the steady step within 0.1 % (+0.03 to +0.07 % through ÷10, +0.02 to +0.10 % through ÷1). So
    the steady levels stand for the square wave.
- **The four ADCs of the digitizer (record 3)**, ÷1, ×1, gain 0x1000, a step of 157 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 158.68 | 154.85 | 157.73 | 157.24 | 3.83 (2.4 %) |
  | Gain code found | 0x1E3 | 0x22D | 0x1F6 | 0x1FF | |
  | Offset code found | 0x1FA | 0x208 | 0x203 | 0x1F9 | |
  | Step with these codes | 157.14 | 157.10 | 157.13 | 157.10 | 0.04 (0.03 %) |

  - The middle of the step: 0.99 counts apart before, 0.04 after.
  - Three passes with the measured trim slopes (ham435_digitizer.md §2.3). The mean gain and the mean level of
    the four stay as they were.
  - A run with single-place readings gave the same codes within one step (gain b 0x22E, offset c 0x204).
  - With these codes the four ADCs agree within 0.02 to 0.04 % in the settings from 5 mV to 200 mV/div. The
    codes are for 100 MS/s (§11.11).
- **Attenuators [measured]:** one CAL level through both positions at one gain code, 10 tiles.

  | Run | ÷10 | ÷100 against ÷10 | ÷100 |
  |---|---|---|---|
  | 2026-12-13: 8 and 6 runs, single-place readings, no wait | 9.8511 | 9.8484 | 97.02 |
  | 2026-12-14 morning: 6 and 6 runs, the same way | 9.8555 | 9.8482 | 97.06 |
  | 2026-12-14: 8 and 8 runs, four starting places, 4 s wait | **9.8530** | **9.8499** | **97.05** |

  - The last run has two set-ups for each ratio: gain 0x1017 with level 0x3333 and gain 0x27F2 with 0x2333
    for ÷10; gain 0x27C4 with 0x3FFF at ×1 and gain 0x18D3 with 0x3333 at ×5 for ÷100 against ÷10.
  - Its 8 runs lie within 9.845 to 9.858 for ÷10 and within 9.841 to 9.858 for the second ratio.
    There is no order by place or set-up (sd 0.05 %). So each mean is good to about 0.02 %, and ÷100 to
    0.03 %, if that scatter is noise. On channel 4 it is not: the ÷10 runs come back one by one, and the factors
    are good to about 0.05 % and 0.1 % (§11.16).
  - **Check without tiles:** the step of 0x2333 through ÷1 over the step of 0x3FFF through ÷10, at one gain
    code, each averaged over 16 places: 0.98690 at gain 0x251F and 0.98722 at 0x28A8. With the level ratio
    9.9794 of the table above that is ÷10 = 9.850, −0.03 % from the tile figure.
    - With single-place readings and no wait the same check stood 0.08 to 0.11 % off.
  - Both factors are under the nominal 10 and 100, by 1.5 % and 2.9 %. The instrument keeps its own factors for
    each channel in the EEPROM (front_end.md §3.3). They were not read [open].
  - **The ÷10 path has a slow tail.** On the square wave through ÷10 the step is 0.5 % short from 5 to 20 µs
    after the edges and 0.1 % short from 20 to 50 µs. From 50 µs on it is within 0.07 % of the steady step.
    Through ÷1 there is no tail (within 0.1 % from 5 µs on). So it is the frequency compensation of the ÷10
    divider of this channel [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Nominal ×1 | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|
  | 0x0000 | 8.15 | 8.4 | 16.18 | 41.80 | ÷1 | 9126 |
  | 0x0400 | 8.15 | 8.45 | 16.18 | 41.82 | ÷1 | 9125 |
  | 0x0800 | 8.16 | 8.55 | 16.21 | 41.88 | ÷1 | 9127 |
  | 0x0C00 | 8.33 | 8.8 | 16.53 | 42.70 | ÷1 | 9119 |
  | 0x1000 | 9.82 | 10 | 19.52 | 50.34 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 9086 |
  | 0x1400 | 13.80 | 13.33 | 27.34 | 70.65 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8993 |
  | 0x1800 | 17.68 | 18.45 | 35.12 | 90.78 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8917 |
  | 0x1C00 | 25.10 | 25.53 | 49.66 | 128.56 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8878 |
  | 0x2000 | 32.26 | 35.33 | 64.08 | 165.69 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8832 |
  | 0x2400 | 44.69 | 48.89 | 88.85 | 229.50 | ÷10 | 8811 |
  | 0x2800 | 59.53 | 67.66 | 118.15 | 305.40 | ÷10 | 8789 |
  | 0x2C00 | 80.22 | 93.64 | 159.24 | 410.75 | ÷10 | 8774 |
  | 0x3000 | 107.97 | 110 | 213.91 | 551.30 | ÷10 | 8761 |
  | 0x3400 | 116.47 | 117 | 230.91 | 596.80 | ÷10 | 8756 |
  | 0x3800 | 117.30 | 117.5 | 232.59 | 599.50 | ÷10 | 8755 |
  | 0x3C00 | 117.39 | 117.8 | 232.46 | 601.26 | ÷10 | 8755 |
  | 0x3FFF | 117.39 | 118 | 232.53 | 601.64 | ÷10 | 8754 |

  - ×1 runs from 261 to 3757 counts per volt, a factor of 14.4. The DAC acts between 0x0C00 and 0x3400; outside
    that the gain is flat.
  - The nominal curve is the one in the original firmware (docs/03 §1.1; its points are one code lower). The
    hybrid is within 5.5 % of it up to 0x1C00 and within 2 % from 0x3000 up. From 0x2000 to 0x2C00 it is 9 to
    14 % under it.
  - **×2 = 1.984** (1.979 to 1.988) and **×5 = 5.125** (5.106 to 5.136), the same at all 17 codes. The 2.07
    and 5.21 of §11.5 are from a step of 11 counts on channel 1; a step that small is good to a few percent.
  - The levels of this table have codes between the measured ones and are taken from the line. So the table
    is good to about 0.3 %. The eight top points of ×1, taken through ÷1 as well, agree within 0.35 %.
  - Between two points one gain code is 0.03 % (0.016 % under 0x1000). The curve is not a straight line in the
    logarithm there: a code taken that way is up to 3 % off. The codes of the next table were tuned by
    measurement.
- **The offset DAC [measured]:** −61.9 µV per step at the input of the hybrid, the same at every gain code
  (−62.4 to −61.7) and gain step (×2 −61.8, ×5 −61.4). So ±0.507 V in all, times the attenuator factor at
  the BNC.
  - The firmware's nominal ranges are ±1.3 V and ±0.511 V (1.3 V × 0.392857, the low range; docs/03 §1.1).
    The measured range is the low one. But our words have ctrl0 = 0, and the bit map reads ctrl0 = 1 as the
    low range (front_end.md §3.1). ctrl0 = 1 was not tried, so the sense of the bit is [open].
  - "Zero-offset code" is the offset code that puts 0 V at the BNC on 0 counts. It moves with the gain code,
    from 9126 to 8754 at ×1 and from 8922 to 8734 at ×5.
  - With the offset DAC at 0x1FFF the level is 7.1 counts + 32.6 mV × the hybrid sensitivity (within 1 count
    over the ×1 curve). So the amplifier has 33 mV of its own offset, and the digitizer 7 counts.
- **A gain code for each setting [measured]:**

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2E50 | −0.03 | ÷100, 164.8 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2ECD | 0.00 | ÷10, 162.8 at 0x2800 | 160.6 at 0x20CD | −0.02 | 8752 | −0.3925 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2EAA | +0.02 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | −0.01 | 8764 | −0.1985 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x254E | +0.01 | ÷10, 162.4 at 0x3FFF | 160.2 at 0x2333 | −0.05 | 8805 | −0.0991 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x1984 | +0.02 | ÷1, 160.4 at 0x2800 | 160.4 at 0x2800 | +0.02 | 8902 | −0.0395 |
  | 100 mV | ÷10, ×1 | 3153.0 | 0x2E72 | −0.01 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | 0.00 | 8758 | −0.1946 |
  | 200 mV | ÷10, ×1 | 1576.5 | 0x251F | 0.00 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | 0.00 | 8799 | −0.0976 |
  | 500 mV | ÷10, ×1 | 630.6 | 0x195A | +0.03 | ÷1, 158.0 at 0x2800 | 64.1 at 0x3FFF | +0.15 | 8911 | −0.0395 |
  | 1 V | ÷100, ×1 | 3105.6 | 0x2E3D | +0.02 | ÷10, 157.9 at 0x2FFF | 32.1 at 0x3FFF | +0.36 | 8759 | −0.1934 |
  | 2 V | ÷100, ×1 | 1552.8 | 0x24F0 | −0.03 | ÷10, 157.6 at 0x3FFF | 16.1 at 0x3FFF | +0.45 | 8802 | −0.0971 |
  | 5 V | ÷100, ×1 | 621.1 | 0x192E | +0.02 | ÷1, 155.6 at 0x2800 | 6.4 at 0x3FFF | +0.25 | 8910 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.6 | 0x0FDE | −0.02 | ÷1, 155.5 at 0x2FFF | 3.2 at 0x3FFF | +0.04 | 9105 | −0.0193 |

  - "Path": attenuator and gain step of the firmware's range table (front_end.md §3.3).
  - "Wanted": the hybrid sensitivity, 32 / (V/div) times the attenuator factor, in counts per volt.
  - "Tuned through": the attenuator position and CAL level used for the tuning, and the step they give. The
    gain code was changed until the step, averaged over the four places, was right. "Reached" is the error of
    the code that was kept. The tuning took 2 to 6 codes.
  - "Check in the setting": a step with the attenuator and gain step of the setting itself.
    - 5 mV to 200 mV/div: within 0.05 %.
    - From 500 mV/div up the largest level gives 64 counts or less. The errors are 0.12 counts at most.
    - 2 mV/div: the 10 mV level would give 162 counts there, but the record touches the end of the scale
      (noise peaks). This code rests on the ÷10 and ÷100 factors (closure test below).
  - "Zero": the zero-offset code. "Per step": counts per step of the offset DAC.
  - The table of the morning (single-place readings) differs by 0 to 7 gain codes, 0.15 % at most.
- **Closure test [measured]:** every gain code of the table, measured again through each attenuator position
  and CAL level that gives 100 to 200 counts. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2E50 | – | 0x2333: 162.65, −0.04 | 0x3FFF: 164.70, −0.10 |
  | 5 mV | 0x2ECD | 0x20CD: 160.55, −0.05 | 0x2800: 162.73, −0.01 | – |
  | 10 mV | 0x2EAA | 0x2199: 159.84, −0.03 | 0x2FFF: 162.72, +0.03 | – |
  | 20 mV | 0x254E | 0x2333: 160.25, −0.05 | 0x3FFF: 162.36, −0.01 | – |
  | 50 mV | 0x1984 | 0x2800: 160.38, +0.02 | – | – |
  | 100 mV | 0x2E72 | 0x2199: 157.41, −0.08 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x251F | 0x2333: 157.89, −0.05 | 0x3FFF: 160.01, +0.01 | – |
  | 500 mV | 0x195A | 0x2800: 158.02, +0.02 | – | – |
  | 1 V | 0x2E3D | 0x2199: 155.10, −0.05 | 0x2FFF: 157.89, +0.02 | – |
  | 2 V | 0x24F0 | 0x2333: 155.50, −0.07 | 0x3FFF: 157.57, −0.02 | – |
  | 5 V | 0x192E | 0x2800: 155.65, +0.02 | – | – |
  | 10 V | 0x0FDE | 0x2FFF: 155.52, −0.02 | – | – |

  - All 20 readings: −0.10 to +0.03 %, mean −0.02 %, rms 0.04 %.
  - Mean by level: 0x20CD −0.05, 0x2199 −0.05, 0x2333 −0.05, 0x2800 +0.01, 0x2FFF 0.00, 0x3FFF −0.03.
  - Mean by attenuator: ÷1 −0.03 (11), ÷10 −0.01 (8), ÷100 −0.10 (1).
  - The levels up to 0x2333 through ÷1 read 0.04 to 0.07 % under the larger levels through ÷10 at the same
    gain code. The check without tiles above shows the same gap (0.03 %). The two tile ratios in it are each
    good to about 0.02 %, so the gap is at the edge of their errors. Channel 3 does not show it, and channel 4
    has it with the other sign (+0.05 %). So it belongs to the input: to its ÷10 factor (9.848, not 9.853) or
    to the curve of its ADCs (§11.15, §11.16) [inferred].
  - 50 mV, 500 mV and 5 V/div were tuned with the reading that the test repeats. So their lines show only how
    well a reading repeats: 0.02 %.
  - With single-place readings and no wait the same test gave −0.16 to +0.06 %, rms 0.09 %.
- **How exact [inferred]:**
  - Against the CAL level of 1.000 V: about 0.1 % for every setting. The closure test shows that for 2 mV to
    2 V/div; 5 and 10 V/div rest on the same factors.
  - The CAL level itself is known to 0.2 % (§11.8). So about 0.3 % in volts. Not checked against a calibrated
    instrument yet.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    ÷10 tail above is not corrected.
- **State left:** channel 2 at 200 mV/div: front end 1 = 0x407E00, gain 0x251F, offset 0x2593 (0 V at −2.5
  divisions). Record 3 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 3 reads −84
  to 84. Front ends 0, 2, 3 are untouched (0x107E00, 0x107600, 0x407600).
  - `lc584 init` puts the trims back to 0x200, the gain to 0x1000 and the offset to 0x1FFF.
- **Software:** host scripts in `tools/lc584_proto/gaincal/`. The firmware has no table of codes and no
  calibration command yet.
  - `gcal.py`: steps, centring, place averaging, tiles. `daccal.py <frame> <gain>`: the CAL levels
    (`caldac.json`). `fecal.py <frame>`: the whole run for one input (`cal_frame<k>.json`), 26 minutes.
    `closure.py <frame>`: the closure test. `sqcheck.py`: square wave against steady levels. `warm.py`: waits
    for the warm-up.
  - Tests: `phase.py` (scan by place), `relax.py` (creep), `dnl.py` (DAC carries), `span.py`, `gdep.py`.
- **Open:**
  - Done since: the other three inputs (channel 3: §11.15, channel 4: §11.16, channel 1: §11.17).
  - Which part of the CAL level bends by 0.2 % between 0.5 V and 1 V. A DC reading of the BNC at 0x3FFF and
    0x2333 on a second instrument would tell, and would check the 1.000 V.
  - The EEPROM factors for ÷10 and ÷100, as a check of 9.853 and 97.05.
  - The compensation of the ÷10 and ÷100 dividers (the 50 µs tail), per channel.
  - The settings from 500 mV/div up have a check with a small step only: the CAL BNC gives 1 V at most.
  - The calibration in the firmware (a new build). Trims and codes at the other sample rates and in the two-
    and one-channel modes. Drift with temperature. The 50 Ω path (not used: it needs the overload watch).
  - The source of the 12 MHz lines on the cable.

### 11.15 Gain calibration with the CAL signal: the channel 3 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 3 BNC: front end 2, record channel 2
  (§11.7).
  - The same firmware (1213-1523), scripts and method: steps between the two steady levels of the CAL BNC,
    each read at four places 2 counts apart, 4 s wait after a change of the amplitude DAC, ratios by tiles.
  - The CAL levels are the table of §11.14. They belong to the source, so they were not measured again.
  - The instrument had been on for 2.4 hours. The run (`fecal.py 2`) took 26 minutes and had no errors.
- **The result against channel 2 [measured]:**

  | | Channel 3 input | Channel 2 input (§11.14) | Difference |
  |---|---|---|---|
  | ÷10 | 9.8477 | 9.8530 | −0.05 % |
  | ÷100 against ÷10 | 9.8673 | 9.8499 | +0.18 % |
  | ÷100 | 97.17 | 97.05 | +0.12 % |
  | Gain step ×2 | 2.039 | 1.984 | +2.8 % |
  | Gain step ×5 | 5.291 | 5.125 | +3.2 % |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.68 to 119.33 | 8.15 to 117.39 | −5.4 to +6.6 % by code |
  | Offset DAC, µV per step at the hybrid input | −61.8 | −61.9 | |
  | Offset of the amplifier, mV | −5.1 | +32.6 | |
  | Offset code for 0 V on 0 counts, ×1 | 8112 to 8205 | 8754 to 9127 | |

  - The two hybrids differ by a few percent in every figure, and the attenuators by 0.05 to 0.2 %. So each
    input needs its own factors and its own gain codes.
- **The four ADCs of the digitizer (record 2)**, ÷1, ×1, gain 0x1000, a step of 152 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 152.21 | 150.23 | 152.23 | 152.96 | 2.73 (1.8 %) |
  | Gain code found | 0x1FC | 0x222 | 0x1FB | 0x1EC | |
  | Offset code found | 0x211 | 0x1EC | 0x201 | 0x201 | |
  | Step with these codes | 151.89 | 151.93 | 151.92 | 151.90 | 0.03 (0.02 %) |

  - The middle of the step: 2.41 counts apart before, 0.16 after. Three passes, as for record 3.
  - In the settings from 5 mV to 200 mV/div the four agree within 0.08 to 0.13 % (record 3: 0.02 to 0.04 %).
    ADCs a and c read about 0.05 % over the mean there and b and d about 0.05 % under it, the same in all six
    settings. That is 0.08 counts on a step of 160, or 1.5 codes of the gain trim.
    - The trim step is 152 counts high and the steps of the settings 156 to 163. A difference of 0.08 counts
      between the curves of the ADCs over those 4 counts at each end would explain it. Tested on record 4:
      there the four ADCs differ with the size of the step in just this way (§11.16) [measured there].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **9.8477** | 9.8398 to 9.8592 | 0.066 % |
  | ÷100 against ÷10 | **9.8673** | 9.8551 to 9.8759 | 0.069 % |

  - ÷100 = **97.17**. Each mean is good to about 0.025 %, ÷100 to 0.035 %, if the scatter is noise. By §11.16
    it is not: about 0.05 % and 0.1 %.
  - Two set-ups for each ratio, 4 runs each: gain 0x1081 with level 0x3333 (9.8452) and gain 0x27AE with
    0x2333 (9.8501) for ÷10; gain 0x2782 with 0x3FFF at ×1 (9.8707) and gain 0x191C with 0x3333 at ×5
    (9.8638) for ÷100 against ÷10. The set-ups differ by 0.05 and 0.07 %, inside the scatter.
  - The closure test below agrees with the ÷10 figure within 0.01 %.
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against channel 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|
  | 0x0000 | 8.68 | +6.4 | 17.73 | 45.96 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8188 |
  | 0x0400 | 8.69 | +6.6 | 17.73 | 45.96 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8188 |
  | 0x0800 | 8.69 | +6.4 | 17.74 | 45.99 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8191 |
  | 0x0C00 | 8.75 | +5.0 | 17.82 | 46.32 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8190 |
  | 0x1000 | 9.51 | −3.2 | 19.36 | 50.16 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8196 |
  | 0x1400 | 13.05 | −5.4 | 26.62 | 69.03 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8205 |
  | 0x1800 | 17.28 | −2.2 | 35.30 | 91.67 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8154 |
  | 0x1C00 | 24.28 | −3.3 | 49.32 | 128.30 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8143 |
  | 0x2000 | 32.31 | +0.1 | 65.96 | 171.55 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 8114 |
  | 0x2400 | 44.70 | 0.0 | 91.27 | 237.01 | ÷10 | 8118 |
  | 0x2800 | 60.83 | +2.2 | 124.09 | 321.94 | ÷10 | 8112 |
  | 0x2C00 | 83.60 | +4.2 | 170.53 | 442.01 | ÷10 | 8119 |
  | 0x3000 | 111.35 | +3.1 | 226.93 | 587.03 | ÷10 | 8122 |
  | 0x3400 | 118.64 | +1.9 | 241.95 | 628.32 | ÷10 | 8122 |
  | 0x3800 | 119.23 | +1.6 | 243.10 | 629.79 | ÷10 | 8123 |
  | 0x3C00 | 119.32 | +1.6 | 243.22 | 631.26 | ÷10 | 8122 |
  | 0x3FFF | 119.33 | +1.7 | 243.16 | 631.22 | ÷10 | 8123 |

  - ×1 runs from 278 to 3819 counts per volt, a factor of 13.7 (channel 2: 14.4). The DAC acts between 0x0C00
    and 0x3400 here too.
  - **×2 = 2.039** (2.031 to 2.043) and **×5 = 5.291** (5.272 to 5.309), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within 0.4 %.
  - "Against channel 2": the ×1 curve of this hybrid over that of §11.14. It runs from −5.4 % (code
    0x1400) to +6.6 % (code 0x0400). So one curve with a factor for each channel would not do.
- **The offset DAC [measured]:** −61.8 µV per step at the input of the hybrid (−62.1 to −61.5 over the gain codes;
  ×2 −61.6, ×5 −61.6). That is the figure of channel 2 within 0.2 %.
  - With the offset DAC at 0x1FFF the level is 1.3 counts − 5.1 mV × the hybrid sensitivity (within 1.2
    counts over the ×1 curve). So this amplifier has −5.1 mV of its own offset, against +32.6 mV on channel
    2, and the digitizer 1 count.
  - So the zero-offset code stays near 0x1FFF: 8112 to 8205 at ×1 and 8106 to 8183 at ×5.
  - **The step from 0x1FFF to 0x2000 is 1.9 plain steps.** Read at the gain of 2 mV/div through ÷10, ground
    level on the BNC, 16 codes round the carry, 6 passes up and down (`ocarry.py`): −1.87 counts, against
    −0.98 for the mean of the 14 other steps (sd 0.16). So the top bit weighs about 0.9 step
    (56 µV) too much. The zero of this channel lies at that carry.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2D66 | −0.02 | ÷100, 164.6 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2DDC | +0.02 | ÷10, 162.9 at 0x2800 | 160.7 at 0x20CD | +0.04 | 8127 | −0.3947 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2E1C | −0.02 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | −0.01 | 8122 | −0.1979 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x253F | −0.02 | ÷10, 162.4 at 0x3FFF | 160.3 at 0x2333 | 0.00 | 8118 | −0.0986 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x19F1 | −0.03 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | −0.03 | 8149 | −0.0394 |
  | 100 mV | ÷10, ×1 | 3151.2 | 0x2DE8 | 0.00 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | +0.02 | 8118 | −0.1946 |
  | 200 mV | ÷10, ×1 | 1575.6 | 0x2511 | −0.02 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | −0.01 | 8113 | −0.0971 |
  | 500 mV | ÷10, ×1 | 630.2 | 0x19C4 | +0.01 | ÷1, 157.9 at 0x2800 | 64.0 at 0x3FFF | +0.07 | 8161 | −0.0394 |
  | 1 V | ÷100, ×1 | 3109.4 | 0x2DB8 | −0.05 | ÷10, 158.1 at 0x2FFF | 32.2 at 0x3FFF | +0.78 | 8119 | −0.1931 |
  | 2 V | ÷100, ×1 | 1554.7 | 0x24EA | 0.00 | ÷10, 157.9 at 0x3FFF | 16.0 at 0x3FFF | +0.30 | 8121 | −0.0963 |
  | 5 V | ÷100, ×1 | 621.9 | 0x199B | +0.01 | ÷1, 155.8 at 0x2800 | 6.4 at 0x3FFF | −0.02 | 8157 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.9 | 0x1078 | +0.02 | ÷1, 155.8 at 0x2FFF | 3.2 at 0x3FFF | −0.47 | 8223 | −0.0193 |

  - "Check in the setting": 5 mV to 200 mV/div within 0.04 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.25 counts at most.
  - 2 mV/div has no check in the setting, as on channel 2 (noise, below).
  - Against channel 2 the codes differ by −241 to +154. One code is about 0.03 % of gain, so the two inputs
    are up to 7 % apart at one code.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2D66 | – | 0x2333: 163.00, +0.11 | 0x3FFF: 164.80, +0.09 |
  | 5 mV | 0x2DDC | 0x20CD: 160.69, +0.04 | 0x2800: 162.84, 0.00 | – |
  | 10 mV | 0x2E1C | 0x2199: 159.81, −0.05 | 0x2FFF: 162.68, −0.05 | – |
  | 20 mV | 0x253F | 0x2333: 160.28, −0.03 | 0x3FFF: 162.38, −0.06 | – |
  | 50 mV | 0x19F1 | 0x2800: 160.28, −0.05 | – | – |
  | 100 mV | 0x2DE8 | 0x2199: 157.42, −0.02 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x2511 | 0x2333: 157.83, −0.03 | 0x3FFF: 159.93, −0.04 | – |
  | 500 mV | 0x19C4 | 0x2800: 157.90, −0.01 | – | – |
  | 1 V | 0x2DB8 | 0x2199: 155.17, −0.12 | 0x2FFF: 158.00, −0.09 | – |
  | 2 V | 0x24EA | 0x2333: 155.75, −0.02 | 0x3FFF: 157.81, −0.04 | – |
  | 5 V | 0x199B | 0x2800: 155.82, 0.00 | – | – |
  | 10 V | 0x1078 | 0x2FFF: 155.75, +0.01 | – | – |

  - All 20 readings: −0.12 to +0.11 %, mean −0.02 %, rms 0.06 % (channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: 0x20CD +0.04, 0x2199 −0.06, 0x2333 +0.01, 0x2800 −0.01, 0x2FFF −0.04, 0x3FFF −0.01.
  - Mean by attenuator: ÷1 −0.03 (11), ÷10 −0.02 (8), ÷100 +0.09 (1).
  - The code of 1 V/div reads 0.09 and 0.12 % low and the code of 2 mV/div 0.09 and 0.11 % high: about 3 gain
    codes each. They were not tuned again. The other ten settings are within 0.06 %.
  - **÷1 against ÷10 at one gain code:** 7 settings have both readings. Here the ÷1 reading is +0.01 % from the
    ÷10 reading on average (−0.03 to +0.03). On channel 2 it is −0.05 % on average, and under it in all seven.
    - The CAL levels are the same table in both tests, and the hybrid sees the same step in both readings. So
      the gap of channel 2 is not in the levels. It is in the ÷10 factor of channel 2: the closure readings
      there want 9.848, the tiles gave 9.8530 and the check without tiles 9.850 [inferred].
    - So that factor is good to 0.05 %, not 0.02 %. The codes of channel 2 that were tuned through another
      attenuator position carry it. That is inside the 0.1 % stated in §11.14.
    - Channel 4 has the gap with the other sign (+0.05 %). So the curve of the ADCs of an input can be the
      cause as well as its ÷10 factor (§11.16).
- **2 mV/div through ÷1 cannot be read with the 10 mV level [measured]:** the record touches the end of the
  scale, as on channel 2.
  - Ground level on the BNC, ÷1, ×5, gain 0x2D66 (16,000 counts per volt): 4.6 counts rms (0.29 mV). Single
    peaks reach −42 to +77 counts from the mean in a record of 20,000 samples.
    - Lines at 12.000 MHz and 40.0 MHz of 2.2 counts each (0.14 mV), at 20 and 24 MHz of 1.0 and at 8 MHz of
      0.7.
  - Through ÷10: 3.0 counts rms, peaks of 13 counts, and the lines are gone (40 MHz: 0.4 counts). So the
    lines and the peaks come in on the cable, as in §11.14.
  - The step of 162 counts and these peaks do not fit into the 254 counts of the scale.
  - **The first closure run stopped at this combination.** A record that touches the end of the scale counts
    as off, and the mean of a record moves by a count or two from one record to the next there. So the
    centring routine got readings that contradicted each other, and gave up.
    - Now it forgets what it had and reads again, up to three times. The closure test notes a combination
      that it cannot centre and goes on to the next one.
  - The offset DAC is in order in this setting (`oscan.py`, `orelax.py`, `odrive.py`):
    - The level follows the code by −1.0 count per step.
    - After a jump of the code the first record, 0.12 s later, has the final level within 1 count. That holds
      for jumps from far off the scale at either end too.
    - After 0.4 s of the 1 V square wave in this setting (60 times the scale) the ground level is 3 counts low
      at 0.12 s and within 1 count after 0.6 s.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | +0.15 | +0.08 | +0.09 | +0.06 | +0.04 | +0.04 | +0.06 | +0.03 |
  | 20 mV/div: ÷1, level 0x2333 | +0.28 | +0.14 | +0.11 | +0.08 | +0.05 | +0.05 | +0.03 | +0.03 |

  - Mean over the plateau from 5 µs on: +0.06 % and +0.06 %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has no slow tail.** Channel 2 is 0.5 % short from 5 to 20 µs after the edge (§11.14).
  - Both positions show a small excess right after the edge instead: +0.15 and +0.28 % from 5 to 20 µs.
    Channel 2 through ÷1 has +0.03 % there with the same source. So the excess is in this channel [inferred].
- **How exact [inferred]:** as in §11.14. About 0.1 % against the CAL level of 1.000 V (0.12 % at 2 mV and
  1 V/div), and about 0.3 % in volts.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 3 at 200 mV/div: front end 2 = 0x107E00, gain 0x2511, offset 0x22F1 (0 V at −2.5
  divisions). Record 2 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 2 reads −85
  to 83.
  - Channel 2 is as §11.14 left it (front end 1 = 0x407E00, gain 0x251F, offset 0x2593, its trims). Its BNC
    is open now. Front ends 0 and 3 are untouched (0x107E00, 0x407600).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame2.json`, `closure_frame2.json`,
  `sqcheck_frame2*.json`, `ocarry_frame2.json` and the logs of the runs.
  - Changed: `Cal.centre()` in `gcal.py` and the loop of `closure.py`, as said above.
  - New tests: `oscan.py` (level and noise against the offset code at 2 mV/div), `orelax.py` (level after a
    jump of the offset DAC), `odrive.py` (level after an overdrive), `ocarry.py` (steps of the offset DAC
    round 0x2000).
- **Open:**
  - Done since: the channel 4 input (§11.16) and the channel 1 input (§11.17).
  - The carry of the offset DAC on channel 2 (channel 4: a plain step, §11.16; channel 1: 1.48 steps,
    §11.17), and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step). By
    §11.16 it is the size of the step. Record 1, with trims found on 160 counts, has 0.02 to 0.03 % there
    (§11.17). Such trims for this record are [open].
  - The excess of 0.15 to 0.28 % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.848 and
    97.17), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.

### 11.16 Gain calibration with the CAL signal: the channel 4 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 4 BNC: front end 3, record channel 4
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for channels 2 and 3 (§11.14, §11.15).
  - The instrument had been on for 3.5 hours.
  - The run has two parts. The first (`fecal.py 3`) stopped after 19 minutes in its last stage, at the check
    of 2 mV/div (below). The second (`fecal.py 3 --reuse --curves`, 22 minutes, no errors) took the trims and
    the gain curves of the first, measured the attenuators again and found the codes.
- **The result against the other two inputs [measured]:**

  | | Channel 4 input | Channel 3 input (§11.15) | Channel 2 input (§11.14) |
  |---|---|---|---|
  | ÷10 | 9.8519 | 9.8477 | 9.8530 |
  | ÷100 against ÷10 | 9.8526 | 9.8673 | 9.8499 |
  | ÷100 | 97.07 | 97.17 | 97.05 |
  | Gain step ×2 | 2.025 | 2.039 | 1.984 |
  | Gain step ×5 | 5.262 | 5.291 | 5.125 |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.88 to 119.16 | 8.68 to 119.33 | 8.15 to 117.39 |
  | Offset DAC, µV per step at the hybrid input | −62.4 | −61.8 | −61.9 |
  | Offset of the amplifier, mV | −39.5 | −5.1 | +32.6 |
  | Offset code for 0 V on 0 counts, ×1 | 7543 to 7594 | 8112 to 8205 | 8754 to 9127 |

  - The three ÷10 factors lie within 0.05 % and the three ÷100 factors within 0.12 %.
  - The hybrids differ by up to 10 % at one gain code (20 % with channel 1, §11.17), and their offsets
    span 72 mV. So each input needs its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 4)**, ÷1, ×1, gain 0x1000, a step of 166 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 166.60 | 165.75 | 166.68 | 164.93 | 1.76 (1.1 %) |
  | Gain code found | 0x1F7 | 0x205 | 0x1F5 | 0x214 | |
  | Offset code found | 0x203 | 0x210 | 0x209 | 0x1E4 | |
  | Step with these codes | 166.02 | 165.99 | 166.02 | 166.00 | 0.03 (0.02 %) |

  - The middle of the step: 2.68 counts apart before, 0.05 after. Three passes, as for the other records.
  - In the settings from 10 mV to 200 mV/div the four are 0.11 to 0.12 % apart, as on record 2. ADC a reads
    0.06 % under the mean there, b 0.05 % and c 0.02 % over it, d −0.01 %: the same in all five settings.
- **The four ADCs against the size of the step [measured]** (`adcstep.py`). The same reading with steps of
  136 to 184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the
  four, in %:

  | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
  |---|---|---|---|---|---|---|---|---|
  | ADC a | −0.25 | −0.25 | −0.16 | −0.06 | 0.00 | +0.02 | +0.02 | −0.02 |
  | b | +0.04 | +0.10 | +0.10 | +0.05 | −0.01 | −0.02 | −0.06 | −0.07 |
  | c | +0.22 | +0.17 | +0.09 | +0.02 | 0.00 | −0.01 | 0.00 | +0.04 |
  | d | −0.01 | −0.01 | −0.02 | −0.01 | 0.00 | +0.01 | +0.04 | +0.06 |
  | Spread | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |
  | Spread at 100 mV/div | 0.47 | 0.42 | 0.25 | 0.10 | 0.02 | 0.06 | 0.10 | 0.12 |

  - **The trims make the four ADCs equal on the step that they were found on (166 counts), and only there.**
    At 160 counts, the size of the steps in the settings, they are 0.12 % apart, and at 136 counts 0.47 %.
  - It is not a matter of gain. The last row is the same test in the 100 mV/div setting (÷10, gain 0x2D9C):
    all figures agree within 0.01 %. Steps read two or three times agree within 0.01 %.
  - So each ADC has its own curve over the scale. ADC a reads 0.34 counts less than the mean on a step of
    136 counts (levels of ±68) and the same as the mean at 166 (±83).
    - A third of a count is what the non-linearity of an 8-bit converter may be. Gain and offset trims
      cannot take it out, and nothing is wrong [inferred].
  - This answers the open point of §11.15. Record 2 was trimmed on 152 counts and has 0.1 % at 156 to 163
    counts. Record 3 was trimmed on 157 counts, inside the range of its settings, and has 0.02 to 0.04 %
    there [inferred for records 2 and 3; they were not put through this test].
  - The mean of the four ADCs has a curve of its own as well, which this test cannot show. A tenth of a
    count on a step of 160 is 0.06 %. About that is the floor of every figure of this method [inferred].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured twice (first and second
  part of the run). The second is the one in use.

  | Ratio | Mean | The 8 runs | Scatter (sd) | First measurement | Its scatter |
  |---|---|---|---|---|---|
  | ÷10 against ÷1 | **9.8519** | 9.8448 to 9.8582 | 0.057 % | 9.8531 | 0.055 % |
  | ÷100 against ÷10 | **9.8526** | 9.8443 to 9.8634 | 0.067 % | 9.8537 | 0.070 % |

  - ÷100 = **97.07** (first measurement: 97.09).
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x0EA7 with
    level 0x3333 (9.8510) and gain 0x2730 with 0x2333 (9.8527) for ÷10; gain 0x2701 with 0x3FFF at ×1
    (9.8579) and gain 0x182D with 0x3333 at ×5 (9.8474) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  |---|---|---|---|---|---|---|---|---|
  | ÷10 against ÷1, first | 9.8591 | 9.8525 | 9.8484 | 9.8477 | 9.8460 | 9.8579 | 9.8595 | 9.8540 |
  | ÷10 against ÷1, second | 9.8581 | 9.8534 | 9.8464 | 9.8462 | 9.8448 | 9.8582 | 9.8572 | 9.8506 |
  | ÷100 against ÷10, first | 9.8481 | 9.8634 | 9.8604 | 9.8527 | 9.8457 | 9.8451 | 9.8556 | 9.8586 |
  | ÷100 against ÷10, second | 9.8535 | 9.8594 | 9.8634 | 9.8551 | 9.8443 | 9.8516 | 9.8478 | 9.8460 |

  - **The ÷10 runs come back place by place:** the second measurement repeats the first within 0.035 %
    (sd of the differences 0.014 %), while the 8 places are 0.14 % apart. So that scatter is not noise. It
    belongs to the levels that a run touches: the curve of the ADCs again [inferred].
    - So the mean of 8 runs is not better than about 0.05 %. §11.14 and §11.15 took the scatter for noise and
      stated 0.02 to 0.025 %.
  - The ÷100 against ÷10 runs do not come back so well: differences up to 0.13 % (sd 0.068 %), about as
    much as the runs of one measurement differ. Why they scatter more than the ÷10 runs is [open].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against channel 2, % | Against channel 3, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|---|
  | 0x0000 | 8.88 | +8.9 | +2.3 | 17.98 | 46.65 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7575 |
  | 0x0400 | 8.86 | +8.7 | +2.0 | 17.98 | 46.66 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7578 |
  | 0x0800 | 8.87 | +8.7 | +2.1 | 18.00 | 46.72 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7577 |
  | 0x0C00 | 9.01 | +8.1 | +2.9 | 18.23 | 47.36 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7573 |
  | 0x1000 | 10.38 | +5.7 | +9.2 | 21.01 | 54.56 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7594 |
  | 0x1400 | 14.41 | +4.4 | +10.4 | 29.15 | 75.77 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7583 |
  | 0x1800 | 18.72 | +5.9 | +8.3 | 37.92 | 98.67 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7553 |
  | 0x1C00 | 26.38 | +5.1 | +8.7 | 53.18 | 138.62 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7578 |
  | 0x2000 | 34.09 | +5.7 | +5.5 | 69.03 | 179.89 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7568 |
  | 0x2400 | 47.36 | +6.0 | +5.9 | 96.17 | 250.03 | ÷10 | 7557 |
  | 0x2800 | 62.73 | +5.4 | +3.1 | 127.18 | 330.58 | ÷10 | 7543 |
  | 0x2C00 | 86.62 | +8.0 | +3.6 | 175.35 | 455.16 | ÷10 | 7557 |
  | 0x3000 | 112.29 | +4.0 | +0.8 | 227.31 | 590.46 | ÷10 | 7564 |
  | 0x3400 | 118.70 | +1.9 | +0.1 | 240.15 | 623.10 | ÷10 | 7565 |
  | 0x3800 | 119.17 | +1.6 | −0.1 | 241.22 | 627.40 | ÷10 | 7566 |
  | 0x3C00 | 119.26 | +1.6 | −0.1 | 241.22 | 627.22 | ÷10 | 7566 |
  | 0x3FFF | 119.16 | +1.5 | −0.1 | 241.29 | 626.33 | ÷10 | 7566 |

  - ×1 runs from 284 to 3816 counts per volt, a factor of 13.5 (channel 2: 14.4, channel 3: 13.7). The DAC
    acts between 0x0C00 and 0x3400 here too.
  - **×2 = 2.025** (2.016 to 2.031) and **×5 = 5.262** (5.249 to 5.279), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within 0.32 %.
  - Against channel 2 the ×1 curve runs from +1.5 % (code 0x3FFF) to +8.9 % (0x0000), against channel 3
    from −0.1 % (0x3FFF) to +10.4 % (0x1400). The three hybrids agree within 2 % from 0x3400 up and
    differ most in the middle of the range.
- **The offset DAC [measured]:** −62.4 µV per step at the input of the hybrid (−62.6 to −62.3 over the gain codes;
  ×2 −62.2, ×5 −61.8). Channels 2 and 3 have −61.9 and −61.8.
  - With the offset DAC at 0x1FFF the level is 0.2 counts − 39.5 mV × the hybrid sensitivity (within 2.7
    counts over the ×1 curve). So this amplifier has −39.5 mV of its own offset.
  - So the zero-offset code is far from 0x1FFF here: 7543 to 7594 at ×1 and 7541 to 7606 at ×5, about
    623 steps under it.
  - **The step from 0x1FFF to 0x2000 is a plain step on this channel:** −0.106 counts, against −0.114 for the
    mean of the 14 other steps (sd 0.012). That is 0.93 of a plain step.
    - Read at ÷10, ×5, gain 0x1000 (1,746 counts per volt), ground level on the BNC, 16 codes round the
      carry, 32 passes up and down (`ocarry.py 3 1000 32`).
    - The gain of 2 mV/div cannot be used for it here: with the zero 623 steps away, the codes round 0x2000
      put the level off the scale.
    - So the heavy top bit of §11.15 (1.9 steps) belongs to the offset DAC of channel 3, not to the type.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2D23 | −0.01 | ÷100, 164.8 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x2DA8 | 0.00 | ÷10, 162.8 at 0x2800 | – | – | – | – |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x2DD1 | 0.00 | ÷10, 162.7 at 0x2FFF | 159.9 at 0x2199 | +0.03 | 7563 | −0.1999 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x24A3 | 0.00 | ÷10, 162.4 at 0x3FFF | 160.4 at 0x2333 | +0.04 | 7553 | −0.1000 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x18DC | −0.01 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | −0.01 | 7556 | −0.0399 |
  | 100 mV | ÷10, ×1 | 3152.6 | 0x2D9C | 0.00 | ÷10, 160.3 at 0x2FFF | 160.3 at 0x2FFF | +0.04 | 7560 | −0.1973 |
  | 200 mV | ÷10, ×1 | 1576.3 | 0x2475 | 0.00 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | +0.02 | 7553 | −0.0989 |
  | 500 mV | ÷10, ×1 | 630.5 | 0x18AE | +0.01 | ÷1, 158.0 at 0x2800 | 63.9 at 0x3FFF | −0.15 | 7563 | −0.0397 |
  | 1 V | ÷100, ×1 | 3106.1 | 0x2D6A | +0.02 | ÷10, 158.0 at 0x2FFF | 32.2 at 0x3FFF | +0.53 | 7559 | −0.1950 |
  | 2 V | ÷100, ×1 | 1553.1 | 0x2447 | 0.00 | ÷10, 157.6 at 0x3FFF | 16.2 at 0x3FFF | +1.05 | 7551 | −0.0972 |
  | 5 V | ÷100, ×1 | 621.2 | 0x187F | 0.00 | ÷1, 155.6 at 0x2800 | 6.5 at 0x3FFF | +1.00 | 7556 | −0.0387 |
  | 10 V | ÷100, ×1 | 310.6 | 0x0EF0 | +0.01 | ÷1, 155.6 at 0x2FFF | 3.2 at 0x3FFF | +0.51 | 7598 | −0.0193 |

  - "Check in the setting": 10 mV to 200 mV/div within 0.04 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.17 counts at most.
  - 2 mV and 5 mV/div got no check in the setting in this run (noise, below). The closure test read 5 mV/div
    in the setting: +0.03 %.
  - The codes are 168 to 301 under those of channel 2 and 52 to 392 under those of channel 3.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2D23 | – | 0x2333: 162.72, −0.01 | 0x3FFF: 164.60, −0.14 |
  | 5 mV | 0x2DA8 | 0x20CD: 160.68, +0.03 | 0x2800: 162.75, −0.01 | – |
  | 10 mV | 0x2DD1 | 0x2199: 159.92, +0.02 | 0x2FFF: 162.67, −0.01 | – |
  | 20 mV | 0x24A3 | 0x2333: 160.39, +0.04 | 0x3FFF: 162.38, −0.01 | – |
  | 50 mV | 0x18DC | 0x2800: 160.33, −0.01 | – | – |
  | 100 mV | 0x2D9C | 0x2199: 157.59, +0.05 | 0x2FFF: 160.24, −0.02 | – |
  | 200 mV | 0x2475 | 0x2333: 158.03, +0.05 | 0x3FFF: 159.99, 0.00 | – |
  | 500 mV | 0x18AE | 0x2800: 157.98, 0.00 | – | – |
  | 1 V | 0x2D6A | 0x2199: 155.31, +0.07 | 0x2FFF: 157.95, +0.03 | – |
  | 2 V | 0x2447 | 0x2333: 155.68, +0.03 | 0x3FFF: 157.62, −0.01 | – |
  | 5 V | 0x187F | 0x2800: 155.64, −0.01 | – | – |
  | 10 V | 0x0EF0 | 0x2FFF: 155.56, −0.01 | – | – |

  - All 20 readings: −0.14 to +0.07 %, mean 0.00 %, rms 0.04 % (channel 3: −0.12 to +0.11 %, rms 0.06 %;
    channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: 0x20CD +0.03, 0x2199 +0.05, 0x2333 +0.03, 0x2800 −0.01, 0x2FFF 0.00, 0x3FFF −0.04.
  - Mean by attenuator: ÷1 +0.02 (11), ÷10 −0.01 (8), ÷100 −0.14 (1).
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the three inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 2 | −0.055 | −0.07 to −0.03 | 9.8530 | 9.8477 |
  | Channel 3 | +0.007 | −0.03 to +0.03 | 9.8477 | 9.8484 |
  | Channel 4 | +0.047 | +0.03 to +0.07 | 9.8519 | 9.8565 |

  - "÷10 by the pairs": the factor that would bring the two readings together.
  - The mean of the three inputs is 0.00 %. So the CAL levels, which all three share, are not the cause.
  - On channels 2 and 4 all seven pairs have one sign, and the two signs are opposite. So the gap belongs to
    the input: to its ÷10 factor by the tiles, or to its ADCs, which read the two steps of a pair at
    different levels.
    - §11.15 put the gap of channel 2 into its ÷10 factor. That stays possible. The curve of the ADCs
      explains a gap of this size as well, and the test above shows that it is there [inferred].
  - So the ÷10 factors are good to about 0.05 %. They and the codes were left as they are.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 3`). The code 0x2D23, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

  | Through | The 12 readings | Mean | sd |
  |---|---|---|---|
  | ÷10, level 0x2333 | −0.09 0.00 +0.09 −0.16, −0.08 +0.07 +0.01 +0.08, −0.02 −0.01 −0.05 −0.04 | −0.02 | 0.07 |
  | ÷100, level 0x3FFF | −0.20 −0.02 −0.13 −0.05, −0.05 −0.18 −0.20 −0.15, −0.09 −0.06 −0.19 −0.11 | −0.12 | 0.07 |

  - There is no trend over the 30 s after a change of the path. So one reading scatters by 0.07 % (sd)
    at this gain: 0.12 counts on a step of 163.
  - The tuning of this code ended on one reading through ÷100, −0.01 %. The closure test read −0.14 %. Both
    are single readings of this scatter.
  - **Between the two paths lie 0.10 %**, more than the scatter leaves (0.03 % for the difference of the
    two means). The code is right through ÷10 and 0.12 % low through ÷100.
    - Channels 2 and 3 have −0.06 and −0.03 % there in the closure test, one reading each.
    - So the ÷100 factor is good to about 0.1 %. The code was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 3`), ground level on the BNC:

  | Gain of | Through | rms, counts | rms at the hybrid, mV | Peaks from the mean, counts | Largest lines, counts |
  |---|---|---|---|---|---|
  | 2 mV/div (×5, 0x2D23) | ÷1 | 4.76 | 0.30 | −110 to +105 | 12.0 MHz 2.4, 40.0 MHz 2.1, 24.0 MHz 1.5, 8.0 MHz 1.2 |
  |  | ÷10 | 3.00 | 0.19 | −14 to +16 | 17 kHz 0.4, 40.0 MHz 0.3 |
  | 5 mV/div (×2, 0x2DA8) | ÷1 | 2.23 | 0.35 | −41 to +46 | 40.0 MHz 1.1, 12.0 MHz 1.0 |
  |  | ÷10 | 1.57 | 0.24 | −7 to +7 | 50.0 MHz 0.2, 25.0 MHz 0.2 |

  - Peaks: the largest single samples in 8 records of 20,000 samples. Lines: the largest in the spectrum of
    one record of 65,536 samples.
  - Through ÷1 the rms and the lines are those of channel 3 (4.6 counts rms at 2 mV/div).
  - The peaks are rare single samples. At 2 mV/div the record of 65,536 samples had −47 to +58 counts and
    the 8 records together −110 to +105 (channel 3: −42 to +77 in one record of 20,000 samples). So no
    difference between the two inputs shows in this.
  - Through ÷10 the lines and the peaks are gone. So they come in on the cable, as on the other inputs.
  - At 5 mV/div the step of 160 counts and peaks of 46 just fill the 254 counts of the scale. So it is a
    matter of chance whether a record touches the end. The check in the calibration run got no reading, the
    closure test got one.
  - **The first run stopped at the check of 2 mV/div.** The centring routine could not hold the level
    (`centre: stuck`), as in the first closure run of §11.15, and the run ended there.
    - Now the routine raises `gcal.Stuck`, and `Cal.stepm` takes that as a reading off the scale. After three
      attempts the setting goes without a check.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | +0.22 | +0.09 | +0.08 | +0.06 | +0.05 | +0.05 | +0.05 | +0.02 |
  | 20 mV/div: ÷1, level 0x2333 | +0.13 | +0.10 | +0.10 | +0.06 | +0.06 | +0.04 | +0.04 | +0.02 |

  - Mean over the plateau from 5 µs on: +0.06 % and +0.05 %. So the steady levels stand for the square wave
    on this input too.
  - This ÷10 path has no slow tail either. Both positions show a small excess right after the edge, as on
    channel 3: +0.22 and +0.13 % from 5 to 20 µs.
- **How exact [inferred]:** about 0.1 % against the CAL level of 1.000 V from 5 mV to 500 mV/div. About
  0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 % in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 4 at 200 mV/div: front end 3 = 0x407E00, gain 0x2475, offset 0x20A8 (0 V at −2.5
  divisions). Record 4 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 4 reads −85
  to 85.
  - Channels 2 and 3 are as §11.14 and §11.15 left them, with their BNCs open. Front end 0 is untouched
    (0x107E00).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame3.json` (first part:
  `cal_frame3_run1.json`), `closure_frame3.json`, `sqcheck_frame3*.json`, `ocarry_frame3.json`,
  `noise_frame3.json`, `adcstep_frame3*.json`, `rep_frame3_0.002.json` and the logs of the runs.
  - Changed: `gcal.py` (`Stuck`; `Cal.stepm` as said above; new `Cal.look` for the noise of a record and
    `Cal.leave` for the state left), `oscan.py` (uses them).
  - New tests: `noise.py <frame>`, `adcstep.py <frame> [V/div]`, `rep.py <frame> [V/div]`.
- **Open:**
  - Done since: the channel 1 input, with the trims found on a step of 160 counts (§11.17). Its four ADCs
    are 0.02 to 0.03 % apart in the settings.
  - The same trims for records 2, 3 and 4, and `adcstep.py` on records 2 and 3 (each needs the cable on its
    BNC again).
  - The 0.10 % between the ÷10 and the ÷100 reading at the gain of 2 mV/div. Channel 1 does not have it
    (§11.17).
  - The carry of the offset DAC at 0x2000 on channel 2 (channel 1: 1.48 steps, §11.17), and the other
    carries.
  - The excess of 0.13 to 0.22 % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.852 and
    97.07), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.

### 11.17 Gain calibration with the CAL signal: the channel 1 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 1 BNC: front end 0, record channel 1
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for the other three inputs (§11.14 to
    §11.16).
  - The instrument had been on for about 5 hours. One run (`fecal.py 0 --trim160`), 25 minutes, no errors and no
    stop.
  - **New: the ADC trims are found on a step of 160 counts** (`--trim160`), the size of the steps in the
    settings. By §11.16 the trims make the four ADCs equal only on the size of step that they are found on.
  - This is the last of the four inputs. All four have gain codes now (table below).
- **The result against the other three inputs [measured]:**

  | | Channel 1 input | Channel 4 (§11.16) | Channel 3 (§11.15) | Channel 2 (§11.14) |
  |---|---|---|---|---|
  | ÷10 | 9.8595 | 9.8519 | 9.8477 | 9.8530 |
  | ÷100 against ÷10 | 9.8567 | 9.8526 | 9.8673 | 9.8499 |
  | ÷100 | 97.18 | 97.07 | 97.17 | 97.05 |
  | Gain step ×2 | 2.016 | 2.025 | 2.039 | 1.984 |
  | Gain step ×5 | 5.114 | 5.262 | 5.291 | 5.125 |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | 8.49 to 117.76 | 8.88 to 119.16 | 8.68 to 119.33 | 8.15 to 117.39 |
  | Offset DAC, µV per step at the hybrid input | −62.5 | −62.4 | −61.8 | −61.9 |
  | Offset of the amplifier, mV | −24.0 | −39.5 | −5.1 | +32.6 |
  | Offset code for 0 V on 0 counts, ×1 | 7803 to 8034 | 7543 to 7594 | 8112 to 8205 | 8754 to 9127 |
  | Offset DAC: the step into 0x2000, in plain steps | 1.48 | 0.93 | 1.9 | – |
  | ADC trims found on a step of, counts | 160 | 166 | 152 | 157 |
  | The four ADCs in the settings to 200 mV/div, % apart | 0.02 to 0.03 | 0.11 to 0.12 | 0.08 to 0.13 | 0.02 to 0.04 |

  - The four ÷10 factors lie within 0.12 % and the four ÷100 factors within 0.14 %. This input has the
    largest of both.
  - Two hybrids differ by up to 20 % at one gain code (below), and the offsets of the four amplifiers span
    72 mV. So each input needs its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 1)**, ÷1, ×1, gain 0x1000, a step of 160 counts [measured]:

  | | ADC a | b | c | d | Spread |
  |---|---|---|---|---|---|
  | Step, all trims 0x200 | 160.01 | 159.76 | 159.69 | 160.19 | 0.49 (0.3 %) |
  | Gain code found | 0x1FF | 0x203 | 0x204 | 0x1FC | |
  | Offset code found | 0x20D | 0x1FF | 0x200 | 0x1F5 | |
  | Step with these codes | 159.87 | 159.90 | 159.91 | 159.92 | 0.05 (0.03 %) |

  - The middle of the step: 1.55 counts apart before, 0.03 after. Three passes, as for the other records.
  - The amplitude code 0x2E0B gives the step of 160 counts. The plain run would have used 0x2E1A, a step
    of 160.65 counts: the gain of this hybrid at 0x1000 puts it there. So on this input the option changed
    little. On channels 2, 3 and 4 the plain step was 157, 152 and 166 counts.
  - **In the settings from 5 mV to 200 mV/div the four are 0.02 to 0.03 % apart**, against 0.1 % on records
    2 and 4. No ADC is more than 0.02 % from the mean of the four there.
- **The four ADCs against the size of the step [measured]** (`adcstep.py 0`), as in §11.16: steps of 136 to
  184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the four,
  in %:

  | Step, counts | 136 | 144 | 152 | 160 | 166 | 168 | 176 | 184 |
  |---|---|---|---|---|---|---|---|---|
  | ADC a | +0.06 | −0.02 | −0.03 | −0.02 | +0.02 | +0.04 | +0.07 | +0.06 |
  | b | +0.15 | +0.08 | +0.01 | 0.00 | 0.00 | +0.01 | +0.07 | +0.16 |
  | c | −0.09 | −0.09 | −0.03 | +0.01 | +0.01 | 0.00 | 0.00 | +0.04 |
  | d | −0.12 | +0.03 | +0.06 | +0.01 | −0.03 | −0.05 | −0.15 | −0.26 |
  | Spread | 0.27 | 0.17 | 0.10 | 0.03 | 0.06 | 0.08 | 0.22 | 0.43 |
  | Spread at 100 mV/div | 0.26 | 0.16 | 0.09 | 0.02 | 0.06 | 0.09 | 0.23 | 0.43 |
  | Spread on record 4 (§11.16) | 0.47 | 0.42 | 0.26 | 0.12 | 0.01 | 0.05 | 0.10 | 0.12 |

  - **The four are closest at 160 counts, the step of the trims:** 0.03 % apart there, 0.27 % at 136 counts
    and 0.43 % at 184. Record 4, trimmed on 166 counts, has its least at 166 (last row). So the place of
    the least follows the step of the trims, as §11.16 inferred.
  - The row "at 100 mV/div" is the same test in that setting (÷10, gain 0x2FEC): all figures agree within
    0.01 %. Steps read two or three times agree within 0.01 %.
  - The curves of the single ADCs show here too: on a step of 184 counts (levels of ±92) ADC d reads 0.49
    counts less than the mean and b 0.30 counts more.
  - So the steps that the calibration reads, 155 to 165 counts, are the same on the four ADCs within
    0.03 %. A signal of another size still meets the curves: up to 0.8 counts between two ADCs on the
    steps tried. A table for each ADC could take that out [open].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured once.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **9.8595** | 9.8529 to 9.8635 | 0.041 % |
  | ÷100 against ÷10 | **9.8567** | 9.8515 to 9.8621 | 0.030 % |

  - ÷100 = **97.18**.
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x0DAD with
    level 0x3333 (9.8598) and gain 0x288D with 0x2333 (9.8593) for ÷10; gain 0x285A with 0x3FFF at ×1
    (9.8579) and gain 0x1802 with 0x3333 at ×5 (9.8555) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
  |---|---|---|---|---|---|---|---|---|
  | ÷10 against ÷1 | 9.8619 | 9.8600 | 9.8539 | 9.8633 | 9.8529 | 9.8595 | 9.8614 | 9.8635 |
  | ÷100 against ÷10 | 9.8555 | 9.8571 | 9.8621 | 9.8569 | 9.8586 | 9.8560 | 9.8559 | 9.8515 |

  - By §11.16 the scatter of such runs is not all noise, so the factors are good to about 0.05 % (÷10) and
    0.1 % (÷100), as on the other inputs [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

  | Gain code | ×1 | Against ch 4, % | ch 3, % | ch 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |
  |---|---|---|---|---|---|---|---|---|
  | 0x0000 | 8.49 | −4.4 | −2.2 | +4.1 | 17.12 | 43.37 | ÷1 | 8033 |
  | 0x0400 | 8.49 | −4.3 | −2.3 | +4.1 | 17.12 | 43.38 | ÷1 | 8033 |
  | 0x0800 | 8.52 | −3.9 | −1.9 | +4.4 | 17.19 | 43.56 | ÷1 | 8034 |
  | 0x0C00 | 8.95 | −0.7 | +2.3 | +7.4 | 18.04 | 45.74 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 8019 |
  | 0x1000 | 11.38 | +9.6 | +19.7 | +15.9 | 22.94 | 58.15 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7951 |
  | 0x1400 | 15.09 | +4.7 | +15.7 | +9.4 | 30.43 | 77.20 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7842 |
  | 0x1800 | 19.00 | +1.5 | +10.0 | +7.5 | 38.30 | 97.26 | ×1 ÷1; ×2 ÷1; ×5 ÷10 | 7815 |
  | 0x1C00 | 26.05 | −1.3 | +7.3 | +3.8 | 52.38 | 133.23 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7820 |
  | 0x2000 | 32.66 | −4.2 | +1.1 | +1.2 | 65.80 | 167.15 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7803 |
  | 0x2400 | 43.56 | −8.0 | −2.6 | −2.5 | 88.05 | 223.31 | ×1 ÷1; ×2 ÷10; ×5 ÷10 | 7818 |
  | 0x2800 | 57.36 | −8.6 | −5.7 | −3.6 | 115.74 | 293.60 | ÷10 | 7823 |
  | 0x2C00 | 72.89 | −15.9 | −12.8 | −9.1 | 147.16 | 373.03 | ÷10 | 7825 |
  | 0x3000 | 99.34 | −11.5 | −10.8 | −8.0 | 199.77 | 507.53 | ÷10 | 7830 |
  | 0x3400 | 115.07 | −3.1 | −3.0 | −1.2 | 231.88 | 587.73 | ÷10 | 7827 |
  | 0x3800 | 117.53 | −1.4 | −1.4 | +0.2 | 236.90 | 601.27 | ÷10 | 7826 |
  | 0x3C00 | 117.80 | −1.2 | −1.3 | +0.4 | 237.34 | 601.38 | ÷10 | 7826 |
  | 0x3FFF | 117.76 | −1.2 | −1.3 | +0.3 | 237.30 | 602.34 | ÷10 | 7827 |

  - ×1 runs from 272 to 3770 counts per volt, a factor of 13.9 (channel 2: 14.4, channel 3: 13.7, channel 4:
    13.5). The DAC acts between 0x0C00 and 0x3400 here too.
  - **×2 = 2.016** (2.011 to 2.021) and **×5 = 5.114** (5.105 to 5.127), the same at all 17 codes.
  - The seven top points of ×1, taken through ÷1 as well, agree within 0.45 %. The largest is at 0x3000,
    where the ÷1 reading is a step of 174 counts under 34 counts of noise peak to peak. The others
    agree within 0.21 %. The table has the ÷10 readings.
  - Against channel 4 the ×1 curve runs from −15.9 % (code 0x2C00) to +9.6 % (0x1000), against channel 3
    from −12.8 % (0x2C00) to +19.7 % (0x1000), against channel 2 from −9.1 % (0x2C00) to +15.9 %
    (0x1000).
    - **So two hybrids differ by up to 20 % at one gain code.** §11.16 had 10 % from three inputs.
    - This hybrid is the highest of the four from 0x1000 to 0x1800 and the lowest from 0x2400 to 0x3400. The
      four agree within 2 % from 0x3800 up.
- **The offset DAC [measured]:** −62.5 µV per step at the input of the hybrid (−63.1 to −62.3 over the gain codes;
  ×2 −62.4, ×5 −61.9). Channels 2, 3 and 4 have −61.9, −61.8 and −62.4.
  - With the offset DAC at 0x1FFF the level is 2.2 counts − 24.0 mV × the hybrid sensitivity (within 2.4
    counts over the ×1 curve). So this amplifier has −24.0 mV of its own offset.
  - The zero-offset code is 7803 to 8034 at ×1 and 7757 to 7919 at ×5: 157 to 434 steps under 0x1FFF.
  - **The step from 0x1FFF to 0x2000 is 1.48 plain steps on this channel:** −0.285 counts, against −0.192
    for the mean of the 14 other steps (sd 0.018).
    - Read at ÷10, ×5, gain 0x1800 (3,112 counts per volt), ground level on the BNC, 16 codes round the
      carry, 32 passes up and down (`ocarry.py 0 1800 32`). The levels lie at −82.3 to −85.3 counts
      there.
    - The gain of 2 mV/div cannot be used here either: the zero is about 381 steps away, and a step is 1
      count at that gain.
    - So three offset DACs have three weights of that bit: 1.9 (channel 3), 1.48 (channel 1) and
      0.93 (channel 4) plain steps. Here the excess is 30 µV at the hybrid: 0.5 counts at the gain of
      2 mV/div. Channel 2 is not measured.
- **A gain code for each setting [measured]**, columns as in §11.14:

  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |
  |---|---|---|---|---|---|---|---|---|---|
  | 2 mV | ÷1, ×5 | 16000.0 | 0x2FD4 | −0.05 | ÷100, 164.6 at 0x3FFF | – | – | – | – |
  | 5 mV | ÷1, ×2 | 6400.0 | 0x300A | +0.01 | ÷10, 162.7 at 0x2800 | 160.7 at 0x20CD | +0.04 | 7828 | −0.4001 |
  | 10 mV | ÷1, ×1 | 3200.0 | 0x3023 | −0.07 | ÷10, 162.4 at 0x2FFF | 159.8 at 0x2199 | −0.05 | 7829 | −0.2005 |
  | 20 mV | ÷1, ×1 | 1600.0 | 0x25C8 | −0.01 | ÷10, 162.3 at 0x3FFF | 160.3 at 0x2333 | −0.03 | 7825 | −0.1003 |
  | 50 mV | ÷1, ×1 | 640.0 | 0x18B2 | −0.01 | ÷1, 160.3 at 0x2800 | 160.3 at 0x2800 | 0.00 | 7811 | −0.0399 |
  | 100 mV | ÷10, ×1 | 3155.1 | 0x2FEC | −0.03 | ÷10, 160.2 at 0x2FFF | 160.2 at 0x2FFF | −0.02 | 7821 | −0.1979 |
  | 200 mV | ÷10, ×1 | 1577.5 | 0x2595 | −0.01 | ÷10, 160.0 at 0x3FFF | 160.0 at 0x3FFF | 0.00 | 7816 | −0.0988 |
  | 500 mV | ÷10, ×1 | 631.0 | 0x1884 | +0.01 | ÷1, 158.1 at 0x2800 | 64.1 at 0x3FFF | +0.19 | 7810 | −0.0397 |
  | 1 V | ÷100, ×1 | 3109.8 | 0x2FB4 | −0.01 | ÷10, 158.0 at 0x2FFF | 32.1 at 0x3FFF | +0.44 | 7819 | −0.1949 |
  | 2 V | ÷100, ×1 | 1554.9 | 0x2563 | +0.01 | ÷10, 157.7 at 0x3FFF | 16.1 at 0x3FFF | +0.61 | 7814 | −0.0977 |
  | 5 V | ÷100, ×1 | 622.0 | 0x1853 | −0.02 | ÷1, 155.8 at 0x2800 | 6.5 at 0x3FFF | +0.82 | 7805 | −0.0391 |
  | 10 V | ÷100, ×1 | 311.0 | 0x0DDE | 0.00 | ÷1, 155.8 at 0x2FFF | 3.2 at 0x3FFF | +0.20 | 7989 | −0.0195 |

  - "Check in the setting": 5 mV to 200 mV/div within 0.05 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.14 counts at most.
  - 2 mV/div got no check in the setting: a step of 160 counts and the noise peaks at that gain (below) do
    not fit the scale. The code was tuned through ÷100.
  - 5 mV/div got its check in this run (+0.04 %). On channel 4 it got none.
  - The codes of this input minus those of channel 4: +689 at 2 mV/div to −274 at 10 V/div. Minus those of
    channel 3: +622 to −666. Minus those of channel 2: +388 to −512. The curves cross, so there is no
    single sign.
- **The gain codes of the four inputs [measured]**, for 32 counts per division at 100 MS/s on four channels
  (§11.14 to this section):

  | V/div | 2 mV | 5 mV | 10 mV | 20 mV | 50 mV | 100 mV |
  |---|---|---|---|---|---|---|
  | Path | ÷1 ×5 | ÷1 ×2 | ÷1 | ÷1 | ÷1 | ÷10 |
  | Channel 1 | 0x2FD4 | 0x300A | 0x3023 | 0x25C8 | 0x18B2 | 0x2FEC |
  | Channel 2 | 0x2E50 | 0x2ECD | 0x2EAA | 0x254E | 0x1984 | 0x2E72 |
  | Channel 3 | 0x2D66 | 0x2DDC | 0x2E1C | 0x253F | 0x19F1 | 0x2DE8 |
  | Channel 4 | 0x2D23 | 0x2DA8 | 0x2DD1 | 0x24A3 | 0x18DC | 0x2D9C |

  | V/div | 200 mV | 500 mV | 1 V | 2 V | 5 V | 10 V |
  |---|---|---|---|---|---|---|
  | Path | ÷10 | ÷10 | ÷100 | ÷100 | ÷100 | ÷100 |
  | Channel 1 | 0x2595 | 0x1884 | 0x2FB4 | 0x2563 | 0x1853 | 0x0DDE |
  | Channel 2 | 0x251F | 0x195A | 0x2E3D | 0x24F0 | 0x192E | 0x0FDE |
  | Channel 3 | 0x2511 | 0x19C4 | 0x2DB8 | 0x24EA | 0x199B | 0x1078 |
  | Channel 4 | 0x2475 | 0x18AE | 0x2D6A | 0x2447 | 0x187F | 0x0EF0 |

- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |
  |---|---|---|---|---|
  | 2 mV | 0x2FD4 | – | 0x2333: 162.75, +0.09 | 0x3FFF: 164.63, −0.01 |
  | 5 mV | 0x300A | 0x20CD: 160.75, +0.08 | 0x2800: 162.66, +0.01 | – |
  | 10 mV | 0x3023 | 0x2199: 159.81, −0.05 | 0x2FFF: 162.44, −0.07 | – |
  | 20 mV | 0x25C8 | 0x2333: 160.30, −0.02 | 0x3FFF: 162.25, −0.02 | – |
  | 50 mV | 0x18B2 | 0x2800: 160.36, 0.00 | – | – |
  | 100 mV | 0x2FEC | 0x2199: 157.59, −0.03 | 0x2FFF: 160.25, −0.01 | – |
  | 200 mV | 0x2595 | 0x2333: 158.03, −0.03 | 0x3FFF: 159.98, −0.01 | – |
  | 500 mV | 0x1884 | 0x2800: 158.11, 0.00 | – | – |
  | 1 V | 0x2FB4 | 0x2199: 155.37, −0.01 | 0x2FFF: 157.99, +0.01 | – |
  | 2 V | 0x2563 | 0x2333: 155.79, −0.02 | 0x3FFF: 157.70, 0.00 | – |
  | 5 V | 0x1853 | 0x2800: 155.80, −0.02 | – | – |
  | 10 V | 0x0DDE | 0x2FFF: 155.74, −0.01 | – | – |

  - All 20 readings: −0.07 to +0.09 %, mean −0.01 %, rms 0.04 %.
    - Channel 4: −0.14 to +0.07 %, rms 0.04 %. Channel 3: −0.12 to +0.11 %, rms 0.06 %.
      Channel 2: −0.10 to +0.03 %, rms 0.04 %.
  - Mean by level: 0x20CD +0.08, 0x2199 −0.03, 0x2333 0.00, 0x2800 0.00, 0x2FFF −0.02, 0x3FFF −0.01.
  - Mean by attenuator: ÷1 −0.01 (11), ÷10 0.00 (8), ÷100 −0.01 (1).
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the four inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 1 | +0.003 | −0.02 to +0.07 | 9.8595 | 9.8598 |
  | Channel 2 | −0.055 | −0.07 to −0.03 | 9.8530 | 9.8477 |
  | Channel 3 | +0.007 | −0.03 to +0.03 | 9.8477 | 9.8484 |
  | Channel 4 | +0.047 | +0.03 to +0.07 | 9.8519 | 9.8565 |

  - This input has no gap, like channel 3.
  - The mean of the four inputs is 0.00 %. So the CAL levels are not the cause of the gaps of channels 2
    and 4, as §11.16 said from three inputs.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 0`). The code 0x2FD4, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

  | Through | The 12 readings | Mean | sd |
  |---|---|---|---|
  | ÷10, level 0x2333 | −0.09 −0.04 −0.05 +0.05, −0.02 −0.14 −0.10 +0.08, −0.02 +0.01 −0.04 −0.08 | −0.04 | 0.06 |
  | ÷100, level 0x3FFF | −0.07 −0.04 −0.05 −0.09, −0.07 +0.03 −0.11 −0.16, +0.01 −0.09 −0.04 −0.05 | −0.06 | 0.05 |

  - There is no trend over the 31 s after a change of the path. One reading scatters by 0.06 % (sd) at
    this gain: 0.10 counts on a step of 163.
  - **The two paths agree here:** 0.02 % between the two means, where the scatter leaves 0.02 %. So this
    input does not have the 0.10 % of channel 4 between the ÷10 and the ÷100 reading.
  - The mean of the 24 readings is −0.05 %. The tuning ended on one reading of −0.05 % through ÷100. So the
    code is one or two steps of the gain DAC low (a step is 0.03 % there). It was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 0`), ground level on the BNC:

  | Gain of | Through | rms, counts | rms at the hybrid, mV | Peaks from the mean, counts | Largest lines, counts |
  |---|---|---|---|---|---|
  | 2 mV/div (×5, 0x2FD4) | ÷1 | 4.17 | 0.26 | −79 to +56 | 12.0 MHz 2.0, 40.0 MHz 1.5, 8.0 MHz 1.1, 24.0 MHz 1.0 |
  |  | ÷10 | 2.83 | 0.18 | −13 to +12 | 5 kHz 0.6, 24 kHz 0.4 |
  | 5 mV/div (×2, 0x300A) | ÷1 | 2.12 | 0.33 | −38 to +27 | 12.0 MHz 0.8, 40.0 MHz 0.8 |
  |  | ÷10 | 1.41 | 0.22 | −7 to +6 | 12.5 MHz 0.2, 25.0 MHz 0.1 |

  - Peaks and lines as in §11.16: the largest single samples in 8 records of 20,000 samples, the largest
    lines in the spectrum of one record of 65,536 samples.
  - Through ÷1 the rms is a little under that of channel 4 (4.76 counts at 2 mV/div, 2.23 at 5 mV/div). The
    lines at 12 and 40 MHz are there as well.
  - Through ÷10 the lines and the rare peaks are gone. So they come in on the cable, as on the other inputs.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | −0.70 | −0.14 | +0.05 | +0.07 | +0.07 | +0.06 | +0.05 | +0.05 |
  | 20 mV/div: ÷1, level 0x2333 | +0.05 | +0.08 | +0.08 | +0.06 | +0.05 | +0.02 | +0.04 | +0.02 |

  - Mean over the plateau from 5 µs on: +0.02 % and +0.04 %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has a tail, as that of channel 2:** the step is 0.70 % short from 5 to 20 µs after the
    edge and 0.14 % short up to 50 µs, and right after that. Channel 2 has 0.48 and 0.10 % (§11.14).
  - Through ÷1 there is no tail, and no excess: +0.05 % from 5 to 20 µs.
  - So the inputs go in pairs. Channels 1 and 2 have the tail through ÷10 and nothing through ÷1. Channels 3
    and 4 have an excess of 0.13 to 0.28 % in both positions and no tail.
    - A tail through ÷10 alone points at the compensation of that divider [inferred].
- **How exact [inferred]:** as on the other inputs. About 0.1 % against the CAL level of 1.000 V from 5 mV
  to 500 mV/div. About 0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 %
  in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    tail of the ÷10 path is not corrected: from 100 mV to 500 mV/div the first 20 µs after an edge read
    0.70 % short. The ÷100 path was not put through that test.
- **State left:** channel 1 at 200 mV/div: front end 0 = 0x107E00, gain 0x2595, offset 0x21B3 (0 V at −2.5
  divisions). Record 1 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 1 reads −83
  to 84.
  - Channels 2, 3 and 4 are as §11.14 to §11.16 left them, with their BNCs open.
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame0.json`, `closure_frame0.json`,
  `sqcheck_frame0*.json`, `ocarry_frame0.json`, `noise_frame0.json`, `adcstep_frame0*.json`,
  `rep_frame0_0.002.json` and the logs of the runs.
  - Changed: `fecal.py` has the option `--trim160` (stage 1 sets the amplitude DAC for a step of 160 counts
    before it finds the trims; the result file says `trim160`).
  - New: `pre.py` prints the front-end words and the range of two records of every channel. It changes no
    setting.
- **Open:**
  - Records 2, 3 and 4 with trims found on 160 counts, and `adcstep.py` on records 2 and 3. Each needs the
    cable on its BNC again.
  - The curve of each ADC for steps of other sizes: a table for each ADC.
  - The tail of the ÷10 path of this channel and of channel 2, and the ÷100 paths.
  - The carry of the offset DAC at 0x2000 on channel 2, and the other carries on all four.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against 9.860 and
    97.18), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.

### 11.18 Real signals on the wave port: first run with the screen (2026-12-20)

- **Set-up:** the BBB on the adapter in the LC584, on the USB link to the AI-64 only (docs/17). All four BNCs open,
  nothing connected.
  - Firmware 1220-1415, then 1220-1424 (the trigger search at the frame's point spacing, strided reads by default,
    two clients on the command port), 1220-1438 (the ADC trims in the calibration file), 1220-1457 and 1220-1501
    (the trigger tries out of step with the clock tick). All went over the USB link (FTP to `/sd/rtems.new`, `update`, `reboot`)
    with the cable in; the BBB came back each time in about 6 s with a cold reset cause.
  - Each time: `ad init`, `ad reset 0`, `id` (LC584 9614-3 board), `lc584 init` (MTC428 rev 0x1D, MCG status
    12 = 250 ps).
- **The V/div table:** `vcal584.py` sent the 44 entries from the four calibrations (§11.14 to §11.17) and `cal save`
  wrote them to `/sd/cal584.bin` (540 bytes). `lc584 init` in 1220-1424 loaded the file by itself.
  - `vert all 500m dc 0 full`: front-end words 0x107E00 (BNC 1 and 3) and 0x407E00 (BNC 2 and 4); gain codes
    0x1884, 0x195A, 0x19C4, 0x18AE; offset codes 0x1E82, 0x22CF, 0x1FE1, 0x1D8B.
  - With the inputs open every channel reads −6 to +4 counts, mean about −1 (a 20,000-sample record at 100 MS/s):
    0 V lands within 1/32 division of the centre line.
- **Strided reads [measured]:** `lc584 rec` reads the same points both ways and compares them. All agreed:

  | Channel | Points | Every | By blocks | Strided |
  |---|---|---|---|---|
  | 1 | 1000 | 1st | 980 µs | 980 µs |
  | 1 | 1000 | 7th | 6733 µs | 965 µs |
  | 2 | 1000 | 19th | 18,241 µs | 963 µs |
  | 3 | 4096 | 4th | 15,784 µs | 3943 µs |
  | 4 | 1000 | 64th | 63,457 µs | 965 µs |

  - So the buffer's read latch hands back the word of the previous address for any address, not only the next
    one. A bus read takes about 0.97 µs either way: about a million samples per second.
- **Frames per second, four channels [measured]:**

  | Time/div | Sample rate, every | Record | AUTO on noise, 1220-1415 | Forced, 1220-1424 |
  |---|---|---|---|---|
  | 5 ns | 2 GS/s, 1st | 96 | 238 | 247 |
  | 200 ns | 500 MS/s, 1st | 1072 | 110 | 111 |
  | 1 µs | 100 MS/s, 1st | 1072 | 113 | 112 |
  | 10 µs | 100 MS/s, 10th | 10,720 | 33 | 83 |
  | 50 µs | 100 MS/s, 50th | 53,600 | 8 | 40 |
  | 100 µs | 100 MS/s, 92nd | 98,976 | | 42 |

  - With the inputs open the trigger (level 0, hysteresis 4 counts) fires on noise when it happens to: AUTO rates
    measure that luck as much as the firmware. 1220-1424 in AUTO gave 89, 78 and 30 frames/s at 1, 0.2 and
    10 µs/div. The forced rates are the throughput.
  - At the slow time bases the rest is the MTC428 transfer of the whole acquisition, record and search margin,
    into the buffer memory: 0.158 µs per sample [measured 2026-12-28, §11.33].
- **The screen on the AI-64 (`sw/scopegui`, docs/20 §7):** connected at start, sent its settings, drew the four
  traces at about 15 % of one A72 core.
  - After the BBB rebooted the screen stayed frozen: its connections never got a close from the rebooted BBB,
    and the wave link waited for its frame for ever. Fixed in the app (TCP keepalive, and a frame that does not
    come within its trigger wait plus 3 s drops the link), r0.9.
  - With r0.9 the 1220-1438 reboot dropped the link 3.1 s after the BBB went, and the app was back 30 s after the
    BBB: its first connect went out while the BBB was still booting, and the kernel's SYN retries back off (1, 2,
    4, 8, 16 s). Its settings failed until `lc584 init`, then went in by themselves.
  - Scripts on the command port waited behind the screen's connection: one client at a time. 1220-1424 serves
    two.
- **The ADC trims:** the V/div table holds with the trims of the four ADCs each input was calibrated with
  (§11.16: the trims make the ADCs equal only on the step size they were found on). `lc584 init` sets every trim
  to mid-scale, so the table and the ADCs did not match after a power-up.
  - Fixed in 1220-1438: `lc584 trim` remembers the trims, `cal save` keeps them with the table (file version 2,
    612 bytes), `lc584 init` sets them again. `vcal584.py` sends the trims from `cal_frame0..3.json`. The
    version-1 file loaded first, with the trims at mid-scale, as it should.
  - The ground level of each input's four ADCs (ADC a to d, every fourth sample of 100,000 at 100 MS/s; BNC 1 at
    200 mV/div with 0 V at −2.5 divisions, the others at 500 mV/div with 0 V at the centre) [measured]. Records
    2 and 3 are BNC 3 and BNC 2 (§11.8):

    | Record (BNC) | Trims at mid-scale | The calibration's trims | Spread before, after |
    |---|---|---|---|
    | 1 (1) | −81.46, −81.58, −81.03, −82.47 | −81.63, −81.64, −81.62, −81.58 | 1.44, 0.06 counts |
    | 2 (3) | 0.38, −0.91, −0.92, −1.98 | −1.09, −0.79, −0.80, −0.84 | 2.36, 0.30 |
    | 3 (2) | −0.79, −0.60, −0.17, −0.16 | −0.24, −0.34, −0.69, −0.61 | 0.63, 0.45 |
    | 4 (4) | −1.92, −1.32, 1.18, −0.76 | −0.89, −0.72, −0.57, −0.52 | 3.10, 0.37 |

    - A second `lc584 init` gave the same pattern again (record 1 −81.49, −81.48, −81.43, −81.48): the trims come
      back from the file.
    - BNC 1, the only input whose trims were found on a step of 160 counts (§11.17), matches best. The others
      were found on other steps (§11.16).
    - The ground of BNC 1 sits at −81.5 to −81.6 counts against the −80 the table aims for: 0.05 division.
- **The CAL BNC on the channel 1 BNC (cable put on by the user):** the steady levels gave no step on any input
  (latch 0x60 and 0x80, DAC E address 1 at 0x3FFF: −81.6 counts both). The square wave at DV 0 (8 MHz) gave
  −94 to −62 counts on input 1 with the mean unmoved, and nothing with DAC E at 0. So the edges get across and
  the level does not, as through a capacitance: the centre pin is probably not making contact [inferred]. The
  same set-up gave 160 counts in §11.17.
  - **The user reseated the cable**, and the 1 kHz square wave (DV 0x3A, `wb 2343002c 3a`, latch 0, DAC E
    address 1 at 0x3FFF) read −85 to +82 counts at 200 mV/div.
- **The levels in volts through the firmware's table (`vert 1 <range> dc -2.5 full`) [measured]:** BNC 1 on the
  steady levels of the CAL BNC (latch 0x60 and 0x80), three records of 100,000 samples on each, 100 MS/s. The CAL
  levels are those of §11.14 against the 1.000 V of code 0x3FFF (precision_dac.md §6):

  | Range | CAL code | CAL level, mV | Ground, counts | Step, counts | Read, mV | Error |
  |---|---|---|---|---|---|---|
  | 5 V | 0x3FFF | 1000.0 | −80.07 | 6.27 | 980.2 | −1.98 % |
  | 2 V | 0x3FFF | 1000.0 | −80.81 | 15.77 | 985.8 | −1.42 % |
  | 1 V | 0x3FFF | 1000.0 | −82.31 | 32.04 | 1001.1 | +0.11 % |
  | 500 mV | 0x3FFF | 1000.0 | −80.10 | 63.69 | 995.1 | −0.49 % |
  | 200 mV | 0x3FFF | 1000.0 | −81.26 | 160.04 | 1000.25 | +0.03 % |
  | 100 mV | 0x2FFF | 500.86 | −82.21 | 160.31 | 500.97 | +0.02 % |
  | 50 mV | 0x2800 | 250.55 | −80.61 | 160.35 | 250.54 | −0.00 % |
  | 20 mV | 0x2333 | 100.206 | −81.46 | 160.43 | 100.27 | +0.06 % |
  | 10 mV | 0x2199 | 49.965 | −82.67 | 160.05 | 50.02 | +0.10 % |
  | 5 mV | 0x20CD | 25.098 | −84.50 | 160.71 | 25.11 | +0.05 % |
  | 2 mV | 0x2052 | 10.130 | −99.30 | 161.41 | 10.09 | −0.42 % |

  - Where the step is about 160 counts (5 divisions, 5 mV to 200 mV per division) the table reads the CAL level
    to 0.1 %, as the calibration aimed for (§11.17). 1 V per division too, on 32 counts.
  - At 5 V, 2 V and 500 mV per division the 1 V step is 6, 16 and 64 counts: a count is 1.6 to 0.16 % of it, and
    the ADC's own steps there are not the 160-count steps the trims were found on (§11.16).
  - The ground is meant to sit at −80 counts (−2.5 divisions). It is within 2.7 counts from 5 V to 10 mV, 4.5
    counts low at 5 mV and 19.3 low at 2 mV: the 2 mV entry borrows its zero code from 5 mV (§2 of docs/20,
    `vcal584`), and that borrowing is 0.6 division off.
  - `tools/lc584_proto/gaincal/vcheck584.py` did the run; the CAL BNC was left at 1 kHz, 0x3FFF, latch 0.
- **The software trigger on the 1 kHz square wave [measured]:** BNC 1 at 200 mV/div, 0 V at −2.5 divisions, so
  the wave runs from −81.5 to +78.7 counts; the screen stopped so that `tools/wavetrig584.py` had the wave port;
  NORM frames of 1072 points, trigger at 50 %:

  | Time/div, edge, level | Frames | Triggered | Time-outs (2 or 3 s) | Points a frame |
  |---|---|---|---|---|
  | 50 µs, rising, 0 div | 20 | 13 | 7 | every 50th sample |
  | 20 µs, rising, 0 div | 20 | 13 | 7 | every 20th |
  | 20 µs, falling, 0 div | 20 | 12 | 8 | every 20th |
  | 20 µs, rising, +1.5 div | 20 | 11 | 9 | every 20th |
  | 20 µs, rising, −1.5 div | 20 | 20 (in 0.4 s) | 0 | every 20th |
  | 1 µs, rising, 0 div | 10 | 7 | 3 | every sample |
  | 100 µs, rising, 0 div | 5 | 0 | 5 | every 92nd |
  | 20 µs, rising, +3 div (above the wave) | 3 | 0 | 3 | every 20th |

  - Every triggered frame is right: the trace passes through the level at `trig_pos` (0.00 counts off), the
    slope is right in 76 of 76, and across frames the trace at 3, 20 and 200 points before and after the trigger
    spreads by 1.0 to 4.2 counts peak to peak, the noise. So the trace stands still on the screen.
  - Above the wave nothing triggers, as it should.
  - The time-outs come in runs: −1.5 div got 20 frames in 0.4 s between cases that lost half. At 50 µs/div the
    search window holds 464 µs of the 1 ms period, so nearly half of all tries should find an edge.
  - **Cause [measured]:** `lc584_acq()` waits from arm to stop with `rtems_task_wake_after()`, so every record
    ends on a clock tick of the BBB. The wave comes from the scope's own clock at 1 kHz, so the edge stays at
    about the same place in record after record and drifts only with the difference of the two crystals. While
    it lies outside the window every try misses. Twelve records of 300 µs with `lc584 acq 30000` all held the
    edge near their middle (means −1 to +14 counts); records at random phases would hold no edge in 2 of 5.
  - 1220-1457 moved the start of each try off the tick by a pseudo-random 0 to 1 ms: no change (6, 10 and 9 of 20
    lost at 20 µs/div), as the end of the record stays on the tick.
  - **1220-1501 puts the pseudo-random 0 to 1 ms between the tick and the stop** (`l584_delay()`,
    `L584_DEPHASE_US`), the same cases again:

    | Time/div, edge, level | Triggered | Time-outs | 20 frames in |
    |---|---|---|---|
    | 50 µs, rising, 0 div | 20 of 20 | 0 | 1.2 s |
    | 20 µs, rising, 0 div | 20 of 20 | 0 | 1.3 s |
    | 20 µs, falling, 0 div | 20 of 20 | 0 | 0.9 s |
    | 20 µs, rising, +1.5 div | 20 of 20 | 0 | 1.4 s |
    | 20 µs, rising, −1.5 div | 20 of 20 | 0 | 1.3 s |
    | 1 µs, rising, 0 div | 8 of 10 | 2 (3 s) | |
    | 100 µs, rising, 0 div | 3 of 5 | 2 (3 s) | |
    | 20 µs, +3 div (above the wave) | 0 of 3 | 3 | |

    - Every triggered frame is right again: 0.00 counts off the level at `trig_pos`, slope right in 111 of 111,
      the trace still to within the noise (0.5 to 3.6 counts peak to peak).
    - At 1 µs and 100 µs/div the window holds 10 µs of the 1 ms period, about 1 % of the tries: about a second a
      frame, and some frames run past 3 s. That is what a software trigger on a slow signal costs; the hardware
      trigger takes it away.
    - The random wait costs 0.5 ms a try on average.
- **Open:** a signal on a BNC (the CAL output or a generator) for the trigger and the levels in volts; a forced or
  AUTO frame without the search margin; a connect timeout in the app, so that it comes back within a few seconds
  of the BBB; the hardware trigger; the slow time bases through the MTB411 (docs/20 §6
  item 6; done in §11.19).

### 11.19 The slow time bases: the MCG426's ÷80 and ÷160 and the MTB411 divider (2026-12-20)

- **Before:** the clock never ran slower than 100 MS/s (MCG426 ÷40, the slowest divider measured in §11.10). A
  slower time base read every n-th sample of a 100 MS/s record, the screen said 100 MS/s at every setting, and the
  record (at most 98,976 samples) ended short of the screen above 100 µs/div.
- **Now (firmware 1220-1830, deployed over the USB link, cold reset, `ad init`, `ad reset 0`, `id`, `lc584 init`):**
  - `lc584_rate_best()` knows the MCG426's ÷80 (code 0x74, 20 ns) and ÷160 (0xF6, 40 ns) of 9.3.0's table, and
    from 50 ns on every period of 25 ns × M through the MTB411: MCG426 code 0x7D (÷100), CS.ENMTB (bit 3) and the
    MTB411's FD (+0x28, 32 bits) = M − 1 (docs/04 §3.1, docs/chips/lc584/mtb411.md §3.4).
  - `lc584_acq_arm()` writes them in 9.3.0's order (docs/04 §3.3): FD 0xEE, the code, CS with ENMTB set or clear
    (read back first, so that ENPP stays), then the MTB411's FD. CS keeps ENMTB clear for the MCG426's own codes.
  - `tb584` takes the longest period that divides the one asked for and is no longer than 10 ns, or than a record of
    10,000 samples allows: 100 MS/s up to 10 µs/div at the screen's 100 points a division, then 50 MS/s at 20 µs/div,
    20 MS/s at 50 µs/div, 1 MS/s at 1 ms/div (an LC584 set to a 10 k record does the same, docs/04 §3.1). The
    record is ten times the screen's points; the frame is every tenth sample.
- **On the instrument [measured]:** the CAL BNC cabled to BNC 1, 1 V square, 200 mV/div, trigger on BNC 1 at
  0 div; `tools/slowtb584.py` asks for each time/div as the screen does (`tb584 <tdiv / 100> 1072`) and times
  the CAL wave's edges, about five periods on the screen:

  | Time/div | Rate (divider) | Frame | CAL | Measured |
  |---|---|---|---|---|
  | 10 µs | 100 MS/s (40) | 15 ms | 50 kHz | −0.000 % |
  | 20 µs | 50 MS/s (80) | 12 ms | 20 kHz | −0.001 % |
  | 50 µs | 20 MS/s (MTB, M = 2) | 15 ms | 10 kHz | +0.000 % |
  | 100 µs | 10 MS/s (M = 4) | 17 ms | 5 kHz | +0.000 % |
  | 200 µs | 5 MS/s (M = 8) | 14 ms | 2 kHz | +0.000 % |
  | 500 µs | 2 MS/s (M = 20) | 25 ms | 1 kHz | +0.000 % |
  | 1 ms | 1 MS/s (M = 40) | 34 ms | 500 Hz | +0.000 % |
  | 2 ms | 500 kS/s (M = 80) | 54 ms | 500 Hz | −0.000 % |
  | 5 ms | 200 kS/s (M = 200) | 120 ms | 500 Hz | +0.001 % |
  | 10 ms | 100 kS/s (M = 400) | 229 ms | 500 Hz | +0.000 % |
  | 20 ms | 50 kS/s (M = 800) | 447 ms | – | – |
  | 50 ms | 20 kS/s (M = 2000) | 1.10 s | – | – |
  | 100 ms | 10 kS/s (M = 4000) | 2.18 s | – | – |

  - Every frame triggered, 1072 points = 10.72 divisions: the trace fills the screen at every setting.
  - ÷160 alone (`tb584 400 1072`, 40 ns, 10 kHz CAL): 9999.9 Hz.
  - A frame is the record and as much again for the trigger search, then the transfer: from 1 ms/div up the
    fill time sets it (2 × 10.72 divisions).
  - So the MTB411's divider, its FD and ENMTB work as read from 9.3.0, from M = 2 to 4000; the trigger position
    and the readout needed no change.
- **Open:** slower than 100 ms/div (`tb584` takes 1 ms a point at most; a frame there would take 4 s and more:
  roll mode, docs/20 §6 item 2); the faster settings still read 100 points a division of their own rate (an LC584
  with a 10 k record would sample at up to 2 GS/s from 5 µs/div down).

### 11.20 VAR: any V/div from 2 mV to 10 V (2026-12-20)

- **Why:** the 1-2-5 steps go 0.5, 1, 2, 5 V/div; a signal that fills the screen at 700 mV/div is either a third of
  it or off it. The LC584 has a VAR key for this: the VOLTS/DIV knob then steps in about 2 % from the setting.
- **How:** the attenuator and the gain stage stay those of the 1-2-5 setting at or below the value; only the gain
  DAC's code moves (`lc584_vert_var()`, `lc584_var_point()`).
  - The code comes from the gain calibration (§11.14 to §11.17): the hybrid's sensitivity S (counts at the ADC per
    volt at the hybrid) against the gain code, per input and gain step (×1, ×2, ×5). The knots are the tuned 1-2-5
    points (0.05 %) and the 1024-code sweeps of the calibration away from them (300 codes and more):
    18 or 19 knots for ×1, 11 or 12 for ×2 and ×5, codes 0x0C00 to 0x3400.
  - Between knots: a monotone cubic (Fritsch–Carlson, harmonic slopes) of ln S against the code, inverted by
    bisection for S = 32 × attenuation / (V/div). The attenuations (÷9.85, ÷97.1) are measured per input.
  - The offset DAC's code for 0 V and its step per division move with the gain code: both linear between knots.
  - A 1-2-5 value itself still comes from the table, so nothing changes there.
- **Firmware 1220-1830:** `vert <1..4|all> <V/div>` takes any value from 2 mV to 10 V (`0.62`, `620m`); 10 V/div
  is new (÷100, ×1, a low gain code). `vvar584` shows and loads the knots; the calibration file is version 3 with
  them (versions 1 and 2 still load; `M93_CAL_IMAGE_MAX` 8192 bytes). Dated copies of the file
  are in `tools/lc584_proto/calibration/`. `vcal584.py` sends them after the table
  and the trims; `--no-save` leaves out `cal save`.
- **The screen:** the VAR key (bench keyboard V; the channel menu's V/div button) puts the active channel's
  VOLTS/DIV knob on a grid of about 2 % (1.00, 1.02 … 1.98, 2.00, 2.05 … 4.95, 5.0, 5.1 … 9.9 a decade); VAR again
  goes back to the nearest 1-2-5 value. 10 V/div on the LC584 only (`range_max`); VAR on the LC584 only
  (`var_ok`), the 93xx say "VAR: not on this model".
- **On the instrument [measured]:** firmware 1220-1830, the knots sent with `vcal584.py --no-save` (168 knots, not
  saved: `/sd/cal584.bin` is still version 2), the CAL BNC on BNC 1 as a 100 kHz square wave, 20 ns a point.
  `tools/var584.py` compares the step at a VAR value with the step at a neighbouring 1-2-5 value at the same CAL
  amplitude, so the CAL level drops out: error = step / step(ref) × V/div / V/div(ref) − 1.

  | V/div (ref) | CAL | Path | Gain code | Step, counts | Error | Low level (−2.5 div asked) |
  |---|---|---|---|---|---|---|
  | 14 mV (10 mV) | 50 mV | ÷1 | 0x2BB2 | 113.9 | −0.34 % | −0.013 div |
  | 31 mV (20 mV) | 100 mV | ÷1 | 0x1FCE | 103.4 | −0.05 % | −0.039 div |
  | 42 mV (50 mV) | 250 mV | ÷1 | 0x1ACD | 190.0 | −0.53 % | −0.011 div |
  | 70 mV (50 mV) | 250 mV | ÷1 | 0x132C | 115.0 | +0.33 % | −0.034 div |
  | 88 mV (100 mV) | 500 mV | ÷1 | 0x0FFC | 181.3 | −0.08 % | −0.011 div |
  | 140 mV (100 mV) | 500 mV | ÷10 | 0x2B7A | 113.6 | −0.42 % | −0.038 div |
  | 310 mV (200 mV) | 1 V | ÷10 | 0x1F91 | 103.1 | +0.24 % | −0.056 div |
  | 420 mV (500 mV) | 1 V | ÷10 | 0x1AA0 | 75.5 | −0.30 % | −0.020 div |
  | 700 mV (500 mV) | 1 V | ÷10 | 0x12F7 | 45.7 | +0.61 % | −0.042 div |
  | 880 mV (1 V) | 1 V | ÷10 | 0x0FCB | 36.1 | −0.50 % | −0.010 div |
  | 500 mV, 1 V (themselves) | 1 V | | | 63.7, 31.9 | +0.04 %, +0.09 % | −0.003, −0.079 div |

  - From 10 mV to 1 V/div VAR is within ±0.6 % of the 1-2-5 settings next to it. The repeat of the reference
    itself (last row) shows the method's own scatter at these steps: 0.1 %.
  - The 0 V level stays within 0.06 division, like the 1-2-5 settings' (−0.003 to −0.09 division in the same run).
  - The ÷100 path (1 V/div and up) against 1 V/div, the CAL at its 1 V most, 24 frames each (`var584.py --high`):

    | V/div | 1.2 | 1.4 | 1.6 | **2** | 2.5 | 3.1 | 4 | **5** | 7 | 10 |
    |---|---|---|---|---|---|---|---|---|---|---|
    | Step, counts | 26.9 | 22.5 | 19.7 | 15.8 | 12.5 | 10.3 | 7.9 | 6.2 | 4.7 | 3.1 |
    | Error | +0.87 % | −1.42 % | −0.96 % | **−0.97 %** | −1.78 % | +0.46 % | −1.23 % | **−3.07 %** | +2.41 % | −2.07 % |

    The tuned 2 V and 5 V settings (bold) read −1 % and −3 % here too: a step of 3 to 16 counts is only good to a
    few % this way (the ADC's code widths). VAR falls in the same band; a larger source would tell more.
  - The first version of the test split the levels at a quarter of the swing from the middle; that cuts off the
    inner noise tails and read a 6-count step 20 % large. `var584.py` now finds the edges on a running mean and
    averages whole half-periods (0.2 % on a simulated 3.2-count step with 1 count of noise).
- **Saved:** `cal save` wrote the version 3 file with the knots (5268 bytes); `cal load` reads the same knots
  back. scopegui r0.14 with the VAR key and 10 V/div is on the AI-64.
- **Open:** BNC 2 to 4 not checked (their knots come from the same
  calibration runs); the ÷100 path against a source above 1 V; VAR with the ×2 and ×5 stages (2 to 10 mV/div)
  needs a source below the CAL BNC's 50 mV.

### 11.21 Roll: reading the memories while the acquisition runs (2026-12-20)

- **Why:** above 100 ms/div a frame waits for a whole screen of signal and as much again for the trigger search:
  2.2 s at 100 ms/div (§11.19), 22 s at 1 s/div. Fewer samples would not help: the wait is the time span. The
  LC584 rolls from 0.5 s/div (operator's manual): the incoming samples run across the screen as they come.
- **How 9.3.0 does it** (docs/chips/lc584/mam424_hmm436.md §3.2): a normal free-running acquisition with the
  MAM424s' roll bits on. Each 64 samples the reference chip (channel D, path d) flags a block in its status, on
  the time-base interrupt; the CPU acknowledges it and reads the block straight from the memories' data ports,
  16 reads per path. No write-position register is read: each read moves the port on by one sample.
- **Firmware 1220-1926:** `lc584_roll_on/off/st/ack/read()` (sw/model/lc584.c) and the probe `roll584 <µs a
  sample> <blocks> [word|byte]`: arms at that sample period (record 10,000, nothing stops it), roll on, polls
  letter a's reference chip every 1 ms tick, acknowledges, reads the block of each channel, stops.
- **On the instrument [measured]:** the CAL BNC on BNC 1, 500 Hz 1 V square, 200 mV/div at −2.5 div offset.
  - ST of letter a's reference chip: 0x45 after the arm, 0x75 with roll on, 0xF5 with a block waiting, 0x75
    again after the acknowledge and the reads. Letter b: 0x04, then 0x34.
  - 100 µs a sample, 50 blocks: one every 6.39 ms (6.40 expected); 6 or 7 idle polls between them. BNC 1's
    samples from −84 to +82 counts, 10 high and 10 low (500 Hz); the block means repeat with the 5-block cycle
    that 64 samples on a 20-sample period give, over all 50 blocks: no sample lost. The first 8 reads of the first
    block are stale (0x40, 0x41), as 9.3.0 assumes.
  - Words: the sample is the high byte, the low byte 0. Two byte reads per sample get two consecutive samples
    (0x4EAE across an edge): every access moves the port. So one word read per sample.
  - The levels: +78/+79 and −81/−82 counts, as a normal frame at the same setting (+78.94, −81.17 mean).
  - 10 µs a sample (a block every 0.64 ms, polled every 1 ms): one more block waits (bit 7 still set after a
    read, the next poll finds it at once), but the block means no longer follow the signal: blocks are lost.
    With the 1 ms tick roll needs blocks of 3 ms or more: 50 µs a sample and up (50 ms/div and slower with
    1000 samples a division).
  - MTB411 status at the stop 0xEA, as in a normal frame.
- **Next:** a roll task that keeps the acquisition running and collects the blocks, a roll request on the wave
  port that returns the new points, and the screen scrolling them in from 100 ms/div up, to 10 s/div.

### 11.22 Roll on the screen: the roll task, the wave port's roll request (2026-12-20)

Firmware 1220-1938, scopegui r0.16. Sources: `sw/app/adaptertest/init.c` (`l584r`, `roll_task`,
`wave_roll_lc584`), `sw/model/lc584.c` (`lc584_roll_*`), `sw/ui/wave_proto.h` (`WAVE_REQ_ROLL`), `sw/ui/ui.c`
(`roll_frame`, `ui_rolling`, `ui_trace_tp`), `sw/ui/wave_sim.c` (`sim_roll`), `tools/roll584.py`.

- **The roll task** (priority 80, above the other adapter tasks) runs every 1 ms tick under the command lock: it
  takes up to two waiting blocks (§11.21), reads 64 words from each of the four inputs, and keeps every
  `decim`-th sample in a ring per input (8192 points). It counts the blocks and estimates the lost ones from the
  gap between blocks. It starts with the first roll request (acquisition armed for the 10k record, roll bits on)
  and stops after 1.5 s without one, on a frame request, on `tb584` and on `lc584 init`, `acq`, `rec` and `buf`.
  From 50 µs a sample only.
- **The wave port** (docs/20 §2): a request with flag ROLL carries the low 16 bits of the next point the client
  wants; the reply has the points after it (at most `points`, the newest if more came in) and the number of the
  first. It waits for new points up to 200 ms, without the command lock. Every client keeps its own position, so
  two screens can roll at once. A new time base or point count starts again (ROLL_START).
- **The screen** rolls from 100 ms/div to 10 s/div on the LC584: the newest point at the right edge, the trace
  growing from there, "ROLL" in the status, STOP holds it. The ui core keeps only the points with samples,
  oldest first (`hdr.points` of them), so math and FFT take them as a frame.
  The trigger is not used yet (NORMAL and SINGLE roll as AUTO).
- **Test** (`tools/roll584.py`, 100 ms/div: 100 µs a sample, 10 samples a point, the CAL output on BNC 1, the
  screen stopped):

  | | Result |
  |---|---|
  | CAL square 500 Hz, 1 V (it runs off the sampling clock: the points alternate) | 5997 points in 6.00 s (999 a second), 933 replies, 0 gaps in the numbering, the alternation never broken; +78/−82 counts as in a frame |
  | Adapter counters | 938 blocks, 0 lost |
  | CAL as DC, 200 ↔ 800 mV every 0.25 s by command | steps 248–257 points apart (250, the commands' jitter); −49.1 and +46.8 counts (±48 expected); the first 4 points after the start still the square wave (the block then being filled was taken before the change: up to one block, 6.4 points, of latency) |
  | Total for both parts | 1408 blocks, 0 lost |

- **Open:** a roll that stops on a trigger (the operator's manual's NORMAL roll) needs the hardware trigger; a
  V/div change that switches relays holds the bus about 12 ms (two blocks at 100 ms/div: within the margin,
  §11.21).

### 11.23 The hardware trigger (2026-12-22)

**Code:** `lc584_trig_set()`, `lc584_acq_arm_trig()`, `lc584_acq_poll()`, `lc584_acq_take()` in `sw/model/lc584.c`;
`trig584 hw on|off` and `trig584 probe` in the firmware. `lc584 init` connects it; if that fails, or after
`trig584 hw off`, the software trigger works as before.

**Set-up for an edge**, in this order:
1. Pick-off: bit 21 (out1, 0x200000) of the source's 24-bit front-end frame, clear on the others.
2. Comparators, 80 bits to 0x3441_4000: 0x0300 + coupling (2 = DC) + 0x0030 for a falling edge; 0x0302 on the others.
3. Threshold DACs: code = 8192 + 1000 per division on the source, 0x3FFF on every other one.
4. TV / external input register 0x3441_5000 = 0xA0.
5. MST429: trigger unit 00, pattern, 2F, 20, 1E; the three qualifiers 00 00 29 20 A7; 41, 20, C0 and FF to valcasc,
   trigcasc, sync and MCLR. Pattern bit 2 x n for channel n + 1.

**Status** (MTB411 +1): 0xEA to 0xFA armed, 0x8E or 0x86 at the end. `_ITMB` was low at the end of nearly every record,
but not at once in all of them; the code polls bit 2, with bit 5 clear.
- With the MTB411's divider (20 MS/s and slower) the status is 0x8A for a while after the arm: bit 5 (recording) is not
  set yet. The first version took a clear bit 5 for the end and read the old memory: from 50 us/div on, the picture was
  a mix of records, with IT and RT 0. Records that did complete at 20 MS/s were within 0.21 samples of the edge.

**Position.** From the trigger to the stop block:
`IT x 10 ps - 2000 ps + (RT x 8 - (MCG RT >> 5)) x 2 ns + (64 x post - 22) samples`.
IT ran from 201 to 396: 10 ps a step over a 2 ns period. The result is late by a constant 13.4 ns, taken off as
`LC584_TRIG_SKEW_PS`.

**Measured** with the internal 1 MHz square wave at 1 GS/s, the position against the edge in the record, 60 to 100
records a case, after the 13.4 ns:

| Level | ch1 rise / fall | ch2 rise / fall | ch3 rise / fall | ch4 rise / fall |
|---|---|---|---|---|
| 1 div | -0.01 / +0.41 ns | (a) / +0.42 | -0.43 / +0.28 | -0.07 / +0.26 |
| 2 div | +0.16 / +0.22 (b) | -0.12 / +0.18 (b) | +0.11 (b) / +0.17 | +0.18 / +0.09 |
| 3 div | +0.27 / +0.09 | +0.29 / -0.00 | +0.43 / +0.09 | +0.30 / -0.06 |

- Scatter 0.10 to 0.28 ns rms, the edge search in the record included.
- (a) The nearest edge the search found was 125 ns away in 57 of 60 records. The cause is [open]: the wave's low end was
  near this level.
- (b) Measured before the correction, 13.4 ns added.
- The calibration wave clipped at the top (127), and ch1 rising had the edge in 46 of 100 records at 2 div. [open]
- The levels are 9.3.0's nominal ones, not calibrated.

**Slow rates** (firmware 1222-1805, CAL BNC 10 kHz on BNC 1, 10720 samples, position against the edge): 50 MS/s 0.20
samples mean, 0.23 rms (40 records); 20 MS/s 0.10, 0.21 (40); 10 MS/s 0.11, 0.28 (40); 2 MS/s 1.00, 3.5 (20); 500 kS/s
0.11, 0.29 (6).
- At 2 MS/s the first record after the rate change was 16.2 samples off, which accounts for the 3.5 rms. [open]
- On the screen the slowest time bases show aliasing, as the original does; left as it is (user, 2026-12-22). A frame carries every decim-th sample of the
  record, about 100 points a division, with no minimum and maximum: 10 kHz at 5 ms/div has two points a period.
  [inferred from the code, not measured]

**Default** since firmware 1222-1844: the trigger came up by itself after the reboot. The screen goes to 1 ns/div
(docs/20 §4); not yet judged on the scope.

**Open:** threshold calibration, the couplings other than DC, levels below the centre, the external input.
The screen refreshes well at 20 to 100 ns/div, where the software search had nearly stopped (user, 2026-12-22).

**Not the trigger:** a script that opened a new connection per command ran the BBB out of sockets
(`kern.ipc.maxsockets`) for about a minute; it recovered by itself. Send many commands over one connection
(`bbbcmd.py HOST -`).

### 11.24 Channel Use: two inputs at 4 GS/s, one at 8 GS/s, 8 M records (2026-12-24)

Firmware 1224-1426, `lc584_use()`; the CAL output on BNC 1, the other inputs open. `tools/use584.py`: 0 bad.

- **Routing:** all eleven choices (each input alone, each pair, all four) at every rate they have bring the right input
  to the right record: the square wave on input 1 only, the open inputs flat at the offsets set for them. That settles
  the pairs not tried in §11.9 and **a two-channel path word at N = 1 (4 GS/s on two inputs)**.
- **The trigger's place** (edge less trigger, 30 records each) with 9.3.0's latencies 30, 46 and 60:

  | Inputs | 8 GS/s | 4 GS/s | 2 GS/s | 1 GS/s |
  |---|---|---|---|---|
  | four | – | – | +125 ps, sd 18 | +217 ps, sd 53 |
  | two | – | −95 ps, sd 20 | −13 ps, sd 24 | +16 ps, sd 52 |
  | one | +30 ps, sd 16 | +3 ps, sd 18 | −18 ps, sd 23 | +1 ps, sd 55 |

- **Records** of 1 M to 8.16 M on one and two inputs, trigger at 10, 50 and 90 %: every edge in its place. A frame of
  1024 points from 2 M × 4, 4 M × 2 or 8 M × 1 takes 0.33 s, a short one at 8 GS/s 3 ms.
- **The ADCs** (`tools/ilvcal584.py`, the internal 30.65 MHz square wave, §11.12's method), before and after the
  corrections; rms over the 16 ADCs:

  | Set | Time, ps | Gain, % | Offset, counts |
  |---|---|---|---|
  | 4f: four inputs, 2 GS/s | 22.6 → 1.4 | 0.20 → 0.03 | 1.25 → 0.06 |
  | 2f: two inputs, 4 GS/s | 4.3 → 1.1 | 0.24 → 0.02 | 1.67 → 0.05 |
  | 1f: one input, 4 GS/s | 3.0 → 1.4 | 0.21 → 0.03 | 0.69 → 0.05 |
  | 1ff: one input, 8 GS/s | 3.7 → 1.8 | 0.27 → 0.03 | 1.40 → 0.03 |
  | 2: two inputs, up to 2 GS/s | about 26, left | 0.20 → 0.03 | 0.99 → 0.07 |
  | 1: one input, up to 2 GS/s | about 30, left | 0.23 → 0.03 | 0.70 → 0.06 |

  - Times of 2f are inside each pair of digitizers. The time between the two pairs is not measured.
  - **At N = 2 with ENPP 2 the ADCs' times are not constant:** a pattern of ±40 to ±100 ps over four samples, which
    moves by two samples from one acquisition to the next (the open point of §11.12). At N = 1 there is none. So no
    delay setting removes it, and the sets 1 and 2 keep the nominal delays.
- **The internal calibration signal reaches the inputs one after the other:** input 2, 3 and 4 see it 0.42 to 0.47,
  0.79 and 1.23 ns after input 1, in every mode. It cannot align inputs with each other.
- **The calibration oscillator (CALOSC bit 4) has to be off for normal use:** left on, its signal reaches every input
  in the normal front-end position, over the whole ADC range at 200 mV/div. `calbnc` leaves the bit alone, as the CAL
  BNC has another source; `lc584 cal off` clears it.
- **Saved** on the BBB's card (`cal save`, file version 4). Firmware up to 1224-1401 reads version 3 at most: for it
  the file from before is `/sd/cal584_v3.bin`, to be copied back over `cal584.bin`.

### 11.25 Sequence, and the end of a slow record (2026-12-24)

`lc584_seq_arm()`, `lc584_seq_next()`, `lc584_seq_select()`; firmware command `seq584`, wave request WAVE_REQ_SEQ.

- Each segment is a ring of its own in the MAM424s (its record and 5 blocks), the first ones on chip a, the rest on b;
  no ring goes over the end of a chip. SR bit 0 and the reload values name the chip and block a ring starts at.
- At a segment's end the task reads the stop block, IT, RT and the time stamp (MTB411 +0x1A, +0x1C), clears, and starts
  the next ring; PE, PO, the trigger and the clock stay as they are. The MTB411's _ITMB wakes it through
  GPIO0_15's falling edge; without an edge it polls each 1 ms tick.
- **First run** (firmware 1224-1448, 2026-12-24): 2 to 4096 segments on one, two and four inputs at 0.125 to 10 ns a
  sample complete, 12 to 18 segments of each read back with every edge in its place, on both chips. From a segment's end
  (the edge of _ITMB, one for each segment) to the next start 53 µs, at most 69 (the manual: 30 typical, 65 at most).
- **The status is late after an arm:** from 50 ns a sample on, the MTB411 still showed the last record's end when it
  was read right after the next arm, and segments "ended" 55 µs apart with IT = RT = 0. The status follows the block
  clock, and is believed only after the blocks a record has to take.
- **And early at the end:** the status shows the end up to a block before the last block is in; read then, the stop block
  is one too low and the record 64 samples early. Seen from 2 µs a sample on, in sequences and in plain triggered frames
  (there 8 of 12 at 10 µs a sample), whenever a poll came in between. _ITMB falls at the end itself, once for each
  segment: `lc584_acq_complete()` waits for it, or for two blocks more.
- **The time stamp** (+0x1A, +0x1C) counts 64 periods of the divided clock, N × 16 ns, from CTS on, also when ENPP makes
  the digitizers slower: 16.000 ns at N = 1, 31.994 at 2, 639.996 at 40. It is the count at the clock edge that took the
  trigger in, so that stamp × N × 16 ns − (IT, RT, MCG RT as in §11.23) is the trigger itself (`lc584_trig_time()`): 100.000 µs
  between the triggers of a 10 kHz signal at 10 ns a sample, where the stamp alone moves by 640 ns.
- **With both corrected** (firmware 1224-1501, `tools/seq584.py`: 0 bad): sequences right at every rate tried, 0.125 ns
  to 20 µs a sample, and 100 plain triggered frames at 1 to 20 µs. From a segment's end to the next start 54 to 56 µs, at
  most 72, but once 5.3 ms at 20 µs a sample (that segment and the next ones were right; not explained). The order of
  the segments, STOP on the way and AUTO's end work. The triggers of a 1 to 10 kHz square wave by the stamps: within
  0.8 ns of an even grid, sd 0.16 to 0.27 ns at every rate.
- **With HBCKC at 32 MHz** (fw 1229-1940, 2026-12-30, 1000 segments of 1000 samples at 1 ns and 4000 of 130 at 10 ns, twice in turn): from a
  segment's end to the next start 48.3 and 48.4 µs, at 16 MHz 52.0 to 52.2. The most in a sequence is 58 to 66 µs with either. Between two
  segments there are 35 bus cycles (one or two more for the status), all single ones to registers: §11.40's DMA does not touch them.
- **Dead time 30 µs** (fw 1229-1953, 2026-12-30; the manual's typical value). Between two segments 9.3.0's fast handler runs a prepared list of
  reads that ends with one clear of MTB411 and MCG426, then the writes for the MAM424s and the two starts, and checks nothing (`b8478`, `b8fcc`).
  `lc584_seq_next()` now does much the same: one look at the BERR latch at the end instead of one after each access
  (`bus_hold()`, `bus_release()`), one clear instead of two, no second read of the status, and the times' odd bytes before the even ones, as each
  change of BA0F is a cycle of its own on CS5. 32 bus cycles instead of 35. [measured, 32 MHz]:

  | Segments | Before, typical / most | Now |
  |---|---|---|
  | 1000 of 1000 samples at 1 ns | 48.3 / 65.5 µs | 29.8 / 46.6 µs |
  | 4000 of 130 samples at 10 ns | 48.4 / 58.3 µs | 30.0 / 38.3 µs |

  With an access that gets no answer the next segment may have started before it is noticed; the sequence is then stopped as before. RIS and the
  bursts of §11.37 go from one record to the next the same way: `tools/ris584.py` and `tools/burst584.py` 0 bad, one input with 104
  points 4640 sweeps a second (4190 to 4340 before).
- **CAL's edges are late now and then at 32 MHz.** `tools/seq584.py` found triggers up to 1.1 ns off the even grid of a 10 kHz CAL signal (its limit was
  1.0). 9600 triggers each, at 0.125 to 10 ns a sample [measured]:

  | HBCKC | Over 0.75 ns late, fw 1229-1953 | fw 1229-1940, with the old dead time |
  |---|---|---|
  | 32 MHz | 250 (2.6 %), around +1.05 ns | 117 (1.2 %) |
  | 16 MHz | 0 | 1; a small group around +0.55 ns with either firmware |

  All of them are late, at any value of the interpolator, and with fw 1229-1953 they go with the phase of a clock that runs freely against the trigger. In
  the records of 41 such segments the edge is at +0.236 ns from the trigger, in 59 others at +0.235 ns, sd 0.013 in both: the trigger is right
  and the edge itself was late. So it is the CAL output that is disturbed [likely by HBCKC; how is not known, nor why it is more often with the new
  firmware]. `seq584.py` now allows 1.5 ns on the grid and compares the edges in the records.
- **A generator's signal is not late** (2026-12-30, fw 1229-1953): 10 kHz, square, 5.07 V p-p on BNC 1, the same measurement with 6000 triggers at 32 MHz and
  6000 at 16 MHz, 0.125 to 10 ns a sample: sd 0.06 ns, at most 0.24 ns off the grid, no difference between the two clocks. The 0.06 ns are the
  scope's and the generator's together.
- **All segments on the grid** (corrected 2026-12-27, firmware 1227-2022; not measured on the scope): each has WAVE_POINTS_MAX / count points. Until
  then these were every n-th point with n rounded down, so 10 segments of 1024 points showed only the first 818 of each,
  and a fast signal was undersampled. Now the whole segment is divided into pairs of extremes in their order
  (`wave_seq_share()`, `wave_extremes()`), from at most 8 times as many points as are shown.

### 11.26 RIS (2026-12-24, firmware 1224-1509)

`lc584_ris_*()`, `tb584 <ps/1000> <points> exact <post> 1234 ris`; the wave port's frames then come from many triggers.

- 9.3.0 divides the 500 ps between two samples into bins, sorts the triggered records by where the trigger falls, keeps
  the one nearest to each bin and gives up after 2000 triggers that bring nothing (04 §4.4). Its manual: 200 ps/div to
  1 µs/div, 104 triggers on average, AUTO shows what there is each second.
- Here 25, 10, 5 or 2 steps of 20 to 250 ps. A record's trigger place (`lc584_trig_pos()`, IT and RT to 10 ps) gives its
  step; with 25 steps at random places all are there after 25 × (1 + 1/2 .. + 1/25) = 95 triggers on average. Only the
  steps the screen's points need are waited for.
- The records are taken as a sequence's segments, up to 100 between two readouts, and only those used are read.
- Measured with the CAL square wave on BNC 1 (`tools/ris584.py`, 0 bad):
  - All 54 frames complete, at 20, 50, 100 and 250 ps and 20 kHz to 1 MHz. At 20 ps a point (25 sets): 17 to 20 ms a
    frame, 100 to 400 triggers, counted in whole batches of 100.
  - A rising edge at 20 ps against the mean of 60 single shots at 8 GS/s: 90 ps later, and with that taken off at most
    1.6 counts different (rms 0.7), steepest 105 counts/ns. The 90 ps are the trigger's fixed
    time, which is not the same with four inputs and with one (below).
  - From point to point rms 1.4 counts, worst 6.
  - 500 Hz in requests of 40 ms: 15, 21, 23, 23, 25 of 25 sets. AUTO without a trigger shows an untriggered record.
  - Not measured: signals from another generator, delay after the trigger, inputs 2 to 4.
- **Below 1 ns/div** (2026-12-30, scopegui r0.59, firmware 1230-1331; `tools/fast584.py`, the CAL square wave of 1 V on BNC 3
  through the AP020): 200 ps/div with one input at 8 GS/s, 500 ps/div with two at 4 GS/s, 100 ps/div in RIS (docs/20 §3).
  - The short frames the screen asks for (49, 53 and 83 points) are complete and at most 1.3 counts from long records of the
    same rate; 1 to 2 ms each, RIS 12 ms. All four on the real screen.
  - The record crosses the trigger level after the trigger's mark, ns, 60 frames a slope:

    | Inputs | Rising | Falling | Spread (sd) | Fixed time | Divisions at the fastest |
    |---|---|---|---|---|---|
    | 1, 8 GS/s | 0.279 | 0.254 | 0.016 to 0.026 | 0.27 | 1.3 |
    | 2, 4 GS/s | 0.172 | 0.123 | 0.013 to 0.019 | 0.15 | 0.3 |
    | 4, 2 GS/s | 0.425 | 0.404 | 0.024 to 0.028 | 0.41 | 0.4 |
    | RIS (4) | 0.398 | 0.372 | 0.010 to 0.012 | 0.39 | 3.9 |

    Both slopes agree, so it is not the hysteresis (§11.36) but a time of the input's own, and it changes with the number of
    inputs in use. RIS has that of four inputs. §11.36 has 0.24 ns for input 1 and 0.08 for input 2.
  - Corrected since: §11.44.
- An unfinished frame starts again when a setting changes: `lregs.gen`, and the gain and offset DACs, which `gen` does
  not count.

### 11.27 Triggers on pulse width and interval

`lc584_smart_set()`, `lc584_ee_read()`, `lc584_std_parse()`, `trig584 width|interval [lt <ns>] [gt <ns>]`, `trig584 edge`, `trig584 std`.

- **Program** (9.3.0's modes PULS_ and INTV_): the comparator gives the sign (inverted for falling edges and, as the chip
  measures the low pulse, for positive pulses); the trigger unit takes the source, with bit 7 of pat_h for widths; lat 0x29 or 0x27; sync 0xC4 for widths.
- **Conditions:** cond 02, 03 (width), 0A, 0B (interval) for "not shorter", "not longer". Two limits take two units: the
  trigger unit has the lower limit and 00, 01 or 08, 09 for inside, outside, qualifier 3 the upper one and 9F;
  valcasc 0x51.
- **Limits from 100 ns to 20 s:** the count n = (t - 13 ns) / 2 ns - 1. The time register holds 0x40 and n mod 16, the
  MTB411's timer (n / 16) x 2 - 1: T1 for the trigger unit, T2 for qualifier 3 [read: `ae404`, the timers' order for
  boards that are not revision B at 0xB1D64]. This answers mst429.md's open question on the extended count.
- **Delay lines:** each unit's stands at 10 ns, by its factory curve: EEPROM records "9614-3 STd1" (trigger unit, DAC E
  address 8) and "STd2" (qualifier 3, address 7). Read once, before the first such trigger. Limits below 100 ns use
  the lines alone: §11.29.
- **Measured** 2026-12-24 (`tools/smart584.py`, firmware 1224-1541, CAL signals on BNC 1), 0 bad: >=, <=, inside and
  outside for widths of 500 ns to 50 us and intervals of 500 ns to 1 ms, both signs, limits 20 % off; a 25 ns pulse is
  under 100 ns. The trigger is 0.2 ns before the end of the pulse or interval (sd 0.06 ns), with the edge trigger's skew.
  ">=" changes over at +1.0 to +3.7 ns, "<=" at -1.8 to +1.2 ns. RIS and Sequence tests: 0 bad.
- **What the first runs showed** [measured]:
  - The delay line's code matters: at 0x2000 the limits do nothing; 0x400 more moves them by 2 ns (-5 ns at 0x400, +7 ns at
    0x1800). Without the EEPROM the code is 0x1000.
  - The chip measures the low pulse: the comparator is inverted for positive pulses.
  - With two limits the condition belongs to the trigger unit and 9F to qualifier 3; the other way round it never triggers.
- **The EEPROM** takes no word address on this board and gives the slave's own address before the data. `lc584_ee_read()` reads
  the ring of 2 KB in one go from wherever it stands and turns it to the header; the first try after a start can find the
  bus busy, the controller's init frees it. Records: E, A, B, C, D, STd1..4 (STd2..4 alike in the parts compared). 10 ns is
  code 0x0D9A (width), 0x0FF2 (interval) for the trigger unit, 0x0DF8, 0x1016 for qualifier 3.
- Open: inputs 2 to 4, other signals than CAL.

### 11.28 Dropout trigger

- `trig584 dropout gt <ns>`, type Dropout in TRIGGER SETUP: triggers the set time after an edge of the chosen slope when no
  other such edge has followed; each edge starts the time again. 100 ns to 20 s.
- 9.3.0's stage 47, TOUT_RE [read]: as the interval trigger of §11.27 (lat 0x27, T1, the interval curve) with cond 0x0E and
  sync 0xC2. Its other two, TOUT_NR and TOUT_STAT, are not used by its menus.
- **Measured** 2026-12-24 (`tools/smart584.py`, firmware 1224-1548, CAL signals on BNC 1), 0 bad: triggers with the time at
  0.8 periods and not at 1.2 (500 ns, 1 us, 1 ms periods, both slopes). For times of 100 to 480 ns the trigger is 0.6 to
  1.0 ns early, sd 0.5 to 0.7 ns: about what steps of 2 ns give (0.58) when the count does not start with the edge [inferred].
  Widths, intervals, RIS and Sequence as before: 0 bad.
- Open: the trigger's place for times over 480 ns, inputs 2 to 4, a signal that really stops.

### 11.29 Trigger times below 100 ns

- Widths from 600 ps, intervals and dropouts from 2 ns, the manual's limits. `trig584 width|interval|dropout` as before.
- **9.3.0** [read: `Mst429_encodeTime` b1720, the curve's choice c802c]: the unit's delay line measures alone and its timer
  is 0. From 10 ns on the time register is 0xA0 and the line stands at the time by the EEPROM's "<100ns" curve; below
  10 ns 0xE0 and the "<10ns" curve. Where the test is "not longer than" (one limit, the upper one of a range, the lower
  one for "outside") the line gets 0.9 ns less, below 10 ns 0.12 ns less.
- The curves are needed: without them `lc584_smart_set()` refuses such a limit (-ENOENT).
- **Measured** 2026-12-24 (`tools/smart584.py` part 4, firmware 1224-1555, CAL signals on BNC 1):
  - Dropouts of 2 to 9.9 ns: the trigger is 0.11 to 0.23 ns early (sd 0.03 at most). 10 to 99 ns: 0.04 ns early to
    0.42 ns late (sd 0.08 at most). Both slopes.
  - The CAL BNC's 25 ns pulse, 27.17 ns wide in the records at the centre: ">=" changes over at +0.33 ns, "<=" at
    +0.14 ns. One and two limits from 0.6 to 1200 ns on it and its 1000 ns period: 18 of 18 right.
  - At levels off the centre the widths do not fit the records: at -1.5 divisions +5.58 and +3.33 ns, at +1.5 divisions
    -2.58 and -4.08 ns. Next point.
  - **Edges and widths against the level** (`tools/edge584.py`, the same pulse, levels as they act by the next point): the
    trigger is 0.08 to 0.17 ns before the rising edge from -2 to +0.5 divisions, 0.10 to 0.19 ns before the falling one
    from +2 to -0.5. So the trigger path is not slower on the steep part. Late, and scattered, only where the edge ends:
    rising +1.84 ns at +1.5 and +3.46 at +2 divisions, falling +1.95 at -1.5 and +10.1 at -2. The chip's width is within
    0.4 ns of the record's from -0.5 to +1 division, +1.85 ns at -1, +3.43 at -1.5, +2.61 at +1.5, +6.25 at +2, +15.0
    at -2. There the pulse is flat: its width in the record changes by 5 to 24 ns a division, by 1 ns at the centre.
  - The widths near the pulse's ends are thus a matter of where on a flat edge the comparator trips: 0.1 to 0.4 divisions
    would do, but not at -2, by the pulse's foot (1.8). Why it is that much is [open]: at +1.5 and +2 divisions the times of the two edges give a narrower pulse than the record,
    the chip a wider one; the hysteresis with the comparator inverted, as for widths, has not been measured. On edges it is
    over twice that of the next point (§11.36).
  - **The level** (`tools/level584.py`, 1 kHz squares of 50 to 1000 mV on each BNC, 50 to 500 mV/div, 6 to 8 points a
    setting, within 0.02 divisions of the lines). Level that acts = scale x level set + centre, plus or minus half the
    hysteresis; means of the four settings, which agree within 0.01 in scale and 0.03 divisions in the centre:

    | Channel | Scale | Centre, div | Hysteresis, div |
    |---|---|---|---|
    | 1 | 1.060 | -0.04 | 0.24 |
    | 2 | 1.056 | +0.13 | 0.24 |
    | 3 | 1.041 | -0.01 | 0.21 |
    | 4 | 1.053 | -0.01 | 0.17 |

    So scale and centre belong to the channel, not to the sensitivity. Coarser settings than 500 mV/div, and finer than
    50, not measured. Corrected by §11.30.
  - The parts from 100 ns on, RIS and Sequence: 0 bad.
- Open: pulses under 25 ns (they need another source), inputs 2 to 4.

### 11.30 Trigger level by channel

- `struct lc584_level`, scale and centre per front end: the code is 8192 + 1000 x (level - centre) / scale for every
  hardware trigger, edge and SMART. Without them, or with values out of range, the nominal code.
- `level584 <1..4> <scale> <centre div> [<half hysteresis div>]` sets them (the last one: §11.36), `level584 default` drops them, `cal save` keeps them: `cal584.bin`
  version 5. Versions 1 to 4 still load, with nominal levels. A firmware from before this refuses a version-5 file: going
  back to one takes the saved version-4 copy too.
- `tools/level584.py` prints the command for the channel it measured. With a correction already in it measures what that
  leaves, and the command holds both.
- **On the scope** 2026-12-24 (firmware 1224-1640): the lines 1.0593 -0.0365, 1.0560 +0.1293, 1.0408 -0.0125 and
  1.0525 -0.0063 for channels 1 to 4, saved and loaded again. Channel 1 with it: scale 0.990 to 1.005, mean 0.999,
  centre -0.009 to +0.016 divisions over 50 to 500 mV/div.
- With the correction in, `smart584.py`, `ris584.py` and `seq584.py` on channel 1: 0 bad. The 25 ns pulse's width
  (§11.29) comes closer off the centre too: at -1.5 divisions +3.33 and +1.55 ns (it was +5.58, +3.33), at +1.5 divisions
  -0.14 and -1.36 ns (-2.58, -4.08); from -0.5 to +0.5 within 0.14 ns.
- Open: channels 2 to 4 with the correction in.

### 11.31 Runt trigger

- A runt crosses a first level and comes back over it without having crossed a second one. The trigger is at its end.
  Positive runts start at the lower level and do not reach the upper one, negative ones the other way.
- `trig584 runt [lt <ns>] [gt <ns>]`, with the width limits of §11.27 and §11.29, or none for any width; `trig584 upper
  <div>` sets the upper level, the level of `trig584 <ch> pos|neg <div>` is the lower one. TRIGGER SETUP: type Runt, "with"
  Level, Width or Edge (docs/20).
- Settings, from 9.3.0's modes 36 to 40: both deciding units on the source with lat 0x39 and pattern bit 7, the trigger
  unit's condition 06 without a limit, else as for widths; the second unit 0x9F; VALCASC 0x51, TRIGCASC 0xA0, sync 0xC4.
  The first level is on the trigger comparator, the second on the validate comparator; both inverted for positive runts,
  as for widths.
- The validate comparator's level line is not measured: it gets the channel's scale (§11.30) and no centre.
- `tools/runt584.py`: the CAL square wave with the second level beyond its end (each pulse a runt) and within it (none),
  both signs, with limits; where the second level acts, at three heights; the 25 ns pulse.
- **On the scope** 2026-12-24 (firmware 1224-1657, scopegui r0.36, channel 1, 200 mV/div): `runt584.py` 0 bad.
  - 500 ns pulses, 11 sets of limits at 4 second levels: 44 of 44 right for positive runts, 44 of 44 for negative. The
    trigger is 0.16 to 0.21 ns before the runt's end, sd 0.03 to 0.05 ns. The 25 ns pulse, positive: 8 of 8.
  - The second level: a positive pulse counts as crossing it from 0.11 to 0.16 divisions beyond the set level, a negative
    one from 0.26 to 0.28, the same at three heights. If the hysteresis is alike both ways, that is 0.2 divisions either
    way and a centre 0.07 off. Not corrected.
  - `smart584.py`, `ris584.py` and `seq584.py` after it: 0 bad.
- Open: channels 2 to 4, other sensitivities, the menu on the panel.
- With the CAL output every pulse is a runt or none is. A single runt among full pulses needs another source.

### 11.32 Slew rate trigger

- An edge that crosses a first level and then a second one; the time between the two is compared with limits as for widths
  (600 ps to 20 s), or none for any time. The trigger is where it crosses the second level. Rising edges go from the lower
  level to the upper one, falling ones the other way.
- `trig584 slew [lt <ns>] [gt <ns>]`; the levels as for the runt (§11.31). TRIGGER SETUP: type Slew Rate, "with" dV, dT or
  Slope (docs/20).
- Settings, from 9.3.0's modes 41 to 45: as the runt's, but lat 0x38, no pattern bit 7, TRIGCASC 0x48, sync 0xC1. The
  comparators are inverted for falling edges. The delay lines have the widths' curves.
- `tools/slew584.py`: the CAL square wave's edges with levels within and beyond it, where the trigger is, and the time
  the chip finds against the records, for several pairs of levels.
- **The order of the levels** [measured 2026-12-24]: the time ends at the trigger comparator, so that has the second level
  and the validate comparator the first one, the other way round than for a runt. Set as for a runt (firmware 1224-1705)
  the chip never triggered on either slope; swapped, on every edge. `lc584_two_levels()` puts both where they belong.
- With both levels at the centre the trigger came out 2.0 ns after the edge, so the position gets 2 ns less for this type
  (`LC584_SLEW_SKEW_PS`); 9.3.0 has a 2 ns value for the slew modes only [read], most likely for the same.
- On the scope with firmware 1224-1705 and `slew584.py` swapping the levels and taking off the 2 ns itself, channel 1:
  - with levels in the signal and beyond it, and 12 sets of limits: 36 of 36 right for rising edges, 36 of 36 for falling
  - the trigger is within 0.6 ns of where the record crosses the second level, up to 3.2 ns late with that level at 1.5
    divisions, where the edge is flat
  - the time reads long. -1 to +1 division takes 0.8 ns in the records; "<=" triggers from 1.4 ns, ">=" up to 1.8 ns
    rising and 3.4 falling. -1.5 to +1.5 takes 3.0 and 3.7 ns; from 5.1 up to 7.0 and from 5.9 up to 8.4.
  - The two limits lie apart because one odd edge of the thousands that pass in a shot is enough: at 1 kHz they are
    about half as far apart. The levels as they act at rest add 0.8 ns at most; the rest is mostly the larger hysteresis on
    edges (§11.36).
- **With the fix** (firmware 1224-1725, scopegui r0.37, 2026-12-24, channel 1): `slew584.py` 0 bad, the same figures. The
  time less the record's, the middle of the two limits: +0.5 ns over 1 division, +0.8 (rising) and +1.6 (falling) over 2,
  +3.1 and +3.4 over 3, +5.0 and +5.3 over 3.6 of the signal's 5. The script checks the first two spans to 2 ns and only
  shows the others. `runt584.py`, `smart584.py`, `ris584.py`, `seq584.py`: 0 bad.
- Open: channels 2 to 4, other sensitivities, the menu on the panel.
- The CAL output's edges take some ns: times above about 30 ns need another source.

### 11.33 Peak detect

- A frame carries every so-many-th sample of the record, so what lies between two points is not seen, and a signal too
  fast for the time base shows as a slow one. With peak detect the frame also has the lowest and the highest of all
  samples for each screen column (docs/20 §2, §7).
- The MNX427s find them while the MTC428 moves the record into the buffer memory (mnx427.md §5.2): the transfer goes in
  one scan count for each column, and after each the CPU reads Min and Max. The read of Min starts the next search. 9.3.0
  does the same for its screen, always (docs/04 §4.6).
- `lc584_acq_transfer_find()` (`sw/model/lc584.c`); `lc584_acq_transfer()` is the same without columns. An input that
  has two or four digitizers gets the extremes of all of them.
- `peak584 [<points>]` takes a record as the wave port's, moves it without and with columns, and compares the extremes of
  every column with all the samples in the buffer memory. `tools/peak584.py` runs it for several records and Channel
  Uses and checks the frames and their times.
- **On the scope** (firmware 1228-1405, scopegui r0.41, 2026-12-28): `peak584.py` 0 bad.
  - 11 records of 2 k to 102 k samples, 10 ns to 0.125 ns, on four, two and one input: every column of every input
    exact, 1.4 M samples compared.
  - The transfer alone takes 0.158 µs a sample, all four digitizers at once. A column adds 14 to 18 µs with four
    digitizers read: the scan count, the poll and eight byte reads.
  - A frame of four channels and 1024 points takes 17 to 20 ms more, whatever the record: 7.5 ms becomes 25 at 10 k, 23
    becomes 42 at 100 k, 90 becomes 110 at 500 k. The screen went from 50 to 25 frames/s at 500 µs/div with 10 k.
  - A 5 kHz square wave at 20 ms/div is a flat line on its lower level without it, as the points lie one period apart,
    and a band over its whole height with it.
  - RIS and Sequence use the same transfer without columns: `ris584.py` and `seq584.py` 0 bad with this firmware.
  - Open: the menu key on the panel by hand.

### 11.34 Histogram for the parameters

- The parameters (docs/24) came from the points of the frame, one sample of many. Now the frame can carry a histogram of
  the samples between the parameters' two cursors: how often each of the 256 codes came up. Extremes, top, base, mean, rms and
  sigma follow from it for every sample; times still need the points.
- The MNX427s count the codes in the same pass that moves the record (mnx427.md §4.2, §5.2). `lc584_acq_transfer_find()`
  stops the transfer at the two ends of the part. At the start it clears the counters (20 µs) and gives the histogram set-up,
  at the end it reads the counters from the lowest to the highest code found and goes back to the plain set-up. The columns
  of peak detect go on through it: the extremes come out of both set-ups.
- An input with two or four digitizers gets the sum of theirs. The ends are then rounded down to a turn of them.
- The request says which points (docs/20 §2). The screen asks before it knows where between two samples the trigger will be,
  so an end can be one point off.
- `peak584 [<points> [<from> <to>]]` checks both: the counts of every code against all the samples in the buffer memory, with
  and without columns. It also compares the record with that of a plain transfer, as a sample lost at a stop would move it.
  `tools/peak584.py` runs it with several parts and checks the frames.
- **On the scope** (firmware 1228-1429, scopegui r0.42, 2026-12-28): `peak584.py`, `ris584.py` and `seq584.py` 0 bad.
  - 11 records on every Channel Use, five different parts: every count, every column and the record itself exact, 1.4 M
    samples compared. So the MNX427s can change over in the middle of a transfer.
  - The transfer takes 0.1 to 2.6 ms longer: the more codes the signal covers and the more inputs, the longer.
  - A frame of 1024 points takes 0.6 to 1.5 ms more (four or two channels), one of 4096 points of one channel 3 ms.
  - 5 kHz, 5 V square wave at 500 µs/div and 20 ms/div: ampl 4.946 and 4.940 V, sdev 2.473 and 2.470 V from 9997 samples.
    From 2 to 7 divisions (12.5 periods, one low half more) the mean is −96 mV, −99 mV expected.

### 11.35 Level crossings for the times

- Period, width, duty cycle and delay (docs/24) come from the points of the frame. The MNX427s can list where a signal crosses
  a level (mnx427.md §4.5, §5.2), so these times could come from every sample.
- `lc584_crossings()` (`sw/model/lc584.c`) searches the record that lies in the buffer memory, by MTC428 command 2, all four
  channels at once. A crossing counts when the signal has left a band around the level on the other side, and it is where
  the level itself was crossed last before that: the rule of `sw/math/wmeas.c`. The CPU then reads the two samples beside each
  crossing and puts it on the line between them.
- The search goes in counts of samples. Before each the CPU writes the word where it starts, and each has one sample
  more than it needs, as the last one of a count is left out. So none is lost.
- A list holds 255 crossings; the parameters take 100 periods at most, 201 crossings. A channel whose list has enough leaves the
  search. The counts are made short enough that a list does not fill on the way; if one does, that channel is done and the
  others start again.
- An input with two or four digitizers is searched in the samples of its first one. The CPU finds the place among all of
  them between two of those.
- `cross584 [<hysteresis %> [<from %> <to %>]]` compares the crossings with a look at every sample. `tools/cross584.py` runs
  it with the CAL signal on several records and Channel Uses, and measures the time.
- When a list fills up, the rest of the count has to run out before the CPU gets at the buffer memory again (mnx427.md
  §5.2). Firmware 1228-1441 and 1228-1445 did this wrongly: the search ended in a bus error, and no record came in until the
  BBB was rebooted. Since 1228-1452 the search also puts the MTC428 and the MNX427s back after an error, and `lc584 init`
  lets a count run out that was left behind.
- A list can also fill up with the very last sample of a count. The MTC428 then reads a count of 0, not busy, but with bit 6 of its
  first byte set (mtc428.md §5.1). Up to firmware 1228-1920 the search took that for the end: a bus error, and no record came in until
  `ad init`, `ad reset 0` and `lc584 init` (seen once, 2026-12-28, in the noise of an open input). Since 1228-2036 bit 6 counts as a
  sample still to go. `cross584` prints how often it was so ("at an end"): 36 and 31 lists in two runs of 200 records of 3000
  samples, and every search came out right [measured].
- An input that is overdriven between its edges has one code there. A record without an edge of it has no level and no
  crossings; that is not an error.
- **On the scope [measured]** (firmware 1228-1452, 2026-12-28, `tools/cross584.py`, CAL signal on channel 1, the generator on
  channel 2): 21 records, 10,000 to 500,000 samples a digitizer, 0.125 ns to 1 µs a sample, one, two and four inputs.
  Every crossing is the one found by a look at every sample. The period of the CAL signal is within one sample over the
  whole record of its nominal value.
- The time of the search, beside the transfer:

  | Samples a digitizer | Inputs | Transfer, ms | Search, ms |
  |---|---|---|---|
  | 5,000 | 2 | 0.9 | 1.2 |
  | 10,000 | 4 | 1.7 | 5.4 to 7.5 |
  | 25,000 | 1 | 4.0 | 4.8 to 5.1 |
  | 100,000 | 4 | 15.8 | 21 to 23 |
  | 500,000 | 4 | 78.5 | 47 to 85 |

  With four inputs and short records most of it goes into 11 to 16 separate scans. A search is worth its time only when
  a time parameter is on the screen.
- In the frames since firmware 1228-1503: WAVE_REQ_CROSS (docs/20 §2), for the time parameters (docs/24 §3). A search that
  fails costs the frame its crossings only; `cross584` prints how many did.
- **Frames on the scope [measured]** (2026-12-28, `tools/cross584.py`, all inputs searched): each of 48,040 points between two
  crossings lies on the side that they say, and the CAL period is within one sample over the record of its nominal value.
  Time of a frame without and with the crossings:

  | Samples of an input | Inputs | Without, ms | With, ms |
  |---|---|---|---|
  | 8,192 | 2 | 6.5 | 7.5 |
  | 10,240 | 4 | 8.4 | 13.3 to 14.6 |
  | 98,304 | 1 | 11.3 | 15.4 |
  | 102,400 | 4 | 24 | 41 |
  | 499,712 | 4 | 136 | 204 |
- The times of the edges (docs/24 §3) come from the samples beside those crossings: `wave_cross_find()` hands `wp_edges_find()`
  a reader for the buffer memory, 8 to 18 samples a call.
- **Edge times on the scope [measured]** (firmware 1228-1534, 2026-12-28, `tools/cross584.py`), the CAL signal on channel 1: the
  mean in frames with 8 to 40 samples a point, in brackets by a look at every sample of other frames (about 12 to 96 edges).

  | ns a sample | Inputs | Bandwidth | Rise, ns | Fall, ns | 20–80 %, ns | 80–20 %, ns |
  |---|---|---|---|---|---|---|
  | 0.5 | 4 | full | 9.83 (9.52) | 9.26 (9.29) | 3.42 (3.31) | 3.39 (3.47) |
  | 0.5 | 4 | 25 MHz | 19.30 (19.23) | 18.74 (18.78) | 12.42 (12.40) | 12.12 (12.11) |
  | 0.25 | 2 | 25 MHz | 19.51 (19.40) | 19.04 (18.65) | 12.53 (12.47) | 12.26 (12.10) |
  | 0.125 | 1 | 25 MHz | 19.51 (19.26) | 18.93 (18.63) | 12.51 (12.46) | 12.18 (12.16) |
  | 2 | 4 | 25 MHz | 19.35 (19.46) | 18.90 (18.79) | 12.40 (12.39) | 12.07 (12.08) |

  For all inputs together they add 3 to 15 ms to a frame of 32,000 to 160,000 samples that has the crossings already.

### 11.36 The trigger on slow edges, and the comparator's hysteresis

Seen on the screen at 5 ns/div (2026-12-28, channel 2, a generator's edge of 12 ns, 2 V/div): the edge crosses the trigger level
1.75 ns before the trigger mark.

- **Measured** the same day (`tools/lag584.py`, firmware 1228-1534): both slopes, full bandwidth, 200 and 25 MHz; the generator
  (5 kHz, ±2.5 V) on channel 2 at 1, 2 and 5 V/div, the CAL signal on channel 1 at 200 mV/div.
- **On an edge the trigger comes when the signal is 0.25 to 0.3 divisions beyond the level**, above it on rising edges and below
  it on falling ones, whether the signal passes at 0.03 or at 0.5 divisions/ns. So it is a hysteresis, not a slow comparator.
- One centre, one hysteresis and one fixed time for a channel fit all edges of 0.05 divisions/ns and more:

  | Channel | Centre, div | Half the hysteresis, div | Fixed time | Left, median | Left, 90 % within |
  |---|---|---|---|---|---|
  | 1 | -0.03 | 0.34 | -0.24 ns | 0.03 ns | 0.16 ns |
  | 2 | -0.02 | 0.29 | -0.08 ns | 0.06 ns | 0.25 ns |

  A time of the comparator's own, dependent on how far the signal is beyond the level, makes the fit hardly better.
- **At rest** the same comparators turn at +0.07 to +0.10 and -0.11 to -0.14 divisions, as in §11.29. There the signal stays for
  50 us and more beside the level, and the noise's peaks do the rest: with the 25 MHz limit, so with less noise, the same
  measurement gives 0.18 divisions either way instead of 0.11 (channel 1). So `level584.py` gives the centre and the scale, but
  not the hysteresis that acts on edges.
- The centre of channel 2 holds at 1, 2 and 5 V/div too, where §11.29 had not measured.
- On steep edges the mark is right: the CAL signal's middle at 2 divisions/ns is within 0.2 ns.
- **It explains most of the slew rate trigger's long times** (§11.32), and those widths near a pulse's ends (§11.29) in kind.
  Between levels moved by 0.34 divisions today's edges on channel 1 take, against the middle of the chip's two limits:

  | Levels | Rising, edge / chip | Falling, edge / chip |
  |---|---|---|
  | ±0.5 div | 0.42 / 0.87 ns | 0.42 / 0.87 ns |
  | ±1 div | 1.04 / 1.60 | 1.13 / 2.41 |
  | ±1.5 div | 5.99 / 5.98 | 6.90 / 7.14 |
  | ±1.8 div | 12.36 / 10.76 | 12.16 / 12.18 |

  Times around 1 ns are still 0.5 to 1.3 ns long [open].
- **9.3.0** [read] has a threshold curve for rising edges and one for falling ones, measured by itself (docs/03 §6), so its level
  is where the signal is when the comparator turns. This firmware has one line through the middle (§11.30).
- **In the firmware** (1228-1855, on the scope since 2026-12-28): `lc584_two_levels()` moves an edge trigger's threshold down by
  half the hysteresis for rising edges and up for falling ones. `struct lc584_level` has it by channel, 0.30 divisions where it is
  not measured; `cal584.bin` version 6 keeps it. Versions 1 to 5 still load, with 0.30. A firmware from before this refuses a
  version-6 file: going back to one takes the saved version-5 copy too. The SMART types keep the middle.
- `tools/lag584.py` fits centre, hysteresis and fixed time itself and prints the `level584` command.
- **On the scope** with it, the same edges (`tools/lag584.py`), the trigger after the record crosses the level set, ns:

  | Channel | Firmware | Mean | Median, without sign | Nine in ten within | Worst |
  |---|---|---|---|---|---|
  | 2, at 1 and 2 V/div | before | +1.30 | 1.12 | 2.26 | 4.47 |
  | | 0.30 for all | -0.13 | 0.14 | 0.25 | 0.52 |
  | | its own values (0.305) | -0.15 | 0.14 | 0.25 | 0.48 |
  | 1, at 200 mV/div | before | +0.74 | 0.18 | 2.65 | 3.30 |
  | | 0.30 for all | -0.14 | 0.23 | 0.28 | 0.34 |
  | | its own values (0.350) | -0.26 | 0.27 | 0.31 | 0.59 |

  - The edge of the first line, rising, 2 V/div, at half a division: +1.58 ns before, now -0.14.
  - The channels' own values are no better than 0.30 for all: what is left is the fixed time. So 0.30 stays, and nothing new
    has to go to the card.
- **The price, small signals** (CAL square waves on channel 1, the level in their middle): the comparator turns at the level, but
  the signal has to go back by nearly the whole hysteresis before it can trigger again. Every sweep of 15 triggered from 0.4
  divisions on without the correction, from 0.8 with 0.20 and from 1.0 with 0.35 (0.30 not measured). Below that the level has to be
  turned towards the upper end for rising edges, the lower one for falling ones. The screen's first setting, half a division
  above the lower end of a signal of 2 divisions, triggers in 40 of 40, with 0.35 in 5.1 ms a sweep instead of 4.0.
- **Very slow signals:** noise turns the comparator early, so the trigger is up to about 0.2 divisions before the level; it was
  0.1 after it.
- `smart584.py`, `runt584.py`, `slew584.py`, `ris584.py` and `seq584.py` with it: 0 bad.
- Open: channels 3 and 4; the SMART types.

### 11.37 Many sweeps a request

- **Why:** a persistence display lives on the number of sweeps. One request a sweep gave 70 to 290 a second (docs/25 §4): about
  3.5 ms each at 5 ns/div with four channels, of which taking and reading the record should need 0.6 [calculated].
- **How** (`WAVE_REQ_BURST`, docs/20 §2; `burst_take()`, `burst_read()`): the first record is armed as always, its ring at the
  start of the MAM424s. When it ends, it is segment 0 of a sequence (§11.25): `lc584_seq_next()` takes its result and starts the
  next ring. That goes on until the number or the time asked for is reached. All of them are read afterwards, the last one first,
  since the frame's histogram and crossings are its own.
- The time counts reading: 160 ns a sample of a digitizer (§11.33), 1 µs a point and 100 µs a record.
- **Waiting for a trigger** has changed for all frames: after 300 µs of polling, the task slept until the next clock tick, up to
  1 ms. Now the MTB411's _ITMB wakes it at the record's end.
- **On the scope [measured]** (firmware 1228-1920, 2026-12-28, `tools/burst584.py`, CAL signal on channel 1, bursts of 20 ms, no
  drawing). Sweeps a second:

  | ns a sample | Samples a point | Points | CAL, Hz | 1 input, bursts | 1 input, single | 4 inputs, bursts | 4 inputs, single |
  |---|---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 3349 | 703 | 1493 | 581 |
  | 0.5 | 1 | 104 | 5,000 | 2292 | 641 | 1255 | 762 |
  | 0.5 | 1 | 104 | 1,000 | 782 | 635 | 604 | 468 |
  | 0.5 | 1 | 1024 | 1,000,000 | 684 | 444 | 202 | 166 |
  | 10 | 1 | 1072 | 20,000 | 627 | 337 | 193 | 162 |
  | 0.5 | 10 | 1072 | 100,000 | 314 | 226 | 150 | 130 |
  | 10 | 10 | 1072 | 2,000 | 278 | 219 | 141 | 125 |

  The gain is large where a record has few points, that is up to 5 ns/div. From about 1000 points on, reading them takes most of
  the time.
- The frames took 21 to 28 ms for the 20 asked for. No two sweeps were the same. Each one's edge lies at its trigger position, at
  most 0.13 points off at 0.5 ns a sample, as in frames of one sweep. The trigger level set 34 times meanwhile: 2241
  sweeps in 66 frames, all with an edge at the trigger. Firmware 1228-2036 gave the same.
- A frame of one sweep takes the AI-64 7.9 ms over USB (1024 points of 10,240 samples, four inputs); of 1800 with and without
  crossings none took more than 24.1. Through an ssh tunnel some take 40 ms more: that is the tunnel.

### 11.38 HBCKC at 32 MHz from an I²C clock generator (in use since 2026-12-29)

- **Why:** the original CPU card drives HBCKC with 32 MHz [measured by the user, 2026-12-26], the adapter with 16. HBCKC clocks
  both MTC428s and, through the fitted 0 Ω link S6502, the buffer memory and the MNX427s [schematic]. A 16-bit read takes
  1002 ns = 16 periods of HBCKC (§11.13), so it should come down to about 680 ns, and the transfer may take half the time
  [calculated].
- **BCK stays at 16 MHz.** The main board divides it by two for the PCD8584 (12 MHz at most), and U11 and U12 run from it.
- **HBCKC and the strobes must come from one source.** On the original both come from one PLL, and the strobes change just after
  an edge of HBCKC. Ours come out of U11 and U10, 22 ns after BCK's edge [simulated, typical]. At 32 MHz that is most of a period,
  so HBCKC's place against BCK has to be set and tried out.

**The chip:** a Si5351A at 0x60 on I2C2, on an Adafruit 2045 breakout (25 MHz crystal). `sw/board/clkgen.c` runs its PLL at
800 MHz and divides that for CLK1 (BCK) and CLK2 (HBCKC); CLK0 is off. HBCKC's delay after BCK goes in steps of 0.3125 ns through a whole
period.

| `clock` | 16 | 20 | 32 | 33 | 36 | 38 | 40 |
|---|---|---|---|---|---|---|---|
| HBCKC, MHz | 16 | 20 | 32 | 33.33 | 36.36 | 38.10 | 40 |
| BCK, MHz | 16 | 20 | 16 | 16.67 | 18.18 | 19.05 | 20 |

BCK is never below 16 MHz: U12's 64 periods have to end a silent access before the GPMC's own time-out (5.11 µs). Above 32 MHz
the parts run faster than LeCroy ran them.

**Wiring** (rev D; U18 and U23 are on the bottom side):

| Breakout | Adapter |
|---|---|
| VIN | U23 pin 8 or P9_3/4 (BBB 3.3 V). **Not 5 V:** the breakout's I²C pull-ups may go to VIN, and the BBB's pins take 3.3 V only |
| GND | U23 pin 4 or P9_1/2, and a ground next to the clock wires at U18 pin 7 |
| SDA, SCL | U23 pins 5, 6, or P9_20, P9_19 |
| CLK1 | U18 pin 1, lifted off its pad (X1 stays, unused) |
| CLK2 | U18 pin 5, lifted off its pad |

**Commands** (`clock`, also over the command port):

- `ad init` looks for the chip first and sets it: as saved in `/sd/clock.cfg`, else 32 MHz with 3.125 ns
  (`CLKGEN_DEF_MHZ`; up to fw 1229-1345 it was 16 MHz with 0 ns). If the chip does not lock, or a setting is saved and the chip does not answer, the bus stays off: without BCK a bus
  cycle never ends and the BBB hangs. Then it proves BCK.
- **The proof** (`adapter_silent_cycle()`, every `ad init`, with X1 too): one write cycle to page 0, where nothing answers, with
  CS0 and WE as GPIOs and BUSY read as an input. With BCK, U12 ends it after 64 periods; without, BUSY stays up, the bus is
  let go after 20 µs and stays off. The CPU never waits for the bus. The first version read through the GPMC with its
  time-out on, and the BBB hung (fw 1229-1146). The cause is not known: BCK was not measured then.
- **`rtems_counter` keeps no time on this BSP:** it goes up by one a call (`bsps/shared/dev/cpucounter/cpucounterread.c`), so a
  delay by it is longer than asked for. Fw 1229-1200 timed the proof with it: "17 ns" were 17 polls, and its limit was 20,000
  polls. Since fw 1229-1345 the proof uses the system clock.
- `clock` shows the setting and BCK measured by the length of such a read (64 BCK).
- `clock <MHz> [<ns after BCK>]` sets both. Without the ns it takes the rate's own, the middle of the good range: 51.25 ns at
  16 MHz, 3.125 at 32, 3.75 at 40; the other rates' are not measured. The clocks end with a whole cycle and stand still for some 15 ms.
- `clock test [<passes>]` writes and reads back registers of the MNX427s, the MTC428 and the MAM424s and 4096 words of each
  channel's buffer memory, and transfers one record again and again. It works with X1 as well.
- `clock scan [<MHz> [<step ns>]]` does that at every delay (32 MHz, 1.25 ns). After a bad one it goes back to the good clock,
  with `lc584 init` if the board does not work there any more. At the end it sets the middle of the widest good run and tests it
  20 times. It never writes to the front ends or to the calibrator latch, whose bit 0 switches the supply off, at a clock under test.
- `clock save` keeps the setting for the next start, `clock forget` deletes it.

**Order of the first run:**

1. Firmware on the scope, nothing changed: `clock test` at X1's 16 MHz. It has to be good.
2. The breakout's four supply and I²C wires only. `i2c scan` has to show 60. `clock 32`, then CLK1 (16 MHz) and CLK2 (32 MHz) with
   a probe, and VIN's regulator output at 3.0 V or more.
3. Power off, U18's two pins lifted and wired. After power-on the start commands run as always; `clock 20` has to measure 20 MHz.
   16 would be X1.
4. Screen stopped, `clock 16`, `clock scan 32`. The time of a read shows whether CLK2 arrives: it has to fall from about 1000 ns.
5. `clock save`, then the tools' tests and the screen.

Until the firmware sets it, a blank chip may put its crystal's 25 MHz on all outputs: the reset values of its registers say so
[AN619, not measured]. The main board is in reset then.

**On the scope, 2026-12-29** (fw 1229-1200, `clock scan`, 1.25 ns steps, two passes a delay, **no probe on the clock lines**):

| BCK/HBCKC, MHz | A buffer read | Good delays | Bad delays |
|---|---|---|---|
| 16/16 | 884 ns (834 to 1003 with the delay) | 42.5 to 58.75 ns; 0 and 1.25 ns alone | 2.5 to 41.25 and 60 to 61.25 ns: MAM424 registers |
| 16/32, two scans | 700 ns | 28.75 (= −2.2) to 8.75 ns | 10 to 12.5 ns: MNX427 registers; 13.75 to 16.25 ns: records; 17.5 to 26.25 ns: MAM424 registers; 27.5 ns: one wrong record in one of the scans |
| 20/40, two scans | 612 ns | 23.75 (= −1.25) to 8.75 ns, and 13.75 ns alone | 10 to 12.5 ns: MNX427 registers; 15 to 22.5 ns: MAM424 registers |

- **In use: 32 MHz with 3.125 ns**, the middle, saved on the card (`32 10`). 900 passes at 2.5 ns, 250 at 3.125 ns and 450 at 40 MHz with
  3.75 ns were good. The BBB and the acquisition board start with it by themselves (`lc-adapterd`), also
  from cold, at the first try (2026-12-29).
- **A probe moves the limits.** With one each on J1 C14 and B31 the scan at 32 MHz was bad from 22.5 to 25 ns only, and its middle,
  8.75 ns, is the last good delay without them. Scan without probes. The probes load U18's outputs, not the breakout's wires, so 10 to
  15 pF from B31 to ground may widen the range [not tried].
- **A wrong MAM424 register** has its two bytes changed over; there was never a bus error.
- **16 MHz with 0 ns, the setting without `/sd/clock.cfg` up to fw 1229-1345, was no good default:** it stands alone between bad delays. The first
  `lc584 init` with it found none of the 32 MAM424s (status 00).
- C14 and B31, both at 16 MHz and about 4 V: HBCKC rises some 3 ns before BCK at 0 ns and 2 ns after it at 3.125 ns [measured by the user],
  so U18's extra gate takes about 7 ns and not the 5 the driver counts with.
- The chip's outputs are at 8 mA, the strongest setting.
- **Without a saved setting** fw 1229-1811 starts at 32 MHz with 3.125 ns, also when the chip was left at 16 MHz [checked: `clock forget`,
  `clock 16`, `reboot`]. The proof's cycle by hand takes 3.6 to 4.2 µs at BCK 16 MHz, 3.25 at 20.
- **Sweeps a second** (`tools/burst584.py`, bursts of 20 ms, no drawing; 16 MHz from §11.37, fw 1228-1920). All its checks were good
  at 32 and at 40 MHz, live acquisition with them:

  | ns a sample | Samples a point | Points | CAL, Hz | Inputs | 16 MHz | 32 MHz | 40 MHz |
  |---|---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 1 | 3349 | 4070 | 4468 |
  | 0.5 | 1 | 104 | 100,000 | 4 | 1493 | 1920 | 2007 |
  | 0.5 | 1 | 104 | 5,000 | 1 | 2292 | 2392 | 2952 |
  | 0.5 | 1 | 104 | 5,000 | 4 | 1255 | 1515 | 1727 |
  | 0.5 | 1 | 1024 | 1,000,000 | 1 | 684 | 944 | 1002 |
  | 0.5 | 1 | 1024 | 1,000,000 | 4 | 202 | 284 | 313 |
  | 10 | 1 | 1072 | 20,000 | 4 | 193 | 267 | 300 |
  | 0.5 | 10 | 1072 | 100,000 | 1 | 314 | 505 | 581 |
  | 10 | 10 | 1072 | 2,000 | 4 | 141 | 202 | 234 |

- With 32 MHz a burst often ends after 14 to 18 ms and not 20: the time it counts for reading (160 ns a sample, 1 µs a point, §11.37)
  is that of 16 MHz. It stays so: a version that learned the real time (fw 1229-1846, not kept) filled the 20 ms and took no more sweeps
  a second (−0.2 % on average, single cases −6 to +6), only fewer frames.
- Not measured: a transfer by itself, and the PCD8584 with BCK at 20 MHz.

**Checked on the PC:** all delays of all rates against a simulated chip (frequencies and edges worked out from the registers,
no change under running outputs, outputs off after a failure), the bus test with wrong bits and bus errors in the simulated board,
and the adapter's netlist with BCK at 20 MHz (`sim.py`, three delay corners).

### 11.39 Several words an instruction, and a shorter pause (2026-12-29)

- **Why:** at 32 MHz a buffer read still takes some 700 ns (§11.38), and a sweep of four inputs and 1024 points is 4096 of them.
- **The pause alone changes nothing.** With 150, 120 and 100 ns between two cycles single reads take 691 ns each [measured]: the
  processor's own way from one read to the next is longer than that.
- **Several words an instruction** (LDR, LDM of 2, 4 or 8 registers) leave the processor out. The GPMC makes a cycle of each word,
  in the order of the addresses, and keeps the pause between them (TRM 7.1.2.3.8.3.7.2). ns a word [measured, `ad words`, 32 MHz,
  81,920 words each, none wrong]:

  | Words an instruction | Pause 150 ns | 120 ns | 100 ns |
  |---|---|---|---|
  | 1 | 691 | 691 | 691 |
  | 2 | 659 | 659 | 627 |
  | 4 | 633 | 633 | 596 |
  | 8 | 633 | 632 | 589 |
  | 16 | 632 | 632 | 585 |

  120 ns gives no more than 150: U11 starts each cycle at an edge of BCK (62.5 ns) [likely, not measured].
- **How short the pause may be** cannot be seen on the scope. When it is too short, U7/U8 drive BD while the board still does, and the data
  stay right. By the netlist (`sim.py`'s models, reads and writes in random order and phase, chips at 0.5, 1 and 1.6 times their typical
  delay) [simulated]:

  | Pause | Board off BD 20 ns after the strobes | 40 ns after |
  |---|---|---|
  | 100, 120 ns | no overlap | no overlap |
  | 80, 90 ns | no overlap | overlap with slow chips |
  | 70 ns | overlap with slow chips | overlap with typical chips |
  | 60 ns | overlap with slow chips | overlap |

  The main board's 74ABT245s let go within some 7 ns, but the time of the logic before them is not known **[verify: BD and _BDS with a
  probe]**. So 100 ns, and not the 80 that may do.
- **In use since fw 1229-1856:** 100 ns, and `bus_read16_burst()` in `lc584_buf_read()`, so for records and traces read sample by sample. It
  takes as many words, up to 16, as the address and the rest allow. Traces that skip samples, registers and the other models still read
  one word at a time (the LC584's traces by DMA since then, §11.40).
- `ad gap [<ns>]` shows or sets the pause (70 to 150 ns, until the next start), `ad words [<passes>]` measures the table above.
- **The clock's delay once more** (`clock scan 32`, no probes): good from 27.5 (= −3.75) to 8.75 ns; 27.5 was once bad in §11.38. 3.125 ns stays.
  A read in blocks takes 603 ns there, 700 before.
- **On the scope** (fw 1229-1856, 2026-12-29, `tools/burst584.py`): all checks good. Sweeps a second against fw 1229-1811, both at 32 MHz:

  | ns a sample | Samples a point | Points | CAL, Hz | Inputs | Before | Now |
  |---|---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 100,000 | 1 | 4070 | 4331 |
  | 0.5 | 1 | 104 | 100,000 | 4 | 1920 | 2148 |
  | 0.5 | 1 | 1024 | 1,000,000 | 1 | 944 | 941 |
  | 0.5 | 1 | 1024 | 1,000,000 | 4 | 284 | 318 |
  | 10 | 1 | 1072 | 20,000 | 1 | 854 | 922 |
  | 10 | 1 | 1072 | 20,000 | 4 | 267 | 303 |
  | 0.5 | 10 | 1072 | 100,000 | 4 | 221 | 220 |
  | 10 | 10 | 1072 | 2,000 | 4 | 202 | 205 |

  One run each; the same case differs by several per cent from run to run. The first case of the run (1 input, 2 MHz) gave 3205, against 4130 to
  4150 in two earlier runs that day and 3669 in a third [not looked into].

### 11.40 The samples by the DMA controller (2026-12-30)

- **Why:** §11.39's reads of several words an instruction only help where every sample is read. A trace that skips samples still took 691 ns
  each: the processor's own way from one read to the next.
- **How:** one channel of the AM335x's EDMA3 (`sw/board/edma.c`), started by hand, one transfer of n elements at a fixed distance on TPTC0.
  A sample is the high byte of its word (BD15..8), and that is the GPMC's even byte: elements of one byte come out packed, as signed
  codes. The first, stale word is read by the processor before (§11.18), the destination is uncached memory.
- **ns a sample** [measured, `ad dma`, 32 MHz, 100 ns pause, set-up included; bytes and words alike, none wrong]:

  | Samples | Which | Processor | DMA |
  |---|---|---|---|
  | 1024 | every one | 589 | 567 |
  | 1024 | every 2nd, every 10th | 691 | 567 |
  | 104 | every one | 598 | 586 |
  | 104 | every 2nd, every 10th | 697 | 586 |

  So the controller has its next read waiting before the last one ends, also for single bytes at a distance. 567 ns is 9 periods of BCK, and
  §11.39's netlist gives 558: what is left is the adapter's and the board's own time. The set-up costs 2 µs.
- **In use since fw 1229-1940:** `lc584_rec_read()`, so every trace and record of the LC584, by `bus_read_high()`: a page of 128 KB at a time,
  from 100 samples on when every one is read and from 20 when some are skipped; fewer, and all of the other models, by the processor.
  When the controller reports an error or 200 ms pass, the read is done again by the processor, and so are all after it until the
  next start. The processor waits for the transfer; it is not free for other work yet.
- `ad dma [<passes>]` measures the table above, `ad dma off` and `on` choose the way for traces. `lc584 rec` compares words with DMA on one
  record: 4000 points each of every 2nd, 7th, 10th and 100th sample, all the same. `clock test` and `clock scan` read half of their blocks by DMA.
- **The clock's delay with DMA** (`clock scan 32`): good from 27.5 (= −3.75) to 8.75 ns, as in §11.39.
- **Sweeps a second** on the scope, DMA off and on in turn, twice 0.7 s each (2026-12-30, bursts of 20 ms):

  | ns a sample | Samples a point | Points | Inputs | Processor | DMA |
  |---|---|---|---|---|---|
  | 0.5 | 1 | 104 | 1 | 4377, 4532 | 3332, 4537 |
  | 0.5 | 1 | 104 | 4 | 2175, 2187 | 2196, 2269 |
  | 0.5 | 1 | 1024 | 1 | 1055, 1060 | 1020, 1031 |
  | 0.5 | 1 | 1024 | 4 | 317, 311 | 326, 325 |
  | 0.5 | 10 | 1072 | 1 | 505, 504 | 510, 554 |
  | 0.5 | 10 | 1072 | 4 | 192, 218 | 236, 250 |
  | 10 | 1 | 1072 | 1 | 928, 955 | 982, 929 |
  | 10 | 1 | 1072 | 4 | 309, 307 | 317, 322 |
  | 10 | 10 | 1072 | 1 | 418, 413 | 444, 443 |
  | 10 | 10 | 1072 | 4 | 202, 191 | 226, 226 |

  Four inputs with skipped samples gain some 15 %, four with every sample 2 to 4 %, one input with every sample nothing that stands out from
  the runs' own differences. The 3332 is one slow run early in the test; §11.39 had one too (3205), without DMA [not looked into].
  `tools/burst584.py`: all checks good.

### 11.41 50 Ω, Grounded and the probes' coding rings (2026-12-30)

- **Settings:** `vert <n> <V/div> dc50|gnd` besides `dc` and `ac` (docs/20 §2). 50 Ω goes from 2 mV to 1 V/div, /10 from 100 mV/div on.
  Front-end words of input 1: `104d02` (50 Ω /1), `102d02` (/10), `106c02` (Grounded: neither path connected, the 1 MΩ amplifier clamped).
- **Overload:** the overload word is read every 30 ms while an input is at 50 Ω. A hit grounds that input, and the screen shows OVERLOAD.
  The watch needs the command lock, so a long command delays it. The `reboot` command grounds inputs that are at 50 Ω before the reset.
  No false alarm in the measurements below. A real one was not tried: it takes more than 5 V into 50 Ω. That the board drops the path by
  itself is from the manuals of the LC554/LC564 and the 9374 (chips/lc584/max549.md), not measured here [open].
- **Zero and offset** [measured, `tools/lz584.py`, 8 gain codes on each input, nothing driving them]:
  - An offset code moves the trace as far as at 1 MΩ, the other way: ratio -0.974 to -0.990 against the 1 MΩ path measured in the same
    run with the BNC open, -0.988 to -1.004 against the table of §11.20. The two differ by 1.3 % [cause open].
  - zero(50 Ω) = K + zero(1 MΩ) / ratio, with one K for an input: within 11 codes over all three gain steps, with the 1 MΩ zeros measured
    in the same run. /10 and Grounded move it by less than 1.5 codes on average, 3.5 at most.
  - The word 9.3.0 uses for Grounded (ctrl9 and ctrl1 on) keeps the offset DAC's effect and the zero of the 1 MΩ path, within 1 count at
    50 mV/div. So the scope can find its 1 MΩ zeros by itself, whatever is on the BNC (§11.42).
  - Sensitivity: the EEPROM has volts per offset code for both paths, so the ratio gives the 50 Ω path's factor: 0.955 to 0.957 at /1, 9.25 to
    9.27 at /10. It moved by 0.3 % between two runs.
- **With a signal** [measured, input 2, `lz584.py HOST --cal 2`]: the CAL BNC's DC step at 50 Ω over the same step at 1 MΩ, both with the same
  number of divisions. A source of 50.0 Ω would give 0.5:

  | 50 Ω V/div | Step, open | Path | Ratio |
  |---|---|---|---|
  | 1 V | 0.9 V | /10 | 0.4943 (a step of 14 counts only) |
  | 500 mV | 0.9 V | /10 | 0.5038 |
  | 200 mV | 0.9 V | /10 | 0.5047 |
  | 110 mV | 0.9 V | /10 | 0.5066 |
  | 95 mV | 0.9 V | /1 | 0.5083 |
  | 50 mV | 0.4 V | /1 | 0.5046 |
  | 20 mV | 0.15 V | /1 | 0.5045 |
  | 10 mV | 0.05 V | /1 | 0.5032 |

  So 50 Ω reads some 1 % more than half, 1 V/div apart. That is the source's or the path's: a source of 49.1 Ω would do it, its own
  tolerance is not known. Left as it is.
- **Inputs 1, 3 and 4 with the signal** [measured the same day, firmware 1230-1759, the same steps]:

  | Input | 1 V | 500 mV | 200 mV | 110 mV | 95 mV | 50 mV | 20 mV | 10 mV | Mean without 1 V |
  |---|---|---|---|---|---|---|---|---|---|
  | 1 | 0.5042 | 0.5025 | 0.5055 | 0.5052 | 0.5048 | 0.5033 | 0.5067 | 0.5040 | 0.5046 |
  | 3 | 0.4947 | 0.5072 | 0.5029 | 0.5067 | 0.5079 | 0.5044 | 0.5018 | 0.5038 | 0.5050 |
  | 4 | 0.5001 | 0.5110 | 0.5043 | 0.5017 | 0.5070 | 0.5047 | 0.5053 | 0.5029 | 0.5053 |

  Input 2's mean is 0.5051. All four read the same 1 % high, so the cause is common to them: the CAL output with 49 Ω, or an error of the
  method in all four paths [open]. Grounded, 0.9 V at the BNC moves the traces by 0.35 mV at most, at 100 mV/div.
- **Grounded holds:** a 0.9 V step at the BNC moves the trace by 0.02 mV at 2 mV/div, and 1 V of 1 MHz square wave adds nothing to the noise.
- **Kept** by `lz584` and `cal save`, file version 7. Older firmware does not read it; `/sd/cal584.v5` is the file from before.
- **Where the trace lands** (`lz584.py HOST --check`): 23 settings on each input, offsets -2.5, 0 and 2.5 div: at most 0.10 div off.
- **The 1 MΩ zeros of the table are old:** 0 V was up to 20 codes from them. A code is a count at 2 mV/div, so input 4's 15 codes are 0.47 div
  there; nothing at 50 mV/div and up. §11.42 corrects them.
- **Coding rings:** ADC0858 inputs 0 to 3 are BNC 1 to 4 for input 1 [measured; the others by order]. Read twice a second. A PP006 on input 1 reads
  194 or 195 (x10: 174 to 204), an empty BNC 253. Two equal readings set the attenuation; the screen's V/div, offset, level and measurements are
  then those at the probe's tip. 90 scans, none failed. Noise at 2 mV/div is the same with the scans as before them: 2.7 to 3.1 counts rms.

### 11.42 The inputs' zeros by the scope itself (2026-12-30)

- **The drift** [measured, all inputs shut off by the clamp, against the VAR table of 2026-12-14, 8 gain codes at x1, x2 and x5]: 0 V has moved
  by about the same number of offset codes at every gain: +9, +17, +13 and +23 for inputs 1 to 4, within some 3 codes at x5. Where a code
  is less than 0.1 count the figures scatter more, which does not matter there. The attenuator (/1, /10, /100) makes no difference.
- With the clamp the zero is 2 to 4 codes from that of an open input at DC 1 MΩ: 0.1 div at 2 mV/div. A driven input was not compared [open].
- **How:** `lc584_zero_run()` closes the clamp of the inputs' 1 MΩ amplifiers and leaves their coupling and attenuator relays alone; an input at 50 Ω or
  Grounded goes to our Grounded. At x5 it looks for the offset code of 0 counts at three gain codes, for all inputs at a time, and
  keeps the mean of the last two against the table: `zshift`, one number for an input and path. Then every setting comes back with it.
  It is not kept in the calibration file. The 1-2-5 settings now take the VAR table's zeros too, once there is a shift.
- **When** (as OM 12-19, "Automatic Recalibration"): an input's first time on a path, 0.5 s after its last `vert`; when the board's NTC is a degree
  from the last time, a minute later at the soonest; every hour (since firmware 1230-1759 as in §11.46). Not during a sequence or roll, but before one that begins. An input set
  by hand (`lc584 fe`, `gain`, `offset`) is left alone until its next `vert`. A trigger in those 0.1 to 0.2 s is missed.
- `zero584` shows the shifts, `now`, `auto on|off`; `clear` goes back to the tables' zeros, for the tools that measure those tables (`lz584.py` does it).
  On the screen: UTILITIES > SPECIAL MODES > Auto Recal, and the System status page.
- **On the scope** (fw 1230-1215, `tools/zero584.py`, 25.9 °C): ten runs agree within 1.6 codes; 39 to 207 ms each. Inputs 3 and 4 open, the trace's
  distance from its place in div, with the tables' zeros and with those found:

  | V/div | 2 mV | 3.1 mV | 5 mV | 10 mV | 50 mV | 100 mV | 1 V | worst of 13 |
  |---|---|---|---|---|---|---|---|---|
  | 3, DC 1 MΩ, tables | -0.017 | +0.142 | +0.048 | +0.031 | +0.013 | +0.065 | +0.060 | 0.142 |
  | 3, DC 1 MΩ, found | +0.005 | -0.126 | -0.103 | -0.053 | -0.005 | -0.017 | -0.020 | 0.126 |
  | 4, DC 1 MΩ, tables | +0.546 | +0.422 | +0.202 | +0.092 | +0.015 | +0.108 | +0.113 | 0.546 |
  | 4, DC 1 MΩ, found | -0.011 | -0.092 | -0.030 | -0.048 | -0.016 | -0.043 | -0.034 | 0.092 |

  At 50 Ω nothing to gain on that day: worst 0.060 div before, 0.074 after (the table was half a day old). An open input needs 0.15 s after
  the attenuator's relays before it can be measured at 2 mV/div; without that wait it read 0.28 and 0.41 div there.
- **After the clamp opens** [measured, fw 1230-1205]: a driven input (the CAL BNC, 10 mV/div) is back at once, within 0.01 div at DC and
  0.07 div AC coupled. An open one at 2 mV/div is 0.4 div off at DC, 0.1 div after 60 ms, and off the screen AC coupled, 0.1 div after
  100 ms. So nothing is acquired for 100 ms after a run with an input at DC 1 MΩ, 150 ms with one at AC 1 MΩ (fw 1230-1215). The first
  frame of an open input at 2 mV/div is then still 0.10 to 0.16 div from where it settles, against 0.4 div and off the screen.
- With CAL on input 2, the run that was due came once and first, before plain frames (the picture stands for 0.27 s), a sequence of
  10 segments and a roll, and all three worked [measured]. A change of temperature: in the first 3.3 minutes after a
  cold start, the board going from 12 to 19 °C, it ran 7 times without a failure, the last at 19.0 °C [measured 2026-12-30]. Not
  tried: the hourly run, RIS [open].
- **Runs that fail** [measured the same day, fw 1230-1544]: one of the first 13 automatic runs did not find the zeros of inputs 1 and 4
  (`-ERANGE`), and 5 of 100 by hand. The old zeros stay then, and it tried again after a minute only if the temperature asked for
  it. The cause is noise: all inputs had to settle to 1 code in the same pass, within 40 passes, and with a noise of 0.9 codes a
  pass that fails in 5 % of the runs [simulated]. The good runs took 75 to 267 ms, their zeros' sd is 0.44 to 0.51 codes.
- **Drift over a warm-up** [measured the same day]: from 19.0 to about 25 °C the zeros of inputs 1, 3 and 4 moved by 4 to 5 codes per degree
  of the board. Then they went on with the board nearly steady: inputs 1 and 4 by 8 and 6 codes from the run at 24.4 °C to the
  one at 24.7 °C (0.27 and 0.21 div at 2 mV/div, a fifth of that at 10 mV/div). The front ends lag the board's NTC, so its
  temperature alone does not say when a run is due; the reading itself went from 25.4 to 24.7 °C in 90 s.
  Changed after it: each input settles by itself, twice running within 1 code, and a run that failed is repeated after a minute. The
  host test has levels that wander by 0.9 codes: 300 of 300 runs find all four, and the code before fails it. On the scope (fw 1230-1759)
  0 of 100 runs failed, in 79 to 127 ms, with the zeros' sd at 0.50 to 0.57 codes and their means within 0.6 codes of those before.

### 11.43 ProBus: the AP020 FET probe (2026-12-30)

- **How the probe says what it is:** its coding ring gives ADC0858 code 20, window 13 of the 9.3.0 table, "ask over the bus" [measured, input 3]. The
  bus is the input's own: PCD8584 bus 0 to 3 for BNC 1 to 4 [read; bus 2 = BNC 3 measured]. The controller answers a bus only
  after its initialisation there; before that a read of its status gives a bus error [measured].
- **In the probe:** an EEPROM at address 0x50 (7-bit) with records of type, length and data, and two PCF8574 ports. The records used here:

  | Type | What | This AP020 |
  |---|---|---|
  | 0x01, 0x04 | name, serial number | AP020 |
  | 0x11 | attenuation | 10 |
  | 0x15 | highest V/div at the BNC | 0.1 (1 V/div at the tip) |
  | 0x21 | offset DAC: volts at code 0, volts a code | 2.3925, 73.04 µV |
  | 0x22 | offset range at the BNC | ±2 V (±20 V at the tip) |
  | 0x24 | offset port: protocol, two addresses, latch open and closed | 1; 0x23 and 0x21 (7-bit); 1, 0 |
  | 0x34 | control byte by coupling, after one unused byte | DC 0x10, Grounded 0x00, AC 0x42 |
  | 0x36 | couplings | DC 1 MΩ, AC 1 MΩ |
  | 0x41 | delay | 7.7 ns (not used here) |

- **Offset and coupling** [read; DC and the offset measured]: the code is (volts at the BNC - zero) / step, its low 16 bits. Four one-byte writes: the
  high byte to the data port, the control byte with the latch open and with it closed to the other port, the low byte to the data port.
- **The scope's side** [read]: the input is at 50 Ω for DC and AC, with no offset of its own; Grounded is the input's. ±12 V are always on
  the connector. After power-up the ports are all ones: the output is then above +2 V at the BNC, so an AP020 needs this to work at all [measured].
- **First test by a script** (input 3, tip open, 50 mV/div at the BNC): offset 0 gives +1.3 mV at the BNC, +1 V at the tip +101.0 mV, -1 V -98.7 mV: 1 V
  moves the trace by 99.6 and 100.0 mV. Noise 1.55 mV rms at the BNC, 15 mV at the tip.
- **In the firmware:** `sw/model/probus.c`. Twice a second the ring is looked at; code 13 twice in a row and the EEPROM is read, the coupling and
  offset of the last `vert` go into the probe, and the input to 50 Ω. Taken off, the input goes back to 1 MΩ with the same settings. `vert`
  is as without a probe, `dc50` being DC; a V/div above the probe's highest becomes that. Not during a sequence or roll. Nothing is ever written to the EEPROM:
  `pcd8584_write()` refuses its address. AP021 and AP022 are the same class in 9.3.0 and are taken too [not tried]; other ProBus
  probes show their name and are left alone.
- `probe584` lists the probes, `rom <n>` prints the EEPROM as read, `again` reads them anew (an AP020 changed for another within a second).
- **On the scope** (fw 1230-1309, `tools/probe584.py`, tip open, 25.9 °C): recognised after the start of the adapter. With offsets of -3, 0 and 3 div the trace is
  within 0.05 div of its place at DC and AC and 0.09 div Grounded, from 50 mV to 1 V/div at the tip, already in the first frame. Noise in mV rms at the
  tip:

  | V/div at the tip | 50 mV | 100 mV | 200 mV | 500 mV | 1 V |
  |---|---|---|---|---|---|
  | DC | 2.8 | 3.5 | 5.9 | 14.5 | 28.1 |
  | AC | 3.8 | 3.9 | 6.2 | 14.2 | 28.1 |
  | Grounded (the scope's part) | 2.3 | 2.9 | 5.6 | 13.4 | 28.0 |

- **With a signal** (fw 1230-1315, `tools/probe584.py HOST 3 --cal`): the tip on the CAL BNC, whose DC level goes up by a known step:

  | V/div at the tip | 1 V | 500 mV | 200 mV | 100 mV |
  |---|---|---|---|---|
  | Step of the CAL BNC | 900 mV | 900 mV | 450 mV | 150 mV |
  | Read | 905.2 mV | 906.0 mV | 452.5 mV | 151.9 mV |
  | Ratio | 1.006 | 1.007 | 1.006 | 1.013 |

  A 1 kHz square wave of 1 V reads +3 to +1013 mV at DC and -504 to +509 mV at AC. It was in every one of some 3500 frames, among them those right after
  changes of V/div, offset, coupling and a zero run.
- **Put on and off while the scope runs** [measured, input 3]: off, the input is back at 1 MΩ and gets its zero (§11.42); on again, the probe is read and set.
  The screen says "AP020 removed" and "AP020 x10".
- **On the screen:** the V/div at the tip, COUPLING without 50 Ω, "Probe sensed: AP020 x10".
- **Offset:** the screen's knob goes to the probe's own ±20 V at the tip, 1000 divisions at 20 mV/div; an input without such a probe ends at ±10 divisions. With the
  probe the offset keeps its volts when V/div changes, without it its divisions, as before. So a ripple on a supply: -5 V at 1 V/div, then turn V/div
  up. `probe584` gives the limit as its last number, the header's `offset_div` is what the DAC has (73 µV a step, 0.7 mV at the tip).
- **The offset against a known level** (fw 1230-1331, scopegui r0.58, the tip on the CAL BNC, an offset of minus its DC level):

  | V/div at the tip | Offset | CAL BNC | Read | Trace off the middle | Offset changed by | Trace moved by |
  |---|---|---|---|---|---|---|
  | 100 mV | -10 div | 1000 mV | 1012.4 mV | +0.13 div | 20 mV | 20.5 mV |
  | 50 mV | -20 div | 1000 mV | 1007.7 mV | +0.17 div | 20 mV | 20.2 mV |
  | 20 mV | -25 div | 500 mV | 506.6 mV | +0.35 div | 10 mV | 10.2 mV |

  Offsets above 1 V at the tip are not measured: they need a higher known voltage [open].
- **The trigger level's volts** on the screen now have the offset in them, on every input: `level584.py` found the level at the same place on the screen with
  offsets of -2.5 to +0.5 div (§11.30), so the source's voltage there is (level - offset) x V/div.

### 11.44 The trigger's mark by input and channel use (2026-12-30)

- **Seen** below 1 ns/div (§11.26): the record crosses the trigger level after the mark by a time that is the same on rising
  and falling edges, 0.15 to 0.41 ns on channel 3. §11.24's table for input 1 has the same in it: 125 ps with four inputs at
  2 GS/s, -95 with two at 4 GS/s, 30 with one at 8 GS/s, all with a spread of about 20 ps. `LC584_TRIG_SKEW_PS` (§11.23) is one
  number for all of them.
- **Why it depends on both** [inferred]: the input, because its comparator and its samples have paths of their own; the channel
  use and rate, because each interleave set has other digitizers and delay codes (§11.12, §11.24).
- **In the firmware:** `r->late[input][set]`, ps, added to the trigger's place in `to_start()`, so for frames, RIS, Sequence and
  bursts alike. The sets are those of `ilv584`, and `4` for four inputs below 2 GS/s, which has none. The input is the
  trigger's source; the other traces of the frame move with it. `late584 [<1..4> <set> <ps> | default]` shows and sets
  them, `cal save` keeps them: `cal584.bin` **version 8**, 56 bytes more. Versions 1 to 7 still load, with no correction. An
  older firmware refuses version 8: keep the version-7 copy (tools/lc584_proto/calibration/2026-12-30).
- `tools/late584.py HOST CH [--x10] [--set]` measures an input with the CAL signal, both slopes in each set and with two
  inputs each partner, sets the times and measures again.
- **On the scope** (firmware 1230-1453; the CAL signal by cable, on input 3 through the AP020; 60 edges a slope). The times, ps:

  | Input | 4, 2 GS/s and RIS (`4f`) | 4, slower (`4`) | 2, 4 GS/s (`2f`) | 2, slower (`2`) | 1, 8 GS/s (`1ff`) | 1, 4 GS/s (`1f`) | 1, slower (`1`) |
  |---|---|---|---|---|---|---|---|
  | 1 | 241 | 309 | 14 | 90 | 137 | 110 | 87 |
  | 2 | 240 | 296 | 54 | 116 | 179 | 149 | 130 |
  | 3 | 351 | 430 | 80 | 139 | 201 | 174 | 163 |
  | 4 | 300 | 346 | 55 | 93 | 178 | 152 | 133 |

  - With them set, both slopes' mean is within 5 ps in most sets and 23 ps in all. The largest are two inputs at 2 GS/s,
    where the partner decides which pair of digitizers an input gets: 40 to 45 ps between them on inputs 2 and 3.
  - The same at 10 to 100 mV/div (20 to 100 at the tip): within 22 ps. What is left of the hysteresis puts each slope
    up to 36 ps to its side.
  - RIS and 8 GS/s, 90 ps apart in §11.26, are now within 20 ps (input 4, `tools/fast584.py`).
  - Input 3 the same after a restart of the adapter (351 and 199 ps against 351 and 201), and within 5 ps over a minute. But
    some 4 minutes after the scope was switched on all its times were 65 ps longer: the warm-up.
  - **Warm-up** [measured 2026-12-30, input 2 through the AP020, both slopes' mean, after 65 minutes switched off]: the edge comes
    187 ps after the mark 1.6 minutes after the start and 121 ps after 3.2 minutes, against 32 ps 12 minutes after a start (one
    input at 8 GS/s: 181, 110 and 19). That fits an exponential of 175 s within 2 ps, and gives 70 ps at 4 minutes, as seen on
    input 3. So less than 10 ps is left after some 10 minutes [from the fit]. Not corrected: 0.16 ns is a division only at the
    fastest time bases. Run `tools/late584.py --set` 15 minutes after the start or later.
  - Saved, `cal584.bin` version 8 (tools/lc584_proto/calibration/2026-12-30b).
- **The SMART types with it** [measured 2026-12-30, input 1, firmware 1230-1544, 18 minutes after the start]: `smart584.py`, `runt584.py`
  and `slew584.py` 0 bad. At 1 GS/s the mark of width, interval and runt is 0.08 to 0.14 ns after the pulse's end (sd 0.05), where
  it was 0.16 to 0.21 ns before it without the times (§11.27, §11.31): these types come some 0.1 ns later than the edge trigger. Dropouts
  below 10 ns at 2 GS/s: 0.02 to 0.11 ns after their time.
- Not measured: the SMART types on inputs 2 to 4, other inputs' traces against the trigger's.

### 11.45 All segments of a sequence without the margins (2026-12-30)

- A segment has more points than the screen's 10 divisions: 1 % on both sides, and at the fastest time bases 16 points each for
  the interpolation (docs/20 §3). The frame of all segments put them all into a segment's share: at 200 ps/div 49 points for
  the 16 on the screen, so a segment looked three times as long as it is. At 50 ns/div and slower it is 2 to 5 %.
- A request of version 2 now says which points are the screen's, for the trigger at the point asked for (`hist_from`,
  `hist_to`; `seq_points()` in sw/ui/ui.c). The adapter moves them with each segment's own trigger (`wave_seq_part()`). An older
  firmware ignores them, and a request without them (`tools/seq584.py`) gets all points as before.
- Many segments, of which only the minimum and maximum are shown: where the margins are more than a sixth of the screen's
  points the adapter reads the points themselves, as the MNX427s' extremes are over all samples.
- `tools/overview584.py HOST [CH] [--x10]` compares each segment's share with that segment's own frame.
- On the scope 2026-12-30 (firmware 1230-1544, scopegui r0.60), CAL on channel 2 through the AP020: 0 bad at 8, 4 and
  2 GS/s with 10, 100, 600 and 3000 segments (up to 16 segments compared in each). The frame of all segments takes 2 ms for 10
  segments, 0.3 s for 3000 at the fastest time bases and 0.64 s for 3000 at 10 ns/div. The screen at 200 ps/div and 1 ns/div
  shows each segment's edge in the middle of its share.

### 11.46 How often the zeros are found again (2026-12-30)

- **The question** (user): the original firmware recalibrates about every minute; it should follow the board's temperature and the time since
  the start. 9.3.0 starts a run at every step of the temperature reading, some 0.4 °C (docs/03 §2). Ours did at 1 °C and every
  hour. Neither knows that the front ends lag the board (§11.42).
- **The rule** (`struct lc584_zero_plan`, `lc584_zero_wait()`; for each input and path): two runs give the drift, in offset codes a second. The next one
  is due when this drift would make 0.05 div at the V/div in use, after at most twice the time between the last two, from a minute to an
  hour. A board 2 °C from the last run makes one due at once, and one that failed is repeated after a minute. The input that is due
  first takes the others along.
- Runs sooner than half the time before, by hand or for the temperature, count for the drift only if they moved by 2 codes or
  more: the runs' own noise is 0.5 codes.
- **Simulated** with a warm-up like the one measured, front ends 5 minutes behind the board, 5 codes per °C, moving air of
  ±0.7 °C at the sensor; runs, and the largest error in div:

  | Rule | V/div | 0-20 min | 20-60 min | 1-3 h |
  |---|---|---|---|---|
  | this one | 2 mV | 20, 0.19 | 10, 0.06 | 3, 0.03 |
  | | 10 mV | 11, 0.06 | 3, 0.03 | 2, 0.01 |
  | | 50 mV | 7, 0.02 | 2, 0.02 | 2, 0.00 |
  | 1 °C and an hour | 2 mV | 9, 0.49 | 6, 0.28 | 31, 0.07 |
  | | 10 mV | 9, 0.10 | 6, 0.06 | 31, 0.01 |

  With the room 5 °C warmer within half an hour, 2 mV/div is off by up to 0.25 div until the runs have caught up.
- `zero584` shows each input's drift in codes a minute and the time from its last run to the next. Host test: `test_lc584_zero_plan()`.
- **On the scope** 2026-12-30 (firmware 1230-1759, warm, the board between 25.2 and 25.8 °C): after a restart and 100 runs by hand the scope
  waited 1, 2.4 and 4.8 minutes, then set 9.6, with drifts of 0.1 to 0.7 codes a minute. Not seen yet: the runs over a cold start, and an
  hour between two.

### 11.47 The trigger couplings

- **Menu:** TRIGGER SETUP, coupling: DC, AC, LFREJ, HFREJ, HF, one for each source, as the operator's manual has it (docs/20 §7).
  HF is AC with the comparator's `_WINDHF` mode 1 [read, docs/05 §3.3], for rising edges of the edge trigger alone; a SMART
  trigger takes AC instead. The software trigger has no coupling.
- **Command:** `trig584 <1..4> pos|neg <level div> [dc|ac|lfrej|hfrej|hf]`, DC if none is given; `trig584 cpl <coupling>` changes
  it for the present source. Model: `enum lc584_tcpl`, `lc584_trig_set()`; the control words' low bytes are 0x02, 0x01, 0x00,
  0x08 and 0x41, with 0x30 for falling edges.
- AC, LFREJ and HF take the signal's mean away, and the front end's offset with it: their level counts from there.
- 9.3.0 measures the zero of AC and LFREJ, and a line of its own for HFREJ [read, docs/05 §3.4]. This firmware takes the line of DC
  (§11.30) for all of them. `tools/tcpl584.py HOST CH` measures how far off that is, the filters' corners, the trigger's delay and
  the smallest signal, with the CAL output on the channel's BNC.
- **On the scope** (2026-12-30, firmware 1230-1938, scopegui r0.65, channel 4, 200 mV/div, square waves of 2 divisions; the levels'
  middle measured with the wave's middle at 0 and at +2 divisions):

  | Coupling | Levels' middle, off by | Filter | Trigger after the rising edge's middle | Smallest wave at 1 MHz |
  |---|---|---|---|---|
  | DC | +0.03, +0.01 div | none | +0.01 ns | 0.8 div |
  | AC | -0.03, -0.03 | not seen from 500 Hz on | +0.03 ns | 0.8 |
  | LFREJ | +0.03, +0.01 | high-pass, 3.2 to 3.3 us, 48 to 50 kHz | 0.00 ns | |
  | HFREJ | -0.08, -0.05 | low-pass, 3.8 to 4.3 us, about 40 kHz | +2.04 us | |
  | HF | +0.06, +0.06 | not seen from 500 Hz on | +0.04 ns | 0.2 |

  - DC's line does for all of them: no zeros of their own needed.
  - The manual has 50 kHz for both filters, but for LFREJ of this series 100 MHz, which it is not.
  - **HFREJ's delay** is the filter's: the edge is 2 us before the trigger mark, so at 200 ns/div and faster it is left of the
    screen with the trigger in the middle.
- **HF has no hysteresis:** it answers to levels up to 0.3 divisions beyond the wave, there at any time (noise). In firmware 1230-1923, with the
  threshold moved down by half the hysteresis, as for the other couplings (§11.36), level 0 triggered on falling edges as often as on
  rising ones, at 10 kHz to 2 MHz; with the threshold itself in the wave's middle all of 160 came at the rising edge. So
  `lc584_two_levels()` does not move it for HF. That is why it answers to smaller signals too.
- HF passes only every 4th edge to the trigger chip (§11.48).
- With sine waves of a generator on channel 3 (§11.51): HFREJ 49 kHz, LFREJ 55 kHz, AC 4.9 Hz (10 Hz in the manual); DC and HF up to 100 MHz.
- Not tried: channels 1 and 2; HF at the frequencies it is for, 300 MHz and more.

### 11.48 Hold-off

- **Menu:** TRIGGER SETUP, Edge, holdoff: Off, Time (2 ns to 20 s), Evts (1 to 99 999 999), as the operator's manual has it (docs/20 §7).
  Only the edge trigger has it; the software trigger has none.
- **Command:** `trig584 holdoff off | time <ns> | events <n>`. Model: `lc584_hold_set()`, in force with the next `lc584_trig_set()`.
- **Program** [read, docs/05 §4.3], in the trigger unit alone, the rest as for the plain edge:

  | | lat, cond | sync | time register | T1 |
  |---|---|---|---|---|
  | time: 9.3.0's mode 10, EDGE_H_TIME | 2B, 02 | 0x80 | as the limits of §11.27, delay line by the intervals' curve | as there |
  | events: mode 5, EDGE_D_EVTS | 2B, 06 | 0x82 | n = count - 1: 0x30 + n up to 15, else 0x10 + n mod 16 | 0, else (n / 16) x 2 - 1 |

- **Test:** `tools/hold584.py HOST CH`, CAL on the channel's BNC. It reads the time between a sequence's triggers in periods of the signal: with a
  hold-off they are all multiples of one number of periods. The acquisition is ready again after some 32, 44 or 61 us, by the record,
  so the numbers in between show, too.
- **On the scope** (2026-12-30, firmware 1230-1950, channel 4), 0 bad:
  - **The chip counts on its own**, also while no acquisition waits: the triggers used are always on the grid the hold-off gives.
  - **Events:** with n every (n + 1)th edge is a trigger, for 1 to 1 000 000.
  - **Time:** the timer starts with the first edge after the trigger, not with the trigger as the manual has it. So one edge more is left
    out: at 1 us between edges 2 ns give every 2nd edge, 1.5 us every 3rd, 99.5 us every 101st; checked up to 1 s.
  - The time is 3 to 5 ns shorter than set, and 35 ppm at long ones, the CAL output's clock against the scope's.
  - The trigger mark is within 0.04 ns of the edge with times, events and without, on both slopes; for events 9.3.0's 0.44 ns
    are taken off (`LC584_EVENTS_SKEW_PS`).
  - **HF coupling passes every 4th edge only**, also without a hold-off. An event is then four edges.
- **What the late timer means:** for a group of pulses that comes back after a period, the time has to be under the period less the
  distance of the group's first two edges, not under the period; and over the group's length less that distance.
- **Other register values** [measured]: 22 combinations of lat 2B, 27, 2F, cond 02, 22, 42, 0A and sync 80, C0, 82, C2 do not start the timer
  with the trigger and stay on the edge:
  - sync C0, and lat 2F: no hold-off at all. Lat 27: an interval trigger, none for longer times than the period. Sync C2 with lat 2B: no trigger.
  - Cond 22, 42 and 0A with lat 2B: as 02.
  - Sync 82 with cond 02 gives the manual's numbers, but the trigger is no longer at the edge: most likely at the timer's end, as
    in 9.3.0's modes that delay by time.
  - A program written again needs T1 and the time register as well before MCLR: with lat, cond, sync and MCLR alone the time was lost.
- With bursts of 50 pulses on channel 3 (§11.51) by time always the first pulse of a burst, by events the count goes on from burst to burst.
- Not tried: channels 1 and 2; times below the CAL signals' 500 ns against edges that are closer; over 1 s and 1 000 000 events.

### 11.49 Window

- **Menu:** TRIGGER SETUP, Edge, slope Window, with a "window size" around the level (operator's manual; docs/20 §7). A trigger when the signal
  leaves the range level ± size, upwards or downwards.
- **Command:** `trig584 <1..4> win <level div> dc|ac|lfrej|hfrej <size div>`, hardware trigger and edge type only, not with HF. Model:
  `LTC_WINDOW` with the coupling.
- **Settings** [read, docs/05 §3.3]: `_WINDHF` 2, both outputs inverted; the lower level on the trigger DAC, the upper one on the validate DAC, both
  half the hysteresis (§11.36) towards the middle, since the one works on a falling edge, the other on a rising one. The MST429 has the plain
  edge's program, so the hold-off (§11.48) works as with an edge.
- **Test:** `tools/window584.py HOST CH`, the CAL square wave of 1 MHz, against the edge trigger at the same levels.
- **On the scope** (2026-12-30, firmware 1230-2018, scopegui r0.67, channel 4, 200 mV/div):
  - The ways out are right for nine windows: both, one or none, by which of the two levels lie within the signal. DC, AC and LFREJ, too.
  - **At rest** both levels act within 0.03 divisions of the edge trigger's.
  - **An edge has to be in the window for 0.45 ns:** none of the edges of up to 0.46 ns triggered, from 0.44 ns on they do. The operator's
    manual has 0.5 ns. It counts from the whole hysteresis (0.6 divisions) beyond the level at which the edge comes in. The CAL signal's own
    edges are too fast for ±0.8 divisions and less; at 200 MHz bandwidth ±0.6 is the limit, at 25 MHz ±0.4 works.
  - At ±0.3 and less the two thresholds meet, and there is no trigger at all. The menu ends at ±0.4, as 9.3.0's.
  - **The trigger's place:** downwards as the edge trigger's, within 0.1 ns. Upwards 0.1 to 0.35 ns before it, and 1.2 ns where the CAL
    signal's edge is almost flat (0.13 divisions per ns): the upper level acts 0.05 to 0.15 divisions low on edges. The validate
    comparator's own centre is not measured (§11.31). Not corrected.
  - Hold-off by 1 and by 5 events leaves one way out only, by 2 both, as it should with two events a period.
- In RIS a signal that leaves both ways lays two waveforms over each other; a hold-off by one event should keep them apart [inferred].
- `window584.py`'s comparison of the levels in part 3 came after this run: tried on the simulated adapter only.
- Open: channels 1 to 3, HFREJ, the menu on the panel.

### 11.50 The sources EXT and line

- **Menu:** TRIGGER SETUP, trigger on 1 2 3 4 Ext Ext5 Line (operator's manual; docs/20 §7). Ext5 is the EXT input behind its divider by 5.
- **Commands** (hardware trigger only). Model: sources `LC584_SRC_EXT` and `LC584_SRC_LINE`, `lc584_ext_set()`:

  | Command | What |
  |---|---|
  | `trig584 ext\|ext5 pos\|neg\|win <level V> [coupling] [size V]` | levels in volts at the BNC, to ±1.2 V and ±6 V |
  | `trig584 ext50 on\|off` | 50 Ω at EXT, only while the overload watch runs |
  | `trig584 line pos\|neg` | the mains: an edge, no level, no coupling |
  | `trig584 std` | reads the EEPROM records, EXT's too, and prints them |

- **MST429 inputs** [read, docs/chips/lc584/mst429.md §4.1]: EXT is input 4, line input 6. A pattern has two bits for an input, used and inverted, so
  they lie in its high byte: EXT 0x01. For the mains 9.3.0 sets the inverted bit with the positive slope: 0x30, negative 0x10.
- **EXT's comparator** is the fifth HTR420, with thresholds of its own (trigger DAC and validate DAC of the group E). Its control word is a
  channel's, for couplings, slopes, Window and the SMART types alike.
- **EXT's levels come from the factory**, record "9614-3 E" of the board's EEPROM, 88 bytes, little-endian [read]. After the 12-byte name: the
  path's delay in s, a second number not used here, the divider, then for each comparator the lines for a rising and for a falling edge, two
  points of code and volts each. This board's:

  | Comparator | rising | falling |
  |---|---|---|
  | trigger | 3203.2 codes/V, 0 V at 8122.5 | 3209.0 codes/V, 0 V at 8301.6 |
  | validate | 3170.3 codes/V, 0 V at 8167.0 | 3180.5 codes/V, 0 V at 8345.0 |

  So the hysteresis is ±28 mV about a centre of −6 mV, the divider 5.378, the path 10.367 ns. The model takes a comparator's mean slope,
  which is within 4 codes (1.3 mV) of the record. Without a plausible record: 3200 codes/V, ±28 mV, divider 5.
- **`_TRTV_E`** (docs/05 §3.5): bit 5 = 0 puts the divider in, bit 4 = 1 the 50 Ω. Selection 0 of the multiplexer gives the mains to both TV inputs;
  the adapter's word 0xA0 has always had that, 9.3.0 writes 0xA2 without a TV source.
- **50 Ω at EXT:** its overload is bit 12 of SDROV. The board opens the 50 Ω itself for as long as that lasts [schematic]; the adapter then goes to
  1 MΩ, as 9.3.0 does, and the screen says so (`WAVE_CH_EXT_OVERLOAD`).
- **The trigger's place** [read]: 9.3.0 has a path for each source: 12.4 ns for a channel (its records here have none, that is the default),
  10.367 ns for EXT, 0 for line. A trigger is late by its path, so with a shorter one less is to be taken off: the mark moves by +2.03 ns for EXT
  and +12.4 ns for line. Until firmware 1230-2044 both had the wrong sign (§11.52).
- **SMART types** take Ext and Ext5, not Line. The screen goes to the active channel then; the model keeps the mains an edge trigger.
- **Simulator:** a signal of its own at EXT (`wave_sim.ext`, nothing by default) and mains of 59.98 Hz.
- **Test:** `tools/line584.py HOST [CH]` for the mains, without a signal: time stamps of a sequence, the two slopes, hold-off, the hum of an open
  probe, and what the EXT record gives.
- **Line on the scope** (2026-12-30, firmware 1230-2044, scopegui r0.69), 0 bad:
  - A trigger in each of 39 periods on either slope, 16.663 ms (60.015 Hz), from one to the next even to 1 and 2 us rms, 4 us at most.
  - The negative slope comes 7.95 ms after the positive one; the way it is measured is good to about 1 ms, half a period is 8.33 ms.
  - Hold-off by 1 and 3 events: every 2nd and every 4th period.
  - **Against hum on channel 1**, a loose wire on the 10:1 probe, 71 mV at the BNC: it stands still, the mean of 6 frames is as high as each one. The
    slopes are 172 degrees apart, 7.95 ms again, so they are not quite half a period apart; the comparator's threshold is a little off the
    middle [inferred].
  - Pos triggers at +83 degrees of that hum, seen as a sine, Neg at -105 degrees. A wire picks the mains up through a small capacitance, into
    10 Mohm, so its hum leads by almost 90 degrees: Pos is within about 10 degrees (0.5 ms) of the mains' rising zero and Neg within about 15 of the
    falling one, as the manual has it [inferred]. A wire next to the other leg of a split-phase supply would turn that over; not checked
    with a transformer.
- **EXT's record as the adapter reads it** there: 3206.1 codes/V, 0 V at 8212 ± 90, divider 5.378, path 10.367 ns: the values above.
- **EXT on the scope:** §11.52.

### 11.51 The triggers with a signal generator

A Rigol DG992 on another computer's USB, its output 1 by a plain cable on channel 3 at 1 Mohm, ±0.4 V, 200 mV/div (2026-12-31, firmware 1230-2044).

- **`tools/dg900.py`** controls the generator by SCPI through ssh and that computer's `/dev/usbtmc0`; that user needs a udev rule for it. Its class
  `Generator` takes levels as with nothing connected, so a 50 Ω input gets half of them and never more; it sets nothing beyond its limit, and
  switches both outputs off when it is done, whatever went wrong.
- **What this generator does otherwise than its guide says** [measured, firmware 00.02.06]:
  - Points of a waveform (`DATA:DAC16`) are signed 16-bit numbers with 0 in the middle, not 0 to 3FFF. It takes them in sequence mode only; in
    arbitrary mode its USB port drops out for a moment. That mode always is for both outputs.
  - After loaded points its sine is a quarter of the wave, over and over, also when set again; square, ramp and pulse are right. Sine, square,
    another sine, sine brings it back; the class does that.
  - Burst values are taken with burst on only; APPLy takes 30 MSa/s for a sequence, SRATe 60.
- **`tools/gen584.py HOST CH GENERATOR [odd] [bursts] [filters]`**, 40 s. All as it should be:
- **One odd pulse of each kind** in a wave of 320 pulses of 200 ns, 1 us apart. The test tells from a record where in the wave it was taken. Each
  trigger came 20 times of 20 at its own pulse and at no other, on average within 2 ns of its place (single ones scatter by 3 ns: samples of 10 ns):

  | Trigger | finds |
  |---|---|
  | width < 150 ns | the one of 100 ns |
  | width > 300 ns; < 500 and > 300 ns | the one of 400 ns |
  | width < 150 or > 300 ns | both of them |
  | negative width < 500 ns; interval < 700 ns | the extra pulse, 500 ns after the one before |
  | negative width > 1.2 us; interval > 1.5 us | the edge after the missing pulse and after the runt |
  | dropout > 1.4 us | 1.4 us after the last edge before those two |
  | runt between -1.2 and +1 div, any width and < 300 ns | the one of 0.4 of the height |
  | slew rate from -1 to +1 div > 50 ns | the one that rises in 200 ns; +14 ns, it rises in steps of 20 ns |

- **Hold-off with bursts** of 50 pulses of 1 MHz, one burst every 100 us:
  - Without one the triggers of a sequence come on any pulse, 32 to 68 us apart.
  - 60 us: all 100 us apart, on the first pulse of each burst.
  - 49 and 99 events: 100 and 200 us apart. 50 events: 101 us, and 151 us when the count goes over the end of a burst. 7 events: always a multiple
    of 8 edges.
- **The couplings with sine waves**, the distance between the highest and the lowest level that triggers against the wave's height:

  | Coupling | Height that is left | Corner |
  |---|---|---|
  | HFREJ | 5 kHz 0.97, 20 kHz 0.90, 40 kHz 0.77, 60 kHz 0.63, 100 kHz 0.44 | 49 kHz |
  | LFREJ | 15 kHz 0.26, 30 kHz 0.48, 50 kHz 0.67, 80 kHz 0.81, 1 MHz 0.99 | 55 kHz |
  | AC | 5 Hz 0.72, 10 Hz 0.89, 20 Hz 0.97, 1 kHz 1.00 | 4.9 Hz |
  | DC | 10 Hz 1.01, 1 MHz 0.99, 10 and 60 MHz 0.98, 100 MHz 0.96 | |
  | HF | 1 and 10 MHz 1.10, 60 MHz 1.14, 100 MHz 1.15: no hysteresis (§11.47) | |

  Half the hysteresis at 10 kHz is 0.12 divisions here; the 0.30 of §11.36 are for edges.
- Not tried: channels 1, 2 and 4 with it; a channel at 50 Ω. EXT: §11.52.

### 11.52 EXT with a signal generator

The same generator, output 1 on channel 3, output 2 on EXT, by cables of the same length (2026-12-31, firmware 1230-2044). Both outputs give the
same signal, so the channel shows where on it the trigger was. They are in step only if told so (`PHAS:SYNC`) after both are on.

- **`tools/ext584.py HOST CH GENERATOR [levels] [ext5] [marks] [small] [smart] [ohm50]`**, a minute. The level at which it triggers is taken from
  the time on a triangle of 2 kHz, without the channel's gain and offset.
- **Levels** against the one set, seven of them on each slope:

  | Input | rising | falling | at most |
  |---|---|---|---|
  | Ext, ±1 V | 0.996, −12 mV | 0.989, +19 mV | 32 mV off |
  | Ext5, ±4.5 V | 0.986, −54 mV | 0.983, +97 mV | 172 mV off |
  | Ext at 50 Ω, ±0.45 V | 0.997, −11 mV | 0.991, +19 mV | 24 mV off |
  | Window 0 ± 0.5 V | +0.486 V | −0.475 V | |
  | Window 0.2 ± 0.3 V | +0.487 V | −0.081 V | |

- **The smallest signal** that triggers every time: 80 mV peak to peak, at 1 and at 100 MHz. ±0.4 V trigger 10 times of 10 from 1 to 100 MHz.
- **Corners:** HFREJ 55 kHz, LFREJ 50 kHz, AC 5 Hz, as the channels'.
- **SMART types** on Ext: width < 150 and > 300 ns, interval < 700 ns, runt, slew rate > 50 ns, each 20 times of 20 at its own pulse (§11.51).
- **The mark was 5.87 ns early**, −5.8 to −6.1 ns by slope and range, 0.09 ns rms. With the cables changed over at the generator −5.7 to −5.9 ns: so
  this is the scope's, and the generator's outputs are 0.06 ns apart. 4.07 ns of it was the path's wrong sign. `LC584_EXT_SKEW_PS`, +1.8 ns, is the
  rest; where that comes from is open. With it (firmware 1231-1130) the mark is off by −0.09 to +0.26 ns, 0.09 ns rms.
- **The divider's relay:** the first trigger after a change from Ext to Ext5 was at any level, 8 or 9 times of 12; 50 ms later at the right one.
  `lc584_trig_set()` now waits 50 ms when a relay of EXT has moved: 12 of 12 first triggers are right, within 0.11 V at +3 V.
- **The whole test with firmware 1231-1130:** 0 bad, the other values as above.
- Not tried: the overload at 50 Ω; a mark against edges of other heights.

### 11.53 The first record after a V/div change

Found with AUTO SETUP and a signal generator (2026-12-31): a square of 0.5 V on 2 V DC sometimes ended without a trigger, its middle 0.26 V off,
and 2 V DC was taken for a signal.

- **The input after a relay moved** (channel 3, 2 V DC, records without a trigger, started right after the command's answer):

  | Change | Attenuator | The trace |
  |---|---|---|
  | 2 V or 5 V/div → 0.2 V/div, −9.84 div | moves | 132 counts off for 0.5 to 0.7 ms, then right |
  | 1 V → 0.5 V/div, −4 div | moves | 115 counts off for as long |
  | 0.2 V/div, −9.84 div → 2 V/div | moves | 86 counts off at first in at least one record of 8, less than 0.5 ms |
  | 0.5 V/div, −4 div → 1 V/div | moves | right from the first sample |
  | 0.2 V/div, 0 → −9.84 div; 0.5 → 0.2 V/div | stays | right from the first sample |

- **A trigger makes it likely to be seen:** the trace's way to its new place is an edge through the level, so the first record is of just that.
- **Measured** with AUTO SETUP's own commands and requests, one after the other without a pause, 104 rounds from 2 to 0.2 V/div: 91
  wrong records of 624, the first ones at 0.2 V/div. In most of AUTO SETUP's own runs there was none.
- **Firmware 1231-1201:** after a frame that changes a relay bit (`LFE_RELAYS`: attenuators, DC, 1 MΩ, 50 Ω, clamp) nothing is acquired for 6 ms
  (`l584_hold()`, the same hold as after a probe's setting and the zero correction). The same 104 rounds: 0 wrong of 624 records.
- Not tried: the other channels; how long AC coupling takes.

### 11.54 The frequency response up to 100 MHz

`tools/freq584.py HOST CH GENERATOR [ranges] [limits] [ohm50]`, 40 s: sine waves of the generator, output 1 on channel 3 by a plain cable, 1 MΩ
(2026-12-31, firmware 1231-1201). The height is that of the sine that fits the samples best. A second run gave the same within 0.04 dB.

- **1 MΩ, full bandwidth,** dB against 1 kHz, by the attenuator's position:

  | Attenuator | V/div | 1 MHz | 10 MHz | 20 MHz | 30 MHz | 50 MHz | 70 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|---|
  | /1 | 2 to 50 mV | 0.00 | −0.25 | −0.69 | −1.16 | −1.84 | −1.97 | −2.61 |
  | /10 | 100 to 500 mV | +0.09 | −0.30 | −1.06 | −1.77 | −2.79 | −3.52 | −4.35 |
  | /100 | 1 to 10 V | +0.13 | −0.14 | −0.92 | −1.68 | −2.96 | −4.04 | −5.43 |

  - The V/div of one position are alike within 0.2 dB; 2 mV/div is 0.5 dB lower at 100 MHz (the manual: 200 MHz there, at 50 Ω).
  - From 1 kHz to 1 MHz all are within 0.15 dB, so the attenuators are compensated.
  - At 1 kHz the height is −1.5 to +0.4 % off the generator's, which is good to 1 % + 1 mV.
- **This is not the scope's own curve.** The cable's end is open. The generator's edge reaches 92 % there, stays, and gets the rest 10 ns later, so
  something comes back from the generator's end. The generator itself is good to 0.3 dB up to 25 MHz and 1 dB above 40 MHz only.
- **At 50 Ω** (`ohm50`, the cable ends as it should, 40 mV to 1 V p-p at the input), dB against 1 kHz, and the 1 MΩ curves less that:

  | | 1 MHz | 10 MHz | 20 MHz | 30 MHz | 50 MHz | 70 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|
  | 50 Ω, mean of 10, 50, 100 and 500 mV/div | −0.04 | −0.12 | −0.20 | −0.26 | −0.34 | −0.86 | −2.53 |
  | 1 MΩ /1, less it | +0.05 | −0.11 | −0.47 | −0.87 | −1.45 | −1.05 | −0.07 |
  | 1 MΩ /10, less it | +0.13 | −0.18 | −0.86 | −1.51 | −2.45 | −2.66 | −1.82 |
  | 1 MΩ /100, less it | +0.17 | −0.03 | −0.71 | −1.41 | −2.62 | −3.18 | −2.90 |

  - The four V/div at 50 Ω are alike within 0.2 dB up to 70 MHz and 0.5 dB at 100 MHz; at 1 kHz they show 0.3 to 0.6 % less than half the
    generator's height.
  - **/1 loses nothing of its own that shows:** a dip of 1.45 dB at 50 MHz that is gone at 100 MHz is what an open cable of 5 ns at a source of 60 Ω does.
  - **The drop at 100 MHz** is there at 50 Ω and at 1 MΩ, 0.7 dB of it between 90 and 100 MHz, too steep for an amplifier made for 1 GHz. So probably it
    is the generator's end of the range, more than its data sheet allows; not proven.
- **The difference between the positions is real:** at one and the same generator setting /10 is 0.5 dB below /1 at 20 MHz and 1.75 dB at 100 MHz, /100 0.5
  and 3.2 dB. Two models fit what is left, within 0.1 to 0.2 dB rms: 20 to 30 pF more at the input than /1 has, or a pole of the path's own at 100 to 130 MHz.
  A 50 Ω end at the BNC with the channel at 1 MΩ would tell them apart: 0.6 to 1 dB less than /1 at 100 MHz, or 2 to 3 dB.
- **The bandwidth limits** at 200 mV/div, dB against full bandwidth at the same frequency, so without the generator and the cable:

  | Limit | 10 MHz | 15 MHz | 20 MHz | 26 MHz | 30 MHz | 40 MHz | 60 MHz | 100 MHz |
  |---|---|---|---|---|---|---|---|---|
  | 25 MHz | −0.80 | −1.57 | −2.48 | −3.59 | −4.31 | −6.03 | −8.84 | −13.0 |
  | 200 MHz | −0.10 | −0.11 | −0.13 | −0.15 | −0.17 | −0.23 | −0.41 | −1.01 |

  25 MHz: 3 dB less at 22.8 MHz.
- The tool's limits for "bad" were set after the first run; they show a change, not that the manual's 500 MHz ("typical, at the probe's tip") are met.
- Not tried: the cable with a 50 Ω end at 1 MΩ, the other channels, above 100 MHz.
