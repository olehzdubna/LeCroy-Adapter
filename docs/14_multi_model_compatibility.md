# 14 — One replacement CPU board for the LC584, 9374 and 9314

Status: research 2026-10-25; the §4 changes went into the built board, rev C (docs/12; called rev D in the docs until 2026-11-26). Question: can the first GPMC design ([12_gpmc_board.md](12_gpmc_board.md)) also run a
9374 and a 9314 by plugging into their processor-card slot? The user has all three instruments.

Sources:
- LC584: [06_hardware_interface.md](06_hardware_interface.md) (incl. §3.1 PP1/PP2), [01_register_access.md](01_register_access.md).
- 9374: [09_lecroy9374_reference.md](09_lecroy9374_reference.md) and `scratch/l9374/findings_9374_mainboard.md`
  (main-board GALs, firmware register map; 9374 service manual 7-49…7-53).
- 9314: `scratch/l9314/findings_9314.md` (9314A service manual 1994: processor card 8-3…8-9, main board
  µP control 8-19…8-21).
- Connector diff: [13_connector_9314_vs_lc584.md](13_connector_9314_vs_lc584.md).

Confidence markers follow doc 09: [read], [scan?], [inferred]. The GAL equations are not in any manual.

## 1. Verdict

**Yes at the bus level, with four small hardware additions.** All three main boards are 68k-style asynchronous
16-bit slaves. The 84 shared pins carry the same signals on all three: power, BA0–25 + BA31, BD0–15, `_BAS`,
`_BDS`, BR_W, `_DSACK0/1`, BCK 16 MHz, the bit-serial lines, `_RESET`, `_ITMB` and LINE. All three use the
same front-panel connector and the same 68HC05 SPI panel protocol. On every model the CRT is replaced by the
HDMI panel, so the display hardware does not matter.

What differs:
- the main-board decode and how DSACK is produced;
- the meaning of a few pins (C21, C17–C18, B31);
- the acquisition chip set, so **software** is the big job;
- the mechanics (card size and support).

The user remembers that the 9314 and 9374 can run on the same processor board, which came in three versions,
CPU1–CPU3. If so, their main boards expect the same `_BWT`/`_CCPU` behaviour, and the real split is
"LC584" vs "93xx". The two manuals show different COPAIN inputs, which fits board revisions: the 9314A
manual draws F9300-1-2 (68020), and the 9374 manual draws F9302-1 (68EC030). **[verify]** which CPU version is in
each of the user's instruments.

**9304 (2026-10-27):** the user also has a LeCroy 9304, and it runs with the CPU board from the 9374. This confirms
from hardware that one processor card serves several 93xx main boards. Treat the 9304 as a "93xx" target on the same
software path as the 9374: same `_BWT`, `_CCPU`, `_DSACK` and bit-serial behaviour. The 9304 is a useful 93xx
bring-up target, because the known-good 9374 CPU card can be swapped between the two instruments to compare.

**9304 main board (from `archive/93xx/lecroy_9304a_9304am_sm.pdf`, 2026-10-28)**:
- Service manual v1.0, December 1994. The main board is F9304A/M-3; its "uP control" sheets are drawing SCHEMA-9304A-3,
  model "930xA-3", rev A, 04-MAY-94 (manual pages 8-18…8-20 = PDF 237–239).
- The 9304A shipped with the 68020 card "F9314M-1 or F9300-1-2" (4-1), the same CPU2 class as the 9314. The user's
  9304 now runs on the 9374's card, so the 930x main board also accepts the CPU3 pinout.
- **Bus decode is the 9314 design:**
  - PERSIL (A21, 16L8, combinational): BA20–25, `_BAS`, `_BDS`, `_BWT1`, `_BWT2`, BR_W and `_CCPU` →
    `_DSACK0/1`, `_EBA`, `_MDINC`, `_SPER`, `_SADC`.
  - RESINE and PRISME: serial/device selects.
  - CORNAC (16R4, clocked by `_BCK`): buffer-memory control and its own `_DSACK1`.
  - The MCL404 DAC (BCK16 = BCK) answers `_DSACK1` directly.
  - A 74HCT4040 divides BCK into CK8M, CK2µ and CK32µ, so BCK must run continuously.
