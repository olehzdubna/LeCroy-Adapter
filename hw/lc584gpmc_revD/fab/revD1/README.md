# lc584gpmc rev D1 — fabrication files (2026-12-14, not ordered yet)

Generated from `../../lc584gpmc.kicad_pcb` (title block rev D1) with kicad-cli 10.0.4. The rev D files are in
`../`, the rev C files as ordered in `../../../lc584gpmc_revC/fab/`.

## Changes from rev D

Rev D1 is rev D with three small changes and a silkscreen clean-up (the user, 2026-12-14), made by `../../revd1.py` on
the routed board. No part was re-placed and no track was re-routed.
- **Side cut-outs.** The left and right edges have a cut-out 3 mm wide and 30 mm high, up from the bottom edge
  (y 120–150). There the board is 94 mm wide, x 53–147: the width of J1's mounting flanges. Only the GND pours were in
  those strips; they are refilled. J1's silkscreen outline, which lay 0.26 mm outside the flanges, is trimmed to the
  new edges.
- **J8 (battery, JST PH vertical) is on the top side.** It is flipped and turned so its pads stay where they were: pin 1
  VBAT at (91, 57), pin 2 GND at (93, 57). The housing sits 1.1 mm lower than the rev D housing did on the bottom side.
  It ends 0.4 mm short of the BBB's edge (x 95.4), so the plug stands beside the BBB.
- **Silkscreen labels** on the bottom side:
  - U26 is now above its chip and U14 below its own (they lay on top of each other between the two);
  - R3, R18, C20 and U1 lay on the BBB header pads. R3, C20 and U1 are now above their parts and R18 below;
  - R6 moves to the left of R6, which makes room for R18's label.
- **Silkscreen clean-up.** The 38 other labels that lay on a pad, on another label or on a silkscreen line are moved
  next to their own parts (both sides). C17 and R17 had no room for 1 mm text; their labels are 0.8 mm high.

## DRC

`drc_final.json`: 0 errors, 0 unconnected, and no silkscreen warnings (rev D had 59). The only 2 warnings are library
mismatches:
  - J7 (`BEAGLEBONEBLACK_FLIP`), its silkscreen moved to F.Fab on purpose, as in rev D;
  - J1, its silkscreen outline trimmed at the cut-outs.

The schematic-parity check (`--schematic-parity`) gives the same 260 entries as rev D. They are naming differences
only, and the connectivity matches (see `../README.md`).

## Upload

`lc584gpmc_revD1_gerbers.zip` holds the same set of files as rev D: Gerbers with Protel extensions, Excellon drill files
(PTH and NPTH separate, in mm, with drill maps) and the Gerber job file. Layer table: `../README.md`.

## Order parameters

As rev D (`../README.md`), except the outline:

| Item | Value |
|---|---|
| Size | 100 × 100 mm, with a notch and two cut-outs (below) |

- The notch, 18.8 × 3.2 mm, is in the top edge (x 110.8–129.5), for the BBB's RJ45.
- The cut-outs, 3 × 30 mm, are at the two bottom corners.
- The job file says 100.1 mm because it counts the 0.1 mm outline line width.

The two inner corners of the cut-outs (x 53 and 147, y 120) get the radius of the fab's router bit, typically
0.5–1 mm.

## Assembly (only if a PCBA service is used)

As rev D, except J8:
- **Top side** (the BBB side): 16 SMD parts, which are the parts between the BBB and J1 plus the LEDs: U7, U8, U10,
  C7–C9, C25, D1, F1, R1, RN1, RN3–RN5, D2 and D3. The top side also carries the through-hole parts J1, J2, J7 and
  **J8**.
- **Bottom side:** the other 76 SMD parts.

Placement files, in mm: `lc584gpmc_cpl_top.csv` (J8 is in it now) and `lc584gpmc_cpl_bottom.csv`. The bottom file has
KiCad's bottom-view coordinates; check the fab's preview.
