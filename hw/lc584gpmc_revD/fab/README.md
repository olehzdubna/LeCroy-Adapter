# lc584gpmc rev D — fabrication files (2026-11-27; built, first run 2026-12-12)

Generated from the routed rev D board with kicad-cli 10.0.4. `../lc584gpmc.kicad_pcb` is rev D1 since
2026-12-14; the rev D1 fab files are in `revD1/`.
The rev C files as ordered are in `../../lc584gpmc_revC/fab/`.

**Before ordering**, check the open mechanical items in docs/12 §10 item 3:
- the BBB height on the 2×23 headers and the M3 standoffs;
- J1's board-edge distance (5.3 mm to row a) against the real connector, the shield and the card guide.

## DRC

`drc_final.json`: 0 errors, 0 unconnected. There are 60 warnings, all cosmetic:
- 34 silkscreen overlaps and 25 silkscreen-over-copper. The Gerbers have the silkscreen clipped at the mask openings
  (`--subtract-soldermask`), so no legend lands on a pad.
- 1 library mismatch on J7: `BEAGLEBONEBLACK_FLIP`, with its silkscreen moved to F.Fab on purpose.

The file also holds a schematic-parity check (`--schematic-parity`). All 260 entries are naming differences only, and
the connectivity matches:
- 107 pads where the schematic gives the sheet-path name of the same net (`/sheet/NET` against `NET`);
- 92 unused pins, which the schematic names `unconnected-(…)` and the PCB leaves without a net;
- 61 footprints with an empty Description field on the PCB.

## Upload

`lc584gpmc_revD_gerbers.zip` contains:
- the Gerbers, with Protel extensions;
- the Excellon drill files, with PTH and NPTH separate, in mm;
- the Gerber job file.

| File | Layer |
|---|---|
| `-F_Cu.gtl` | L1 top: signals and a GND pour |
| `-In1_GND.g1` | L2: solid GND plane |
| `-In2_SIG.g2` | L3: signals and supply tracks |
| `-B_Cu.gbl` | L4 bottom: signals and a GND pour |
| `-F_Mask.gts`, `-B_Mask.gbs` | solder mask |
| `-F_Silkscreen.gto`, `-B_Silkscreen.gbo` | legend |
| `-F_Paste.gtp`, `-B_Paste.gbp` | stencils: SMD parts are on both sides (see Assembly) |
| `-Edge_Cuts.gm1` | outline |
| `-PTH.drl`, `-NPTH.drl` | drills; the `*-drl_map.gbr` files are drill maps for reference |

## Order parameters

| Item | Value |
|---|---|
| Layers | 4, in the order F.Cu / In1 (GND) / In2 (signal) / B.Cu |
| Size | 100 × 100 mm, with an 18.8 × 3.2 mm notch in the top edge (x 110.8–129.5) for the BBB's RJ45. The job file says 100.1 mm because it counts the 0.1 mm outline line width |
| Thickness | 1.6 mm, 1 oz outer and inner copper |
| Min track / space | 0.20 mm / 0.15 mm. GND fan-out stubs are 0.3 mm; supply tracks are 0.4 mm with 0.2 mm space |
| Vias | 553 × 0.3 mm drill / 0.6 mm pad and 21 × 0.35 / 0.7 mm; through-hole only, no blind or buried vias |
| Smallest hole | 0.30 mm |
| PTH holes | 1.0 mm (J1 DIN 41612, J2 front-panel header), 1.1 mm (J7 BBB headers), 0.75 mm (J8 JST), 3.175 mm (4 BBB mounting holes in the J7 footprint) |
| NPTH holes | 2 × 2.85 mm (J1 locating pegs) |
| Surface finish | ENIG recommended (fine-pitch TSSOP; J7 pins are gold); lead-free HASL is acceptable |
| Solder mask / legend | any colour; white legend |
| Impedance control | not needed |

J1's body overhangs the bottom board edge by about 7.4 mm (§9). This doesn't affect the fab, because the outline is
the plain rectangle with the notch.

## Assembly (only if a PCBA service is used)

**This board is assembled on both sides:**
- **Top side** (the BBB side): 16 SMD parts, which are the parts between the BBB and J1 plus the LEDs: U7, U8,
  U10, C7–C9, C25, D1, F1, R1, RN1, RN3–RN5, D2 and D3. The top side also carries the through-hole parts J1, J2
  and J7.
- **Bottom side:** the other 76 SMD parts, plus J8.

Files:
- BOM: `../bom.csv` (Digi-Key) or `../bom_lcsc.csv` (LCSC/JLCPCB). R15 is fitted for the LC584 only, and R16
  is optional; see their notes in the BOM.
- J7 is two 2×23 headers (the user's stock; at Digi-Key, not at LCSC). Solder them by hand.
- Placement, in mm: `lc584gpmc_cpl_top.csv` and `lc584gpmc_cpl_bottom.csv`. The bottom file has KiCad's bottom-view
  coordinates; check the fab's preview.
- Through-hole parts are J1, J2, J7 and J8. They can be hand-soldered.

Check the rotations of the TSSOP, SOIC and SOT-23 parts against the fab's preview before ordering, especially on the
bottom side. KiCad's rotation zero can differ from the fab's library.