- MNXE = BA31 AND `_CCPU` (A28, 74HCT08), so a BA31 access with `_CCPU` high selects the min/max snoop.
- J1 (main-board side) carries `_CPU` (C32), VCT (B31), `_POF` (B30), `_EXEP`/`_BERR` (C20/C19) and
  `_HALT`/`_BOOT`/`_WDOF`/`_BR`/`_BG`/`_BGACK` (A21–A16). Only the pins already in §3 are used by its logic.
  `_RESET` is pulled down by 10 k (R20) and re-buffered by an HCT08.
- **Register map (4-5…4-7)** follows the 9374 layout:
  - front-end control 0x0141_0000/1000/2000/3000 (16-bit word per channel, MFE409: `_VCAL`, `_IN/20`, 2/5/10/20/50/100 mV, BWL, OF/10, DC, `_HZ`);
  - trigger 0x0141_4000 (40-bit, MTR408); TV trigger + MST412 0x0141_5000 (16-bit);
  - overload status 0x0140_4000 (`_INTWD`, `_INTIIC`, `_OVL_T`, `_PPOFF`, `_OVL_4..1`); overload sum 0x0140_5000 (bit 5);
  - precision DAC 0x0300_0000…000E (gain/offset per channel), 0x0300_0010 (EXT threshold), 0x0300_0014 (VCAL),
    0x0300_0018…001E (channel thresholds).
- **ADC:** HSH410 S/H, SP975088 flash (100 MS/s), MDX407 demultiplexer; 50 k points (9304A) or 200 k points (9304AM);
  250 KB buffer memory.

**CPU card and firmware:** the user believes the shared card is a **CPU3 running firmware 7.2** (not yet read off the
instrument). **Caution:** 7.2.x was the last release for *both* CPU2 (68020) and CPU3 (68030); 7.4.2 and later
exclude the 68020 (`archive/93xx/update/93xx_sw_hist.pdf`). The version number alone therefore does not identify the card.
Check on the instrument: **SHOW STATUS → System → Hard Options**. "CPU3" means 68030, "None Found" means 68020/CPU2.

The note `READ_ME_V822_EPROM` (Sam Reaves, 2011; not in this repository) describes the cards:
- **CPU3** comes in an EPROM version (one 27C080 on the back) and a flash version (no EPROM). Both take the 93xx
  firmware 8.2.2.
- **CPU2** cards ("9304, 14, etc.") have several EPROMs on the front, and 8.2.2 does not run on them.

The image we decompiled (`extracted/9374`, from `93XX822.FLA`, "N8.2.2 … January 06, 2000") is therefore CPU3
firmware. Its main-board register map applies to the user's card, apart from version differences between 7.2 and
8.2.2, which are not expected at the bus level **[inferred]**. Its model table includes the 9310_, 9350_, 9370_ and
LC5x0 families.

Before experimenting, **back up the 7.2 firmware** (the back-side 27C080 if fitted, else the flash) and the
settings/calibration NVRAM. That gives a 7.2 image to compare against 8.2.2.

## 2. The three generations side by side

