# CPU-card and I/O-card PALs: LeCroy's ABEL listings

Status: reference, 2026-11-27. Source: `GALs/` in the working repository (not versioned, not published): LeCroy's
ABEL 3.x documents (`*.DOC`: reduced equations and pinouts) and JEDEC maps (`*.GAL`, `*.GAT`) for the two 93xx CPU
cards and three I/O cards, passed around in the LeCroy owners' group. Tags: **[listing]** LeCroy's equations,
**[T48]** our read-out (cpu_card_chips.md §4), **[simulated]**, **[measured]**, **[inferred]**, **[open]**.

The set has no main-board PALs (PERSIL, RESINE, PRISME, RUELLE, AVENUE, CHEMIN, ARTERE). The open main-board
questions (the MST412 strobe mapping in RESINE, RUELLE's DSACK on the 9374) stay open.

## 1. What is in the set

| Card | PAL (other versions) | Function |
|---|---|---|
| 9300-1 CPU2 (68020) | BIDULE-A | byte lanes `_BUD`/`_BLD`, clock buffer (BCK, `_BCK`, CPU clock) |
| | COPRIN-B (COPAIN-B on the card) | CPU space: `_CCPU`, `_CFPC`, `_AVEC`, EMNX, `_CYRST`, `_SPS` |
| | CORAIL-B (A) | PSRAM controller |
| | INTIME-B (A: older pinout) | interrupt encoder, `_BWT1..4` wait counter, `_BERR` |
| | SEPALE-B (A: the 4954 development card) | EPROM, memory-card and card-register decode, their DSACK |
| | SESAME-A (Z: a variant) | small-peripheral decode 0x0100..0x016F_FFFF, DSACK0 |
| | SERMON-C (A, B), SERVAL-B (A) | serial port: clocks, strobe, selects, data latches, panel handshake |
| | VISION-B (A) | display trace intensity |
| | CLExxx-A | option key (cpu_card_chips.md §4) |
| 9301-1 / 9302-1 CPU3 (68030) | BUSARD-A (B: April 1994) | 32 MHz CPU to 16 MHz bus: BCK, `_BAS`, `_BDS`, DSACK hand-off |
| | TRICOT-A | byte lanes, DRAM byte selects, `_FIN` |
| | COPAIN-A | CPU space, `_CCPU`, cache inhibit |
| | INTIME-B | the same equations as CPU2's INTIME-B |
| | MINEUR-A | small-peripheral decode, DSACK0 |
| | MAJEUR-B (A: old PCB) | flash, memory card, slow-bus control |
| | SERAIL-C (B), SOLDAT-A | serial port, as SERMON/SERVAL |
| | CONRAD-A, RASOIR-A, CARTON-B (A) | DRAM sequencer, RAS/bank select, memory-card control |
| | VISION-C (B), VIDEO1..3-A | display trace intensity, for one or two MDS410s |
| 9300-4 RS-232 & GPIB | CONVOI-A | decode and timing |
| 9300-6 Centronics & floppy | FLOCON-B (only A has a listing), PRISON-A | decode, printer strobes |
| 9300-8 PCMCIA (HD01, rear slot) | CARTEL-A, CARNET-A | memory-card control and select |

The I/O cards are on the CPU card's own peripheral bus: the `_SPER` window 0x0130_0000, their own address lines
PA, and an acknowledge `_PACK` that comes back as `_PSACK`. They are not on the backplane, so the adapter never
sees them.

## 2. Our T48 read-outs are right

The listings agree with what `tools/pal_learn.py` recovered on 2026-11-16 (cpu_card_chips.md §4):
- **INTIME-B**: identical term for term, including the 15-step `_BWT` code and `_BERR` at BCK 15 [listing].
  INTIME-A, from an older card layout, has the four outputs in the reverse pin order but the same code
  [simulated].
- **COPRIN-B**: identical. The output we called `_CYAST` is `_CYRST` [listing].
- **CORAIL-B**: written differently, but it is the same machine on the 11 states it settles into. Every output and
  every next state agree for all inputs [simulated 2026-11-27]. LeCroy calls our Q0, Q1 and Q3 (pins 14, 15, 17)
  c4, c3 and c1.

## 3. CPU2 local map and acknowledge timing [listing]

The decode uses BA25..20 (SESAME-A, SEPALE-B, CORAIL-B, SERMON-C). "Ack" is the CPU card's own DSACK; BCK is 16 MHz.

| Window | Select | Ack |
|---|---|---|
| 0x0000_0000..003F_FFFF | EPROMs `_SEP1`/`_SEP2` (EPAS picks the pair) | DSACK1: reads at `_BWT2`, writes at `_BWT4` |
| 0x0040_0000..007F_FFFF | PSRAM (CORAIL) | DSACK1 from the PSRAM sequencer |
| 0x0080_0000..00FF_FFFF | memory card `_SCC` | DSACK0 at `_BWT4` |
| 0x0100_0000 | NVRAM `_SNVR`, blocked while `_POF` (power fail) is low | DSACK0 at `_BWT1` |
| 0x0110_0000 | card control/status `_SCON` (§4.1) | DSACK0 at `_BWT1` |
| 0x0120_0000 | video DAC `_SVID` | DSACK0 at `_BWT1` |
| 0x0130_0000 | I/O cards `_SPER` | DSACK0 when the card answers (`_PSACK`) |
| 0x0140_0000 | serial port `_SSER` (§4) | DSACK0 at `_BWT3`; 0x0140_D000 and F000 at `_BWT1` |
| 0x0150_0000 | MDS410 `_SDIS`, held until DSACK0 | from the MDS410 |
| 0x0160_0000 | MNX401 `_SMNX` (no `_BAS` term) | from the MNX401 [inferred] |
| 0x0180_0000 | memory-card register `_CREG` | DSACK0 at `_BWT4` |
| 0x0200_0000.. | main board (J1) | main-board DSACK |

With `_EXEP` low ("external EPROM") the EPROM pair and the memory card swap windows. That puts the card at
address 0, so it can boot the machine [inferred].

## 4. The serial port [listing]

SERMON-C/SERVAL-B on CPU2 and SERAIL-C/SOLDAT-A on CPU3 do the same thing. CPU3 uses the 68030's `_FAS` where
CPU2 uses `_BAS`. This section confirms docs/09 §2.3 and serial_bus.md §1, with the corrections marked.

- **Address split.** `_SANA` = /(BA15 · BA14):
  - 0x0140_0000..BFFF is the analog port (main board, J1);
  - 0x0140_C000..FFFF is the digital port (CPU card: RTC, option key, front panel).
- **Data out.** SDWA (analog) and SDWD (digital) are transparent latches on DD15, i.e. D7 of the even byte. Each
  follows DD15 during any write to its port, at any offset, and holds otherwise. `_RESET` clears both.
- **Data in.** A read of either port, at any offset, drives DD15 from SDRA or SDRD during `_BDS`.
- **Clocks.**
  - +0x100 (BA8) holds `_SCKA` low for the whole address strobe, on reads and writes alike.
  - `_SCKD` does the same, except that while the option key is selected (`_SLED` low; its PAL is clocked by
    `_SCKD`) the clock starts only at `_BWT1`.
- **Strobe.** +0x200 (BA9) on the analog port holds `_STRA` low for the whole address strobe.
  - In SERAIL-B (CPU3), `_STRA` had no address-strobe term and followed the bare address decode.
  - SERAIL-C adds the term. This is the fix behind "SERAIL_C to correct serial transfert in frontend
    (calibration)" in LeCroy's change list: a strobe that fires only inside a real cycle.
- **`_SCBA` pulses** in three cases:
  - on every access to 0x0140_F000..FFFF (device F, the deselect);
  - **at the start of every analog strobe cycle (+0x200)**, as the start of `_STRA` overlaps it. On CPU2 the pulse
    runs from `_BWT1` low to `_BWT3` low (BCK 1–2); on CPU3 it runs until `_BWT1` falls (BCK 0–1);
  - while `_RESET` is low.

  So every strobe first clears the ADC0858 select latch (adc0858.md). The `_TRPRG` strobe then sets the latch
  again, because `_STRA` lasts longer than `_SCBA`. This is new: docs/09 §2.3 had `_SCBA` on device F only.
- **Digital selects.** SRTC (RTC, active high), `_SLED` (option key) and `_SFPR` (front panel) are latches.
  - An access to 0x0140_C000, D000 or E000 selects one device and deselects the other two.
  - The select holds between cycles and through analog-port accesses. Device F deselects all three.
  - No +0x200 access is needed. 6.7.0 uses one anyway (docs/16 §2.1). docs/09 §2.3 had BA9 setting the select.
- **Cycle length.**
  - CPU2: DSACK0 at `_BWT3` (3 BCK) for the analog port, 0x0140_C000 and 0x0140_E000; at `_BWT1` for 0x0140_D000
    and 0x0140_F000.
  - CPU3: MINEUR acknowledges the whole 0x0140_0000 window at `_BWT3`.
  - So on the originals a `_SCKA` or `_STRA` pulse is about 4 BCK (≈ 250 ns) [inferred from the acknowledge].

### 4.1 Panel handshake register 0x0110_0000

On a write, SERVAL/SOLDAT use the even byte:
- **DD15 (bit 7)** sets `_CPFP` = /bit 7. It is a transparent latch, released (high) by `_RESET`.
- **DD14 (bit 6) gives a `_FPRT` pulse.**
  - The write drives SOLDAT pin 14 high. That node is the 1 nF capacitor with R1 10 kΩ to ground (docs/09 §2.3:
    "RC timing node, use unknown").
  - `_FPRT` is driven low while the node still reads high, for about 10 µs.
  - `_FPRT` is the panel 68HC05's `/RESET` (docs/09 §4).

So 6.7.0's `io_fp_write` (0x7d8ce), which starts by writing 0x40, **resets the panel processor before every
command it sends**. It then waits up to 1000 polls for `-FPCP` low; the error message for that is "no response
after restart/rewrite". `io_fp_read` (the polls) does not write 0x40.

The LC584 capture `fp2.sr` (docs/16 §2.2) shows the same:
- an 8.5 µs `-FPRT` pulse 0.9 ms before the CPU→panel frames at 12.78 s;
- no pulse before any of the polls

[measured 2019, read 2026-11-27]. docs/02 and docs/16 called the 0x40 write "attention" (a guess).

## 5. CPU3 bus interface [listing, simulated]

- **BCK.** BUSARD divides HBCK (32 MHz) by two in a register. BCK is 16 MHz and `_BCK` is its complement; both
  step on HBCK's falling edge.
- **`_BAS` and `_BDS`.** A two-bit state machine (M1, M0) on the same clock starts the backplane cycle on a BCK
  falling edge after `_FAS`.
  - `_BAS` falls on that edge. On reads `_BDS` falls with it; on writes `_BDS` falls one BCK later, together with
    `_BWT1`.
  - INTIME steps on BCK falling edges too, so `_BWT1` falls exactly one BCK after `_BAS`, as on CPU2 [simulated].
- **DSACK.** The main-board `_DSACK0`/`_DSACK1` reach the 68030 as `_FSACK0`/`_FSACK1` only from one state of
  the machine and, except on reads, only while BCK is high. They are synchronised to the bus clock.
  - `_BAS` and `_BDS` end on the next state change, at the latest with `_FAS` [simulated with a simple 68030
    model; edge positions not measured].
  - BUSARD-B drops the terms that hold `_BAS`/`_BDS` low until `_FSACK`. In simulation its reads release `_BAS`
    one HBCK before `_BDS`.
  - The parts list names BUSARD-A. Which version is on the user's card is [open].
- **Byte lanes (TRICOT-A).** `_BUD` is the even byte (BD15..8). `_BLD` is the odd byte, or any word or long
  transfer.
  - Both follow `_FAS`, and **on reads both are asserted whatever the size**.
  - CPU2's BIDULE-A gives the same lanes with `_BAS` and does not force both on reads.
  - The adapter gates them with `_BDS` (docs/12 §3), later than either original.
- **`_FIN` (J1 B30)** is low during any `_FAS` cycle that is not a DRAM cycle (and in the DRAM column phase), so it
  flags off-card cycles. The 93xx main boards leave B30 unused (docs/13).
- **`_CCPU` (J1 C21), COPAIN-A.**
  - Low for CPU-space cycles, and for any cycle with BA30 = 0 outside `_DSOPER` (the main-board window).
  - High for main-board cycles, for BA30 = 1, and while `_RESET` is low.

  So on CPU3, as on CPU2, `_CCPU` is high on every cycle that addresses the main board. **The constant high that
  the adapter gives the 93xx is right for both cards.**
- **Local map (MINEUR-A, inside `_CPUPER`).**

  | Address | Device |
  |---|---|
  | 0x0100 | NVRAM |
  | 0x0110..0x0140 | `_SLCP` → the '139 for `_SCON`, `_SVID`, `_SPER`, `_SSER` (docs/09 §2.2) |
  | 0x0150 | SWFNT (font write) |
  | 0x0160 | MNX401 |
  | 0x0190 / 0x01A0 | the two MDS410s (`_SDISA` / `_SDISB`) |

  DSACK0 timing:
  - NVRAM, `_SCON`, video and 0x0150: `_BWT1`;
  - serial, 0x0170 and the BA24 = 0 peripherals: `_BWT3`;
  - I/O cards: `_PSACK`.

## 6. What this means for the adapter

1. **`_BWT`:** confirmed, nothing changes for rev C or rev D (docs/14 §4.1).
2. **Bus time-out:** the originals bus-error at BCK 15, about 940 ns. The 4 µs time-out on rev D (U12 Q6) is
   longer, which matters only for a slave slower than any original allowed.
3. **C21:** a constant high is right on both CPU cards (§5).
4. **Serial port:** our bit-banged frames (serial_bus.md §3) differ from the originals in two ways:
   - we pulse `_SCBA` only at the end (`SER_END`), never at a strobe;
   - each pulse lasts as long as our CTRL writes, not ≈ 250 ns.

   The first matters only for a sequence that relies on a strobe to drop the ADC0858 select. Ours always end
   with the deselect.
5. **Panel:** our firmware pulses `_FPRT` once, at boot (`sw/board/fp_board.c`), and sends its commands without
   it. Init, restart and polls work that way. If a command ever goes unanswered, pulse `_FPRT` before it, as
   6.7.0 does.
6. **Byte strobes:** ours come with `_BDS`; the originals' come with the address strobe, and CPU3 asserts both
   lanes on reads. No main-board slave that latches on `_BAS` with `_BUD`/`_BLD` is known. Keep this in mind if
   a byte register misbehaves.

## 7. Open

- Main-board PAL equations: RESINE (the MST412 strobes), RUELLE (DSACK on the 9374). These are not in this set.
- Which BUSARD version is on the user's CPU3 card, and the phase of HBCK against the 68030 clock.
- The `.GAL` fuse maps were checked against the `.DOC` equations only for INTIME-B and SERAIL-C (both match).
