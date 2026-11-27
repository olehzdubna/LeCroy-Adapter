# 08 — Project plan

Companion to [07_replacement_architecture.md](07_replacement_architecture.md) and
[10_spi_bus_engine.md](10_spi_bus_engine.md). Status 2026-10-23: firmware analysis done (docs 01–06),
architecture proposed, host link changed to SPI (doc 10), **no hardware work started** in this
project (an earlier BBB breadboard exists, see [hw_notes.md](hw_notes.md) §1).

## Resume here (next session checklist)
0. **Current step:** BBB GPMC board rev C (74-series logic, no CPLD; doc 12, `hw/lc584gpmc_revD/`): schematic and logic
   simulation done; next confirm the BBB footprint orientation (doc 12 §10.1), then PCB placement/routing. Rev B (doc 11) is superseded.
   Open items: doc 12 §10 (pin-mux, GPMC WAIT/timing on hardware, J1 mechanics, J2 keying, missing TIMEBASE 1/6 sheet).
1. Ask/record: acquisition-board label and revision (9614/9615/9616, rev "B"?), front-panel boards,
   CRT/PS wiring photos → put in `docs/hw_notes.md`.
2. Pick up Phase 0 captures (below) if the user has a logic analyzer and a working original CPU board.
3. In parallel, Track B (emulator golden traces) needs no hardware and can start immediately.
4. Open questions are listed in README.md and §"Open questions" of each report.
5. Predecessor LeCroy 9374 material (manual, 68k firmware, Ghidra project `ghidra9374/`) is summarised in
   `09_lecroy9374_reference.md` — check its §5 impact list before designing the bus engine.

## Track A — hardware

### Phase 0: Facts from the real scope (with the original CPU board still working)
| Task | How | Output |
|---|---|---|
| Board identity | read labels; EEPROM header via `$$I2C`/service page or after Phase 1 | board type/rev |
| DIP switch S6503 / straps T1..T9 | photo | model bits (doc 02 §4.5) |
| J7/J6500 signal directions | meter + scope on `_FAST`, `_FIN`, LINE, `_TA`, `_DBB`, PP1, PP2, `_BWT1..4` | direction table update in 06 |
| **Logic-analyzer capture at power-up** (≥34 ch: BA8..16, BA24..31, PP1/2, `_BAS`, `_BDS`, `_BUD`, `_BLD`, BR_W, `_DSACK0/1`, `_SCKA`, SDWA, SDRA, `_STRA`, `_SCBA`, `_ITMB`, `_INT4`, `_FIN`, `_FAST`, BCK, **`_BWT1..4`**) | adapter/extender between CPU board and J6500 or probe on CPU-board side | PP1/PP2 decode, serial timing, cycle timing, interrupt line of "acquisition done" |
| Remote register dump | `$$HA_MANUAL_CONTROL` via GPIB/RS-232 (doc 02 §5) for a few front-panel settings | golden register values |
| Front panel J2 | scope `_SCKD`/SDWD/SDRD/`_FPCP`/`_CPFP`, CK4M | FP timing |
| Power | which PS9611 rails feed the CRT; how power-on/off works | display/power plan |

### Phase 1: Bring-up on the 100 × 100 mm BBB board (doc 10 §7)
- Hand-wiring the 5 V side is what made the old breadboard tedious (hw_notes §1), so go straight to
  the small PCB. It needs only SPI + IRQ + reset to the host. A bench host (FT2232H/FT4222H on a PC,
  doc 10 §6.3) can test the engine before the BBB software exists.
- Bus-engine RTL v0: SPI slave (≤ 24 MHz, oversampled), CMD/RESP FIFOs, sequencer with the doc 10
  §3.3 commands, 68k-style cycle FSM, timeout/BERR, `_BWT1..4` taps, serial engine incl. CPU-local
  devices (front panel), 16 MHz/4 MHz clocks, reset control. Simulate against a bus model first.
- `libbus` (C, over spidev): batch builder with FIFO credit, rd8/rd16/wr8/wr16, probe,
  block_read16/8h, poll, ser_shift, wait_irq.
- **Acceptance tests (in order):**
  1. Probe absent address → BERR set, no BBB hang.
  2. Read MTC428 signature: byte at 0x2349_0007 == 0x96.
  3. Read Ser_SDRPJ (0x3440_6000, 8 bits) == photographed DIP setting; Ser_SDRPS straps.
  4. PCD8584 at 0x2341_0000 (or 0x2308_0000 — open question): read 24LC16 header "9614/9615/9616".
  5. Buffer memory write/read-back pattern at 0x2800_0000.

### Phase 2: Register-level toolkit
- Named-register library + interactive shell (`lcsh`): `get/set <reg>`, `dump <chip>`, like
  `$$HA_MANUAL_CONTROL`. Register tables generated from docs 01/04/05.