| | LC584 | 9374 | 9314 / 9304 |
|---|---|---|---|
| CPU board | 9601-11, PowerPC + MC68150 sizer | F9302-1, 68EC030 | F9300-1-2 (schematic 9300-1 rev G) or F9314M-1, 68020 + 68881, 16 MHz |
| Bus to main board | 16-bit, dynamic sizing (68030-style) | 16-bit, 68030 dynamic sizing | 16-bit, 68020 dynamic sizing, no external sizer |
| `_BAS`/`_BDS` | registered GAL | registered GAL BUFANE-A (clocked by `_HBCK`), synchronous to BCK | raw 68020 AS/DS |
| BCK | 16 MHz | 16 MHz (HBCKC probably 32 MHz [inferred]) | 16 MHz |
| Acq-board window | 0x23xx registers, 0x28–29xx buffer (PP1/PP2) | 0x0200_0000–0x03FF_FFFF, qualified by `_CCPU` | probably 0x0200_0000–0x03FF_FFFF [inferred], `_CCPU` |
| Main-board decoder | MTC428-1 CPLD: PP1, PP2, BA0–25, `_BAS`, DR_W | AVENUE-A (BA3, BA18–25, `_CCPU`) + RUELLE-A (`_BAS`, `_BWT1`) | PERSIL, a combinational 16L8 (BA20–25, `_BAS`, `_BDS`, `_BWT1`, `_BWT2`, BR_W, `_CCPU`); the 9304 board has the same PERSIL |
| DSACK made from | MTC428 (own timing) | RUELLE: `_BAS` & **`_BWT1`**; MCL404 and PCD8584 directly | PERSIL: **`_BWT1/_BWT2`**; CORNAC (buffer memory, a 16R4 clocked by `_BCK`); MCL404 directly |
| Bit-serial bus | 0x3440/3441_xxxx | 0x0140/0141_xxxx, same layout | same as 9374; devices 0–7 only |
| Front panel | J2 2×10, 68HC05 SPI | J4, pin-identical, F9354-5 68HC05 | J4, pin-identical, F9354-5 68HC05 |
| Min/max | MNX427 on the acq board | MNX401 on the CPU board (BA31 → MNXE) | MNX401 A/B on the main board, C/D on the CPU card |
| +5 V budget | PS9611 | PSU | +5.1 V, **4.5 A for the whole instrument** |
| Firmware we have | yes (PowerPC, Ghidra) | yes (68k, `extracted/9374`, 8.2.2 CPU3) | CPU2 EPROM dumps V2.9 and V6.7.0 in `archive/93xx/update/` and `archive/93xx/fw_cpu2/`; 6.7.0 analysed in doc 15; still dump the user's own card |

## 3. The pins that differ

The first GPMC design's behaviour (before the §4 changes that made rev C), and what each model needs:

| Pin | First design drives | LC584 main board | 9374 main board | 9314 main board | Action |
|---|---|---|---|---|---|
| C21 | PP1 (CTRL bit 4) | PP1 window select → MTC428-1 | **`_CCPU`: only qualifier of AVENUE-A**, active low for main-board cycles [inferred, strong] | **1992 9304 main board: C21 not connected** (2026-11-17; the earlier "PERSIL pin 19" beep was B21). PERSIL_C has no `_CCPU` input (docs/chips/README.md §2.1). The 1994 rev A schematic shows `_CCPU` on PERSIL pin 16, which this chip drives as a data-strobe select | **9304: harmless to drive (open); 9374/9314: `_CCPU`, drive it** (docs/19 §1). Rev C: trace from U5 pin 13 cut by hand; rev D: R16, 0 Ω link, fitted (docs/12) |
| A16 | PP2 (CTRL bit 5) | PP2 window select | `_BGACK`: unused | `_BGACK`: unused | none |
| A17 / A18 | pulled up (`_DBB` / `_TA`) | inactive | `_BG` / `_BR`: unused | unused | none |
| A19–A21, C19–C20 | BA27, BA29, BA30, BA26, BA28 | address | `_WDOF/_BOOT/_HALT/_BERR/_EXEP`: unused | unused | none |
| **C18** `_BWT1` | pulled up only | not used [inferred] | **needed for DSACK** | **needed for DSACK** | **drive** (§4.1) |
| **C17** `_BWT2` | pulled up only | not used | unused | **needed for DSACK** | **drive** |
| C16 / C15 `_BWT3/4` | pulled up only | not used | unused | unused | drive (harmless, as the original CPU boards do) |
| **B31** | HBCKC 16 MHz via 33 Ω | HBCKC → MTC428-2 | no net | **VCT = battery-backed RTC/NVRAM rail** | **jumper: fit only for the LC584** |
| B30 | input `_FIN` | `_FIN` | `_POF`: unused | `_POF`: unused | none |
| B29 | input `_FAST` | `_FAST` | `_ITST`: no driver | `_ITST`: no driver | none (reads the pull-up) |
| C32 | not connected | `_CPU` grounded on the acq side | – | not connected | none |
| BA31 (A15) | PAGE bit | address | **MNXE** (min/max snoop) | **MNXE** | software: keep 0 |

