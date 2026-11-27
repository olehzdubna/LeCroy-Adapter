# lc584gpmc rev D: the next board (not built yet)

Rev D is rev C with its hand changes designed in, and new mechanics for the LC584's shield (`docs/12`):

**Logic changes:**
- a selectable `_BWT` delay: U26 CD74AC153, CTRL bits 14/15;
- U24 becomes a CD74AC175;
- a 4 µs bus time-out (U12 Q6);
- R16, 0 Ω, links PP1 to J1 C21. Leave it out to isolate C21.

**Mechanics:**
- the BBB sits upside down above the top side, on 2 × 23 headers (J7);
- J1 hangs 5.3 mm past the board edge, measured to row a;
- J2 is a right-angle header on the top side.

**Parts:**
- Under the BBB, the parts are on the bottom side.
- Below the BBB's lower edge, the bottom side is too close to the shield, so the parts between the BBB and J1 are
  on the top side. The status LEDs D2/D3 are on top too.

**Status (2026-11-27):**
- **Schematic:** the netlist matches `circuit.py` (200 nets), ERC gives 1 known warning, and the logic simulation
  passes at 0.3×, 1× and 1.75× delays.
- **PCB:** routed with 4021 segments and 574 vias. DRC: 0 errors, 0 unconnected.
- **Fab files:** in `fab/`, with a README that has the order and assembly notes. This board has SMD parts on both
  sides.
- **Before ordering:** check the BBB height on the headers, the standoffs, and J1's edge distance against the real
  connector, the shield and the card guide (`docs/12` §10).

| File | What |
|---|---|
| `circuit.py`, `chips.py` | parts, pinouts and nets: the source of truth |
| `gen_sch.py`, `schlib.py`, `schdraw.py` | schematic generator, drawn with wires, gates and buses |
| `check_kicad.py`, `sim.py` | ERC + netlist comparison, logic simulation |
| `bom.py`, `bom_lcsc.py` | `bom.csv` (Digi-Key), `bom_lcsc.csv` (LCSC/JLCPCB) |
| `gen_pcb.py`, `autoplace.py` | placement → `lc584gpmc_placed.kicad_pcb` |
| `route.sh`, `finish.sh`, `route_prep.py`, `merge_routes.py`, `finish_*.py`, `ripup.py`, `local_rip.py`, `pour.py` | routing → `lc584gpmc.kicad_pcb` |
| `lc584gpmc_sch.pdf`, `lc584gpmc_pcb_{top,bottom,in2}.pdf` | plots |
| `lib/` | project symbols and the BBB footprints (`BEAGLEBONEBLACK_FLIP` for the upside-down BBB) |

The flow is in the top-level README. The routing writes its intermediates to `route/`, which is not tracked.
