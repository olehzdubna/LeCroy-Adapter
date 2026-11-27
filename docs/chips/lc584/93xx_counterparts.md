# 93xx-only chips and their LC584 counterparts

Status: 2026-11-16. This file only maps the 93xx parts named in the task to the LC584 parts. The 93xx
register references are written separately under `docs/chips/` (not in this folder). Tags: **[read]**,
**[manual]**, **[inferred]**, **[open]**.

None of these chips is on the LC584 acquisition board (F9615-3 / 9614-3) [manual: LC684 parts list].

| 93xx chip | Where (93xx) | Function | LC584 counterpart | LC584 file | Same registers? |
|---|---|---|---|---|---|
| **MTR408** | 9374 / 9314 / 9304 main board | trigger comparator, 8 bits per source, 40-bit chain at 0x0141_4000 (docs/09 §3.4) | HTR420 (MTR418 die), 16 bits per source, 80-bit chain at 0x3441_4000 | htr420_trigger.md | no: same idea (coupling, slope, BWL), different width and bits [read] |
| **MFE409** | 9304 / 9314 front end | 16-bit word per channel at 0x0141_0000.. (docs/14 §1) | HFE444/HFE428 (MFE437?), 40-bit (9615) or 24-bit (9614) frame at 0x3441_x000 | front_end.md | no. The 9614-3 24-bit frame follows the 9374 **HFE419** 24-bit layout closely [inferred] |
| **MDX416** | 9374 main board | demultiplexer after the TDA8718 ADC, glitch/min-max capture, SRAM per channel (docs/09 §3.6) | HAM435 → HMM436/MAM424 | mam424_hmm436.md, ham435_digitizer.md | no [inferred] |
| **MDX407** | 9304 / 9314 main board | demultiplexer after the SP975088 ADC (docs/14 §1) | as MDX416 | as above | no [inferred] |
| **MDS410** | 9374 CPU card (F9302-1); CPU2 card at 0x0150_0000 (docs/15) | graphics / display processor, 48 MHz pixel clock (docs/09 §1) | none on the acquisition board; the LC584 CPU board uses a C&T 65545 VGA | – | not applicable |
| **MNX401** | 9374 CPU card; 9314/9304: A/B on the main board, C/D on the CPU card; CPU2 at 0x0160_0000 (docs/15) | min/max/histogram snooping the bus, enabled by BA31 → MNXE | MNX427 on the acquisition board, one per channel at 0x2348_x000 | mnx427.md | no [inferred] |

## Notes

- Other 93xx main-board parts with LC584 equivalents: MST412 ↔ MST429A, MCL404 + SMDAC703 (one DAC with a
  circular memory and S/H) ↔ 3 × MP7610, MTB411 ↔ MTB411A, `_SWREG` 0x0320_0006 ↔ CALOSC_BEEP 0x2346_0000
  [read: docs/09, docs/14].
- The bit-serial window layout (device strobes, +0x100 / +0x200 / 0x…F000) is the same on all models;
  only the top byte differs (0x0140/0x0141 vs 0x3440/0x3441) [read: docs/09].
- The PCD8584 + 74HC4351 + 24LC16 design is shared (93xx at 0x0308_0000) [read: docs/14 §5].
- Sources disagree on the 93xx chip at 0x0310_0000 + ch·0x4_0000: docs/18 §3 calls it "MMC413 acquisition
  control", scratch/l9374/findings_9374_mainboard.md "MDX416 per channel [chip inferred]" [open; for the
  93xx docs].