## 4. Hardware changes, built as rev C

### 4.1 Drive `_BWT1..4`
The original CPU boards drive `_BWT1..4` from a registered GAL (INTIME), clocked by BCK and started by `_BAS`.
The 9374 and 9314 main boards build `_DSACK` from them, so with pull-ups only those boards would bus-error on
almost every register. (On the 9374 only the MCL404 DAC and the PCD8584 would still answer.)

Proposal: one more 74HC175 that continues the U11 strobe sequencer.
- Clocked by BCK and cleared by REQ_AS, the same as U11.
- D0 is fed from the `_BAS` stage.
- The `~Q` outputs give `_BWT1`…`_BWT4` = 1, 2, 3 and 4 BCK after `_BAS`, through a 33 Ω pack to C18…C15.
- They release as soon as the cycle ends.
- They stay inactive while no cycle runs, so they are safe during BBB boot.

The exact taps of the original INTIME are unknown. If bring-up shows the wrong wait count, a different
tap order can be made with 0 Ω options.
**Read out 2026-11-16 (CPU2 A32, docs/chips/93xx/cpu_card_chips.md §4):** the taps are right (`_BWT1..4` fall 1-4 BCK
after `_BAS`), but the original is a 15-step code counter, not a thermometer: `_BWT1` rises again at BCK 5 and
other codes follow up to the bus time-out (`_BERR` at BCK 15). Main-board logic that decodes `_BWT` combinations
(for example `_BWT1` high with `_BWT2` low, BCK 5) never sees them from U24. A GAL16V8 with the INTIME equations
in U24's place would reproduce it exactly.
**LeCroy's listing (2026-11-27, docs/chips/93xx/cpu_card_pals.md §2):** the read-out is exact, and CPU3 carries the
same INTIME-B equations.

**What the CPU-card schematics show (`archive/93xx/schematics/`, 2026-10-28):**
- **CPU2 (9300-1 rev G):** INTIME (A32) is a PAL16R4.
  - Clock: `_BCK`, so it steps on the falling edge of BCK. OE: `_CPU`, held low.
  - Inputs: `_ITST`, `_IATC`, `_INT4`, `_ITMB`, `_INT3`, `_INT2`, `_INT1`, `_BAS`.
  - Registered outputs: `_BWT1..4` through 22 Ω. Combinational outputs: `_BERR`, `_IPL2..0`.
- **CPU3 (9302-1 rev H):** INTIME-B (A35) has the same pinout. It is clocked from a BUFANE-A output, which comes from
  HBCK; the phase relative to BCK is not readable. **From the listings (2026-11-27):** BUSARD-A makes BCK = HBCK/2
  and starts `_BAS` on a BCK falling edge, and INTIME-B is drawn with a `_BCK` clock, so `_BWT1` still falls one BCK
  after `_BAS` [listing, simulated; cpu_card_pals.md §5].
- On both cards `_BWT1`/`_BWT3` also time the card's own peripherals (SESAME/MINIME).

Our U24 steps on the BCK *rising* edge, half a BCK away from the CPU2 timing. This does not matter for the main-board
DSACK logic: PERSIL (9314/9304) and RUELLE-A (9374) are combinational, so they see `_BWT1` 1 BCK after `_BAS` either way.
The only registered consumer seen, CORNAC (`_BCK`-clocked), samples `_BAS`, not `_BWT`. If a scope capture ever shows
a hold problem, the fix is to clock U24 from BCK_N_I (U18) instead of BCK_I: one pin, U24.9.

