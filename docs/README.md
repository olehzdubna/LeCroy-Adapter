# LC584 CPU-board replacement — documents

**The LC584 runs on the adapter board since 2026-12-12** (docs 12, 20, 22 to 26, `lc584/`, `log/`); docs 07, 08, 10 and 11 are plans of October 2026 that were not
built that way. Everything below the table was written on 2026-10-11, before there was hardware, from the firmware `lc58x930.raw` (LC58X.BIN,
2003-03-27) and the LC684 / 9601-11 / 9615-3 schematics; what has been measured since is in the documents.
Update 2026-10-23: 100 × 100 mm BBB board rev B (CPLD + PRU, no level translators) generated (doc 11, `hw/lc584bbb/`).
Update 2026-10-23 (later): **rev C** = BBB GPMC + 74-series logic, no CPLD/FPGA; schematic + logic simulation (doc 12, `hw/lc584gpmc_revD/`).

## Reports
| File | Content |
|---|---|
| [00_overview.md](00_overview.md) | Firmware container, unpacking, memory map, file/tool index, manual facts |
| [01_register_access.md](01_register_access.md) | Register class library, bit-serial engine, full register map, interrupts, **bridge requirements (§9)** |
| [02_init_and_selftest.md](02_init_and_selftest.md) | Boot monitor, init order, board/model identification, self-tests, service/debug modes |
| [03_calibration.md](03_calibration.md) | All auto-cal procedures (CalFEGO, CalDiD/DiO/DiG, CalTrT, CalTPD), DAC curves, EEPROM cal layout |
| [04_acquisition_timebase.md](04_acquisition_timebase.md) | MCG426/MTB411/MST429/MTC428/MNX427/MAM chip maps, TIME/DIV→clock, arm/stop, modes, readout |
| [05_frontend_trigger.md](05_frontend_trigger.md) | Per-channel 40-bit FE frame, relays, V/div tables, MP7610 DACs, HTR420, MST429 mode table |
| [06_hardware_interface.md](06_hardware_interface.md) | J7/J6500 connector pinout, acq-board serial address decode (from schematics) |
| [07_replacement_architecture.md](07_replacement_architecture.md) | **Proposed replacement**: BBB + bus-engine CPLD + HDMI panel; backplane interface, bus-cycle/serial engine, FP link (host link superseded by 10) |
| [09_lecroy9374_reference.md](09_lecroy9374_reference.md) | Predecessor LeCroy 9374 (68030 CPU board): serial-interface GALs, connector, register docs; impact list on LC584 open items |
| [10_spi_bus_engine.md](10_spi_bus_engine.md) | **SPI-linked bus engine**: link protocol and command set, throughput, BBB vs. BeagleBone AI-64 hosts (same pins), 100 × 100 mm BBB board plan; §6.2.1: AI-64 lacks GPMC AD15, so BBB + Ethernet to a J721E; §6.4: FT601 (needs an FPGA) and STM32N6 FMC (non-muxed, workable) |
| [11_bbb_board.md](11_bbb_board.md) | **BBB host board 100 × 100 mm, rev B**: LC4256ZE 5 V-tolerant CPLD drives J6500 directly, BBB PRU0 = sequencer + serial frames; placement, pin plans, LA headers, Digi-Key BOM; KiCad project `hw/lc584bbb/` |
| [12_gpmc_board.md](12_gpmc_board.md) | **The adapter board: BBB GPMC board rev C and rev D (both built; rev D runs the LC584 since 2026-12-12), rev D1 (not ordered)** (LC584, 9374, 9314): GPMC AD-mux + '573 address latch, PAGE/CTRL/STATUS registers on CS5, discrete Intel→68k strobe logic, DSACK→WAIT, BERR timeout (rev C 8 µs, rev D 4 µs), selectable `_BWT` delay; netlist logic simulation; Digi-Key BOM; KiCad project `hw/lc584gpmc_revD/`. §11: the list of all sections "docs/12 §11.x" |
| [lc584/inputs.md](lc584/inputs.md) | **LC584, inputs**: VAR, 50 Ω, Grounded, coding rings, ProBus (AP020), zero correction |
| [lc584/sampling.md](lc584/sampling.md) | **LC584, channels and rates**: 2, 4 and 8 GS/s, the interleave, Channel Use, slow clocks |
| [lc584/acquisition.md](lc584/acquisition.md) | **LC584, ways to acquire**: roll, sequence, RIS |
| [lc584/readout.md](lc584/readout.md) | **LC584, readout**: peak detect, histogram and level crossings by the MNX427, many sweeps a request, HBCKC at 32 MHz, DMA |
| [lc584/trigger.md](lc584/trigger.md) | **LC584, trigger**: edge, SMART triggers, levels, hysteresis, couplings, hold-off, window, EXT and line |
| [lc584/generators.md](lc584/generators.md) | **LC584 with signal generators**: trigger tests, frequency response to 2.4 GHz, filters |
| [log/bringup.md](log/bringup.md) | **Diary of the rev D bring-up** in the 9314 and the LC584, 12 to 20 December 2026 |
| [log/gain_calibration.md](log/gain_calibration.md) | **Diary of the gain calibration** of the four inputs, 13 and 14 December 2026 |
| [13_connector_9314_vs_lc584.md](13_connector_9314_vs_lc584.md) | **LC584 J6500 vs 9314 processor-card connector**: the 12 pins that differ, what changed, what is shared, consequences for rev C |
| [14_multi_model_compatibility.md](14_multi_model_compatibility.md) | **One board for LC584, 9374 and 9314 (+ 9304, runs on a 9374 CPU card; same PERSIL decode as the 9314)**: bus/connector comparison, 9304 register map, CPU2/CPU3 INTIME/COPAIN findings, the pins that differ, rev C hardware changes (`_BWT` drive, odd-byte BA0F, DSACK pull-ups, B31 option), software split, mechanics to measure |
| [15_cpu2_firmware_670.md](15_cpu2_firmware_670.md) | **93xx CPU2 (68020) firmware 6.7.0**: EPROM banks, CPU-card and main-board address maps, serial device table, bus-error model detection (9304 = 9310-family class), driver implications |
| [16_9304_bringup_expectations.md](16_9304_bringup_expectations.md) | **9304 bring-up: what to expect**: front-panel protocol from 6.7.0 and logic-analyser captures (wire timing, messages, key/knob maps; FNT93 = font ROM), board identification and buffer-memory sizing test, first BBB test list |
| [17_rtems_software_plan.md](17_rtems_software_plan.md) | **Firmware plan for the BBB adapter on RTEMS 7** (replaces the Linux stack of 07 §6.2): what the beagle BSP/libbsd give, memory map + MMU, bus/model/panel/display/remote layers, boot and dev loop, phases (0–2 need no adapter) |
| [18_9304_init_sequence.md](18_9304_init_sequence.md) | **6.7.0 main-board init, in order, to replicate on the BBB**: the 37 steps of the init driver `c04a4`, the register map they use, autocal and first hardware apply, risk notes (relays, 50 Ω, overload poll), BBB plan part by part |
| [19_9374_bringup.md](19_9374_bringup.md) | **9374 bring-up with the rev C adapter**: first power-up (C21 floating) address map, front panel and buzzer OK, buffer memory read-only from the CPU until the MDX416/MTB411 write control is set up; next steps from the 8.2.2 firmware |
| [20_scope_ui.md](20_scope_ui.md) | **Scope screen and panel mock-up**: the wave port (binary frames, TCP 5001), the portable screen core `sw/ui` (RGB565), the Qt6 mock-up `sw/scopepanel` with a simulator, and the LC584's real screen `sw/scopegui` (§7) |
| [22_waveform_math.md](22_waveform_math.md) | **Waveform math and the CAL BNC**: traces A–D (zoom, arithmetic, averages, ERES, extrema, FFT, FFT average, functions, rescale) in portable C (`sw/math`) with the LC series' scaling rules, on the AI-64 screen with the MATH SETUP menus; UTILITIES, CAL BNC Setup (`calbnc`) |
| [23_demodulation.md](23_demodulation.md) | **Demodulation**: the constellation of a modulated carrier (BPSK, QPSK, 8PSK, 16-QAM) from full-rate records of one channel: carrier and symbol timing found in software (`sw/math/demod.c`), EVM, MER; MATH SETUP, DEMODULATION on the AI-64 screen |
| [24_cursors_parameters.md](24_cursors_parameters.md) | **Cursors and parameters**: the CURSORS/MEASURE menus on the AI-64 screen: time and amplitude cursors, 38 parameters in portable C (`sw/math/wmeas.c`), statistics |
| [25_persistence.md](25_persistence.md) | **Persistence**: ANALOG PERSIST and its menus on the AI-64 screen, the maps (`sw/math/wpers.c`), how the original does it |
| [26_status.md](26_status.md) | **Status pages**: the SHOW STATUS key on the AI-64 screen: acquisition, versions, trigger times, waveforms, memory, adapter; the adapter's `about` command |
| [21_front_panel_mechanics.md](21_front_panel_mechanics.md) | **9374 front panel mechanics**: official dimensions (service manual Fig. 8.11), the front layout and knob positions measured off the drawing, the F9354-5 keyboard assembly, the iPad 2 LCD, a parametric FreeCAD frame (`hw/front_panel_9374`) and what to measure |
| [hw_notes.md](hw_notes.md) | Observed hardware: old BBB breadboard (photos in `breakboard/`), **9615 receiver audit** (which acq-board inputs need 5 V CMOS levels), scope identity (to fill in) |
| [08_project_plan.md](08_project_plan.md) | **Phased plan + "resume here" checklist**, emulator golden-trace track, prototype BOM |
| `names_merged.csv` | 754 function names (applied in Ghidra project `ghidra/LC584.gpr`) |

