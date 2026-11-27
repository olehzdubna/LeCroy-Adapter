# lc584gpmc rev C: the board as built

This is the BBB GPMC adapter as ordered on 2026-10-25, with "LC584 BBB GPMC board rev C" on its silkscreen. It runs
in a 9304 and a 9374.

- **Source.** The KiCad project, generator scripts and BOMs are from the commit that produced the order. Gerbers
  made from `lc584gpmc.kicad_pcb` match the ordered ones in `fab/` apart from their date stamps (copper, mask,
  outline and silkscreen; checked 2026-11-27).
- **Naming.** Until 2026-11-26 this board was called rev D. The scripts and the schematic sub-sheet titles still
  say "rev D"; the board and the root sheet say rev C. The current docs call it rev C, and rev D is the next board
  (`../lc584gpmc_revD/`).
- **Hand changes on the built boards** (rev D builds them in):
  - the J1 C21 trace is cut (C21 is `_CCPU` on the 9374/9314; docs/16 §3.3a, docs/19 §1);
  - `_BWT1..4` are driven, with the RN7 bodge for 3 and 4 BCK (docs/16 §3.3a);
  - optionally, the U12 time-out moved from Q7 to Q6, 4 µs (docs/12 §3.1).
- **Fab files.** `fab/` holds the Gerbers and drills as ordered, the placement file, the final DRC and the order
  notes.

The design description is `docs/12_gpmc_board.md`, which now describes rev D and lists what changed from rev C.
`docs/13` and `docs/14` cover the connector and model differences that rev C was built for.

To regenerate anything here, use the flow in the top-level README.
