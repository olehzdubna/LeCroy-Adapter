# CLAUDE.md

Guidance for Claude Code (claude.ai/code) in this repository.

## What this is

A replacement CPU for the LeCroy LC584 and 93xx oscilloscopes (9304, 9314, 9374). A BeagleBone Black on an adapter
board drives the scope's original 68k-style backplane through the AM335x GPMC and 74-series logic. The firmware runs
on RTEMS 7, not Linux. See `README.md` for the layout and the status, and `docs/README.md` for the docs index.

One board and one firmware serve all four models; model differences go in `sw/model/` and the docs, not in
separate builds (`docs/14`).

## Rules

- **No LeCroy material.** Do not add LeCroy firmware images, disassembly or decompiler listings, manual text,
  schematics or scans. The docs describe behaviour in our own words, with addresses and register values for
  interoperability. References in the docs to `extracted/...`, `manuals/...` or `archive/...` point at files
  that are deliberately not in this repository.
- **Licence.** New files are MIT. Third-party files keep their licence headers; list any new one in `THIRD_PARTY.md`.
- **Hardware is generated.** In `hw/lc584gpmc_revD/`:
  - `circuit.py` (with `chips.py`) is the single source of truth for parts and nets;
  - the `.kicad_sch` sheets, `bom*.csv`, the placed board and the routed board are outputs: change the
    generators, then regenerate;
  - do not edit the KiCad files by hand;
  - after `gen_pcb.py` changes `swaps.json`, rerun `gen_sch.py`, `check_kicad.py`, `sim.py` and the BOM scripts.
- **Front frames** (`hw/front_panel_9374/`, `hw/front_panel_lc584/`):
  - `front_panel.py` generates the STEP, STL and preview files; change its parameter table `P`, not the outputs;
  - every value in `P` keeps its source tag (`[user]` measured, `[drw]` scaled off a drawing, `[est]` and so on);
    see `docs/21` for the 9374 and the script's header for the LC584.
- **Rev C is frozen.** `hw/lc584gpmc_revC/` is the board as built and ordered; leave it unchanged. New work goes in
  rev D (or a new revision directory).
- **Schematic style.** Draw traditionally:
  - stock 74xx gate symbols, real wires, buses with entries;
  - global labels only where a signal leaves the sheet;
  - no label-only "netlist" sheets.
- **BOM.** Digi-Key oriented. `bom.csv` carries Digi-Key part numbers checked for stock and lifecycle;
  `bom_lcsc.csv` is the LCSC/JLCPCB alternative.
- **Docs.** Keep the numbered docs current when behaviour or hardware changes. Each doc has a dated status line,
  and docs/12 holds the board's result numbers (DRC, segments, vias). Write measured facts as measured, with the
  date, and keep them apart from inferences.

## Commands

Firmware (`sw/`; needs an `arm-rtems7` toolchain with the BeagleBone BSP and rtems-libbsd; set `RTEMS_PREFIX`):

```
make -C sw                          # build/adaptertest.exe, build/hdmitest.exe
make -C sw images                   # bootable µSD images
make -C sw deploy [APP=adaptertest] [BBB=<ip>]   # in-place update over the network (sw/README.md)
make -C sw/host                     # host tests with ASan + UBSan; run these after any change to bus/, model/, panel/, ui/
cmake -S sw/scopepanel -B sw/scopepanel/build && cmake --build sw/scopepanel/build   # Qt6 panel mock-up
cmake -S sw/scopegui -B sw/scopegui/build && cmake --build sw/scopegui/build       # AI-64 scope screen (desktop build)
```

Talking to a running adapter: `tools/bbbcmd.py HOST 'ad init' 'ad reset 0' ...` (command port 5000; telnet on 23
gives the same shell; the wave port is 5001, the front-panel event port 5002).

Hardware (inside a board directory; KiCad 10, set `KPY` to a python that imports `pcbnew`, `KICAD_CLI`,
`KICAD10_SYMBOL_DIR`, `KICAD10_FOOTPRINT_DIR`, and `FREEROUTING`):

```
python3 circuit.py && python3 gen_sch.py && python3 check_kicad.py && python3 sim.py
python3 bom.py && python3 bom_lcsc.py
$KPY gen_pcb.py                     # placement -> lc584gpmc_placed.kicad_pcb
./route.sh                          # about 1-2 h: Freerouting + finisher + pours + DRC -> lc584gpmc.kicad_pcb
```

Every change to the logic needs:
- `check_kicad.py`: netlist identical, ERC with only the known U9 warning;
- `sim.py`: all checks pass at all three delay corners.

The routed board needs 0 DRC errors and 0 unconnected items.

## Code layout (firmware)

- **Portable code** (`bus/`, `model/`, `panel/`, `ui/`): builds for both the BBB and the host. It reaches the
  hardware only through `struct bus_port` (`bus/bus.h`) and `struct fp_link` (`panel/fp.h`).
- **BBB only** (`board/`, `net/`, `sys/`, `app/`).
- **Style:** C11 with GNU extensions, tabs, short comments that say why. Keep the existing density and naming.
- **Numbers:** the bring-up shell prints and parses numbers in hex, like the LC584 serial monitor.

## Hardware cautions

The board plugs into a live backplane. Do not suggest powering or probing steps on a real scope without saying
what could go wrong. The model differences matter, for example:
- C21 is `_CCPU` on the 9374/9314;
- J1 B31 is the battery rail on the 9314, which is why R15 is fitted for the LC584 only.
