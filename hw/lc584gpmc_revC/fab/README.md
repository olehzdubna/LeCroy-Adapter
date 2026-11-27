# lc584gpmc rev C — fabrication files (2026-10-25, as ordered; the docs called this board rev D until 2026-11-26)

Generated from `../lc584gpmc.kicad_pcb` with kicad-cli 10.0.4. Final DRC: 0 errors, 0 unconnected
(`drc_final.json`; 61 silkscreen/library warnings are cosmetic).

## Upload

`lc584gpmc_revC_gerbers.zip` contains the gerbers (Protel extensions), the Excellon drill files (PTH and NPTH
separate, metric) and the Gerber job file.

| File | Layer |
|---|---|
| `-F_Cu.gtl` | L1 top: signals and a GND pour |
| `-In1_GND.g1` | L2: solid GND plane |
| `-In2_SIG.g2` | L3: signals |
| `-B_Cu.gbl` | L4 bottom: signals and a GND pour |
| `-F_Mask.gts`, `-B_Mask.gbs` | solder mask |
| `-F_Silkscreen.gto`, `-B_Silkscreen.gbo` | legend |
| `-F_Paste.gtp`, `-B_Paste.gbp` | stencil (all SMD parts are on top; the bottom paste layer is empty) |
| `-Edge_Cuts.gm1` | outline |
| `-PTH.drl`, `-NPTH.drl` | drills; the `*-drl_map.gbr` files are drill maps for reference |

## Order parameters

| Item | Value |
|---|---|
| Layers | 4, order F.Cu / In1 (GND) / In2 (signal) / B.Cu |
| Size | 100 × 100 mm, with a 18.8 × 10.8 mm notch in the top edge (x 115.8–134.6). The job file says 100.1 mm because it counts the 0.1 mm outline line width |
| Thickness | 1.6 mm, 1 oz outer and inner copper |
| Min track / space | 0.20 mm / 0.15 mm (power tracks 0.4 / 0.2) |
| Vias | 521 × 0.3 mm drill / 0.6 mm pad, 17 × 0.35 / 0.7 mm; through-hole only, no blind or buried vias |
| Smallest hole | 0.30 mm |
| PTH holes | 1.0 mm (J1 DIN 41612, J2 front-panel header), 1.1 mm (J7 BBB headers), 0.75 mm (J8 JST), 3.17 mm (4 BBB mounting holes in the J7 footprint) |
| NPTH holes | 2 × 2.85 mm (J1 locating pegs) |
| Surface finish | ENIG recommended (fine-pitch TSSOP; J7 pins are gold), HASL lead-free is acceptable |
| Solder mask / legend | any colour; white legend |
| Impedance control | not needed |

## Assembly (only if a PCBA service is used)

- BOM: `../bom.csv` (Digi-Key) or `../bom_lcsc.csv` (LCSC/JLCPCB, loads into the JLCPCB BOM upload). R15 is fitted
  for the LC584 only (see its note). J7 is not at LCSC: buy it at Digi-Key and solder it by hand.
- Placement: `lc584gpmc_cpl_top.csv` (mm, top side only). All parts are on the top side.
- Through-hole parts: J1, J2, J7 (2 stack-through headers), J8. They can be hand-soldered.
- Check the rotations of the TSSOP, SOIC and SOT-23 parts against the fab's preview before ordering; KiCad
  rotation zero can differ from the fab library.