- Chip drivers: MCG426, MTB411A, MST429A, MTC428, MNX427, MAM/HMM, MP7610 DACs, FE 40-bit frame,
  HTR420, TV/EXT register, switchyard.
- Acceptance: reproduce the golden register values from Phase 0 / Track B for 3 test setups.

### Phase 3: First waveform
- One channel, fixed V/div (e.g. 1 V/div 1 MΩ DC), edge trigger on that channel, fixed timebase,
  single acquisition → MTC428 scan → read buffer memory → plot raw codes (PC or HDMI).
- Then: all 4 channels, AUTO/NORMAL/SINGLE FSM, V/div + offset tables, timebase table (doc 04 §3).
- Acceptance: CAL output square wave displayed with correct amplitude ±10 % (before calibration).

### Phase 4: Calibration
- Port the curve/work-point framework and CalFEGO, CalDiD, CalDiO/DiG, CalTrT, CalTPD (doc 03).
- Read factory constants from the acq-board EEPROM (never write it).
- Acceptance: compare with the performance-verification procedure (`manuals/Chapter 5 ... revB.pdf`):
  DC gain accuracy, offset, trigger level, channel-to-channel skew.

### Phase 5: Front panel (bus-engine local serial port, doc 10 §3.4; STM32 only as fallback)
- CK4M, `_FPRT`, byte handshake, init `81 5A 0D`, 30 ms poll, heartbeat `5F 0C`, key/encoder
  decoding, LED; driven by the BBB through SER/POLL8 commands. RTC (I2C chip) + serial-number storage.
- Acceptance: every key and encoder reported; panel restart after unplug.

### Phase 6: Product UI
- Screen layout (grid, traces, menus driven by front-panel soft keys), measurements, zoom/math,
  storage to USB, SCPI over TCP.

### Phase 7: Advanced modes and options
- RIS, sequence (segmented, MTB timestamps), roll, peak detect, SMART triggers (MST429 53-mode
  table, doc 05 §4), TV trigger; optional GPIB via bus engine.

### Phase 8: Product PCB
- Revision 2 of the 100 × 100 mm board after Phases 1–5 (or an AI-64 variant, doc 10 §6.2: same
  link pins). Optionally OSD335x SiP instead of the BBB module, panel connectors (HDMI/DP, Ethernet,
  USB) on the rear, mounting in the 9601 slot.

## Track B — firmware emulation (no hardware needed)

Goal: run the original `main_ram_at_0x40000.bin` in a PowerPC emulator (Unicorn/QEMU-based harness
on a PC) with modelled peripherals, to obtain **golden register traces** for any front-panel
setting, and to answer open questions without the scope.

| Step | Detail |
|---|---|
| B1 | Unicorn PPC32 BE harness: load image at 0x40000, r1/r2/r13 from doc 00, stub boot services 0x110/0x160/0x180/0x1A0/0x1C0/0x3A0 (doc 02 §0), RAM 0x144 = DRAM size |
| B2 | MMIO models: serial window (log frames per device via `ser_shift` semantics), parallel window (MTC428 sig 0x96, DIP/straps values, EEPROM image from the real board or synthetic), bus-probe answers per fitted chip, RTC, interrupt controller |
| B3 | Front-panel model: inject key/encoder events via the 68HC05 protocol (doc 02 §4.2) |
| B4 | Optional: 65545 VGA model to dump screenshots (validates UI understanding) |
| B5 | Trace exporter: for each setting change → ordered list of (register, value). Compare with Track A Phase 2 |

Later B could even drive the real acq board through `libbus` (emulated CPU, real hardware) as a
diagnostic fallback — speed permitting.

## Track C — documentation upkeep
- Keep `docs/names_merged.csv` + Ghidra project as the single source of names; re-run
  `tools/ApplyNames.java` after adding names.
- Every hardware-verified fact: update the relevant report and remove its **[verify]** tag.

## Bill of materials (prototype, indicative)
| Item | Qty |
|---|---|
| BeagleBone Black (rev C) + 8 GB µSD | 1 |
| 100 × 100 mm board (doc 10 §7): LCMXO2-4000HC-TQ144, 6 × SN74LVC16T245, DIN 41612 C 3×32 male, DS3231SN + coin cell, 74HCT buffers, 64 MHz oscillator, 22–33 Ω arrays, BBB cape headers | 1 |
| FT2232H or FT4222H module (bench SPI host) | 1 |
| Lattice-compatible JTAG cable (or BBB GPIO JTAG) | 1 |
| (optional) BeagleBone AI-64 as alternative host | — |
| HDMI panel (1024x768 / 1280x800, ~9–10") or eDP panel + HDMI→eDP board | 1 |
| Logic analyzer ≥34 channels (Phase 0) | 1 |