### 4.2 Odd-address byte registers (affects the LC584 too)
All three acquisition boards put their 8-bit chips on **DD8–15** only:
- LC584: MTC428-1 (seen in the 9615-3 schematic) and the PCD8584;
- 9374: MTB411, MST412, PCD8584 and the '273 registers;
- 9314: same style.

A 68k CPU reads an 8-bit port on BD15..8 at **every** address, and writes byte data on all lanes. The first GPMC design instead
puts odd bytes on BD7..0 (BA0 = BE0n). So registers at odd offsets would be read as garbage and written wrong.
Examples: MCG426 +1 and +3, MTB411(A) +1, MTC428 +7 (signature), MST429/MST412 odd offsets.

Proposal: CTRL bit 7 = **BA0F**, ORed into BA0 with the spare U17 gate.
- For an 8-bit-port register at an odd address, software sets BA0F and accesses the even address.
- The data then travels on BD15..8, and the bus sees BA0 = 1.
- `_BUD` is asserted instead of `_BLD`. None of the three main boards uses `_BUD`/`_BLD`: on the 9374 and 9314
  they are unconnected, and on the LC584 no receiver was found.
- 16-bit registers are unchanged.

### 4.3 `_DSACK0/1` pull-ups 1 kΩ
The 9374 CPU board pulls `_DSACK0/1` up with 1 kΩ (R12/R13); the 9314 card uses 10 kΩ. The 9374 drivers include
open-collector-style outputs (the PCD8584 DTACK), so with the first design's 10 kΩ the release takes about 1 µs.
1 kΩ on these two lines suits all three models.

### 4.4 B31 option
Replace the HBCKC element of the 33 Ω pack with a separate 0603 resistor:
- fit it for the LC584;
- leave it out for the 9314, where B31 is VCT (the battery rail), and for the 9374, where B31 is unused.

Also verify the HBCKC frequency on a running LC584. The 9374 evidence suggests the original is 32 MHz while
BCK is 16 MHz.

### 4.5 Nothing else
- Front panel J2: identical on all three.
- Power pins: identical.
- The bus-error timeout: the originals use about 1 µs, ours 8 µs, which is fine.
- BCK: 16 MHz on all three; it must run continuously because it clocks main-board logic.
- PP1/PP2 are already CTRL bits, so the C21 level per model is a software setting.

## 5. Software per model

The board would run one Linux image with a model-specific acquisition driver, selected by a config file or a
probe at boot.

| Layer | Shared across the three | Per model |
|---|---|---|
| Bus access (PAGE, CTRL, BA0F, BERR) | yes | window base (0x23/0x28 vs 0x02/0x03), C21 level |
| Bit-serial engine | yes (same device/strobe scheme) | device list and frame formats |
| I2C (PCD8584 + 74HC4351) | yes (same offsets: LC584 0x2341, 9374 0x0308_0000) | base address |
| Front panel (68HC05 SPI) | yes | key map |
| Time base | MTB411 family on all three | MTB411A vs MTB411 differences |
| Trigger, front end, ADC, memory, min/max | no | LC584: MST429A, HFE444/HTR420, HMM436/MAM424, MNX427, MDA430, MCG426, MTC428. 9374: MST412, HFE419/MTR408, MDX416, MCL404 DAC, MNX401. 9314: MFE409, MCL404 + SMDAC703, MTR408, MST412, HSH410/SP975088/MDX407, SRAM memory |

Effort ranking: the LC584 is the main target, with its firmware decoded. The 9374 is next: its firmware is
decompiled, and its register map is in the findings file. The 9314 is last: there is no firmware yet, its chip
set is close to the 9374, and its EPROMs should be read out first.

## 6. Mechanics (to measure on the instruments)

| | LC584 | 9374 | 9314 |
|---|---|---|---|
| Original CPU card | (measure) | ≈ 220 × 125 mm [inferred from layout] | ≈ 163 × 219 mm [inferred from layout] |
| Mounting | (measure) | stands vertically along the right side, lifts out of main-board J1 | same: vertical, right side, pulls out of J1 |
| Our board | 100 × 100 mm, J1 on the bottom edge, BBB underneath | would hang on J1 alone | same |