## Key conclusions (2026-10-11, from the firmware alone)

1. **The acquisition board is self-contained analog + ASICs; the CPU board is "just" a bus master.**
   Connector J6500 uses rows A/B/C only: 16-bit 68030-style async bus (BD0-15, BA0-31, _BAS/_BDS,
   _BUD/_BLD, BR_W, _DSACK0/1), clocks (BCK 16 MHz, HBCKC, CK32K, LINE), 5 bit-serial lines
   (_SCKA, SDWA, SDRA, _STRA, _SCBA), PP1/PP2 window selects, interrupts (_ITMB, _INT4, _FIN), power.
   5 V TTL. Power comes *from* the acquisition board.
2. **Two access paths:**
   - *Bit-serial* window 0x3440_0000–0x3441_FFFF: front end (40-bit frame/channel), ADC trims
     (80-bit), precision DACs (MP7610, 24-bit frames), switchyard, trigger comparators (HTR420),
     status reads (overload, straps, DIP switch). One engine `FUN_00192b50`: data bit at base+0x100,
     strobe base+0x200, end-of-frame 0x3440F000, MSB-first, one bit per bus access on D7/BD15.
   - *Parallel* window 0x2300_0000–0x234B_FFFF + buffer DRAM 0x2800_0000+ch·8MB: MST429A trigger
     (0x2342), MTB411A timebase/TDC (0x2343), MCG426 clock gen (0x2344), I2C PCD8584 (0x2341),
     CAL/beep (0x2346), MNX427 (0x2348), MTC428 (0x2349, sig 0x96), MDA430 (0x234A), MAM memory (0x2300).
3. **No bitstreams to download** — the MTC428 CPLDs are pre-programmed on the board.
4. **Factory calibration lives on the acquisition board** (24LC16 I2C EEPROM, "9614/9615/9616"
   header + per-channel records). Everything else (FE gain, ADC interleave delay/gain/offset,
   trigger thresholds, propagation delay) is re-measured at boot / on temperature drift → stays in RAM.
5. **Model identity** = acq-board DIP switch (Ser_SDRPJ: 0 = LC584A) + straps + EEPROM + probing.
6. **Acquisition flow**: program MCG426 divider/interleave + MTB411 pre/post blocks + MST429 trigger
   mode → arm (MTB CLR=0, MCG MC=0, MTB SS=1, MCG SS=1) → acquisition-done interrupt (firmware
   uses level 1) / MTB status poll → MTC428 scan moves HMM436 data via MNX427 into buffer DRAM →
   CPU reads 16-bit words (ADC code in high byte) from 0x2800_0000+ch·8MB. No DMA, no hardware averaging.

## What the replacement must provide (2026-10-11; what was built: doc 12)

**Acquisition-board side (J6500)** — FPGA bus engine (MachXO2) behind an SPI link with queued
commands (doc 10; USB3/FT601 was the earlier idea), ~70–80 signals with 5 V level translation:
- 68k-style async master cycles (8/16-bit) with _DSACK wait and ~10 µs bus-error timeout; PP1/PP2 generation.
- Bit-serial frame engine: write-N-then-strobe, strobe-then-read-N, exchange, LSB-first variants;
  frames of 8/16/24/32/40/80 bits; keep ≥0.3–0.5 µs per bit until timing is measured.
- Local "poll until bit = x" (MTC busy, MTB/MCG status, I2C), ordered write queue.
- Sequential 16-bit block read with address auto-increment (waveform readout, up to 4 MB/ch).
- Interrupt forwarding (_ITMB, _INT4, _FAST, maybe _FIN) to a host GPIO, plus queued WAIT_IRQ.
- Clocks the CPU board used to supply: BCK/_BCK 16 MHz, HBCKC, CK32K (32.768 kHz), LINE(?).

**CPU-board functions to re-create (not on the acquisition board):** video (the LC584 has a CRT —
to be replaced by an HDMI/eDP panel, see 07), front-panel 68HC05 link (bit-serial _SFPR + handshake at
0x3470_0000), floppy, printer, GPIB/RS-232 (small-peripheral J9), RTC (serial number lives in RTC RAM),
NVRAM, watchdog/LED, power-supply control lines on J7 (check _PPOFF / overheat shutdown, doc 02 §6).

## Biggest open questions (as of 2026-10-11)
1. CPU-board decode of the 0x23/0x28 windows → exact PP1/PP2/BA pattern at the connector.
2. ~~Electrical meaning of serial offsets~~ largely answered by the 9374 predecessor (doc 09): data latched on every access, BA8 → `_SCKA`, BA9 → `_STRA`, F000 → `_SCBA`; exact pulse timing and `_BWT1..4` encoding still need a capture.
3. Which acq-board variant is in this LC584 (9614 / 9615 / 9616, rev "B") — encodings differ.
4. Interrupt wiring (firmware levels vs. manual table) and acknowledge mechanism.
5. Missing schematic sheets: Timebase 1/6, ADC memory channel B 1/2.

## Suggested next steps (as of 2026-10-11, detailed in 08_project_plan.md)
1. Read the board label / EEPROM header of the real acquisition board.
2. Logic-analyzer capture on J7 of the original CPU board at power-up (verifies serial frame
   timing, PP1/PP2 decode, interrupt lines) — the docs give expected sequences to compare against.
3. Prototype the FPGA bus engine; first test = read MTC428 signature 0x96 and the DIP switch.