To measure on each instrument:
- J1 position relative to the side wall;
- card guides and bracket holes;
- clearance on the BBB side;
- front-panel cable reach to our J2.

A per-model bracket or carrier plate is likely needed.

## 7. Bring-up checks per model
1. Power with the main board in place, BUSEN = 0: `_RESET` low, nothing driven.
2. `_BWT` waveform on a scope: steps 1–4 BCK after `_BAS`.
3. Find the C21 level:
   - LC584: read MTC428 signature 0x2349_0007 = 0x96 with BA0F (docs/06 §3.1), trying the PP settings.
     **Done 2026-12-12:** PP1 = 1 opens the register window; this board's MTC428 (+06 = 0x1d) takes the 0x0A
     write test at +08 instead of showing 0x96 (docs/12 §11.2).
   - 9374 / 9314: try both C21 levels and look for DSACK from the MCL404 DAC at 0x0300_0000 (16-bit) or the
     PCD8584 S1 at +2.
4. Odd-byte path: LC584 MCG426 status (0x2344_0000) and control (+1) read-back with BA0F.
5. Bit-serial: read the board straps (LC584 0x3440_5000; 9374/9314 0x0140_x000 mux inputs).

## 8. Open questions
- `_CCPU` polarity and exact meaning on the 9314 vs 9374. Both COPAINs are CPU-card GALs:
  - CPU2: FC0, FC1, BA16, BA17, BA31, `_BAS`, `_BGACK`, `_BOOT`, `_RESET`, `_BWT1`;
  - CPU3: FC0, FC1, BA17, BA30, BA31, `_FAS`, `_BOOT`, `_RESET`, `_DSOPER`, `_SDRAM`.

  So `_CCPU` is an address-space/function-code qualifier, sent through 22 Ω to C21. On the 9304/9314,
  MNXE = BA31 & `_CCPU`.
  **Answered for CPU2 (2026-11-16, COPAIN-B read out on the T48, docs/chips/93xx/cpu_card_chips.md §4):**
  `_CCPU` is low only for CPU-space cycles (FC1 * FC0 * `_BGACK`, held to the end of `_BAS`) and high on every
  other cycle, always driven. The CPU card is its source.
  **9304 (2026-11-17):** PERSIL_C, read on the T48 (docs/chips/README.md §2.1), has no `_CCPU` input. Its pin 19
  is `_SADC`, and C21 is not connected on the user's 1992 main board; the "pin 19" beep was B21. Leaving C21
  open on the 9304 is fine.
  **CPU3 (2026-11-27, LeCroy's COPAIN-A listing, docs/chips/93xx/cpu_card_pals.md §5):** `_CCPU` is low for
  CPU-space cycles and for BA30 = 0 cycles outside `_DSOPER` (the main-board window). It is high for main-board
  cycles and during reset. So on both cards `_CCPU` is high whenever the main board is addressed, and a constant
  high on C21 is right for the 9374 too.
- ~~INTIME `_BWT` coding~~ (answered 2026-11-16, §4.1). PERSIL answered 2026-11-17 (docs/chips/README.md §2.1): 8-bit blocks
  `_DSACK0` on `_BWT1`, 16-bit blocks `_DSACK1` on `_BWT2` · `_BDS`. Still open: RUELLE (9374). A logic-analyser
  capture or a GAL read-out would settle it. The clocking and I/O are now known (§4.1).
- Whether anything loads VCT on the 9314/9304 main board. On CPU2, VCT is the card's own battery-backed rail (B1
  2.4 V cell + diode) exported on B31. CPU3 drives HBCKC on B31 instead and still runs the user's 9304, so that main
  board cannot depend on VCT **[inferred]**.
- 9374 registers 0x0320_0006/07 and the 0x034x–037x reorder windows.
- HBCKC frequency on the LC584.
