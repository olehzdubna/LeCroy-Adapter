# LeCroy LC584 firmware — reverse-engineering overview

Goal: understand everything the firmware does with the scope hardware (init, self-tests,
calibration, acquisition modes, timebase, trigger, front-end), so that the obsolete PPC603e
CPU board can be replaced by a modern SoC (likely talking to the mainboard through a
USB3 <-> parallel bus bridge).

## Firmware container (`lc58x930.raw`, 1.9 MB flash dump)

| Offset | Content |
|---|---|
| 0x000000–0x01C1C0 | Boot monitor "Monitor PPC603E V5.0 28-Sep-98", PCMCIA loader/debugger. Runs from 0xFFF00000, copies ROM[0x188..0x1C1C0] to RAM 0x40 (RAM addr = file off − 0x148). |
| 0x020000–end | FAT12 volume "LECROY": `LECROY_P/LC58X.BIN` (1,701,610 B, 2003-03-27) |

`LC58X.BIN` = Okumura LZSS (N=4096, F=18, THRESHOLD=2, flags LSB-first, 1=literal), back-ref
`b0 = dist&0xff, b1 = ((dist>>4)&0xf0)|(len-3)`, `pos = (r - dist) & 0xfff` (relative distance —
non-standard). Decoder: `tools/unlzss.py`. Output = 193 records `{u32 LE addr, u32 LE len, data}`
(parsed by boot `FUN_0000ba50`), forming one contiguous RAM image 0x00040000–0x00341B6C.

## Main program
- PowerPC 603e, big-endian, C++ (vtables, `new` = `FUN_002fff94(size)`), loaded at 0x40000, entry `_start` 0x40000.
- r2 (SDA2 base) = 0x0030B350, r13 (SDA base) = 0x00349B10, stack top 0x37FF0. RAM 4 MB (0–0x3FFFFF).
- ~9,782 functions; many diagnostic strings (resolved as `s_...` in decompile).
- String class: `FUN_001f0bfc(&str, "literal")` = construct, `FUN_001f0cc4(&str,0)` = destroy, `FUN_001f0dd4` = append.

## Memory map (from code)
| Range | Use (known / guessed) |
|---|---|
| 0x0000_0000–0x003F_FFFF | DRAM |
| 0x3420_0000 | read-only status (seen in 0x7061c, 0x2f7e40) |
| 0x3430_0000 | system I/O block (CPU board): 0x80–0x87 RS-232 UART; 0xC0–0xDC GPIB controller; 0x200/0x240 ?; 0x800–0x807 floppy controller |
| 0x3440_0000–0x3441_BFFF | **Acquisition-board bit-serial devices** (front end, ADC ctrl, DACs, status; 0x1000 stride, see 06_hardware_interface.md) — accessed via getter functions 0xBFEC8–0xC0078 and 0x8ACCC–0x8AD14 |
| 0x2000_0000–0x2FFF_FFFF | uncached acquisition-board PARALLEL window (addresses from table built by FUN_000bb55c): 0x2300_0000 HMM/MAM acq memory; 0x2342_0000 MST429A trigger; 0x2343_0000 MTB411A timebase/TDC; 0x2344_0000 MCG426 clock gen; 0x2346_0000 CALOSC/beep; 0x2348_0000/0x234A_0000 MNX427/MDA430 (one-hot ch in A15..12); 0x2349_0000 MTC428 transfer ctl (sig 0x96 @+7); 0x2800_0000+ch*8MB buffer DRAM. See 04_acquisition_timebase.md |
| 0x3450_0000, 0x3454_0000, 0x3458_0000 | Centronics printer status/data |
| 0x345C_0000–0x345C_0007 | floppy (msfloppy.c) |
| 0x3460_0000.. (0x3460_5000, 0x3460_7000) | getter `FUN_002f7cd4` (5 callers: 0x188ea0, 0x27a57c..0x27a7f4) — display? |
| 0x3470_0000/01 | ? (front panel / misc) |
| 0x3480_0000 | write-only (10 writers) — LEDs/watchdog/beeper? |
| 0x3800_0000–0x3800_000A | PCMCIA card / attribute space (0x18f734.. "Coverage data", "Card cleared") |

### Acquisition hardware getters (return base addr) and their (constructor) callers
| Base | Getter | Users |
|---|---|---|
| 0x34400000 | bfee0, bfef4 | 8b998 (Ser_SDRAD, Ser_OVFEOR), 9693c, d6b60 |
| 0x34401000 | bfee8, bff08 | 8b998 (Ser_OVHAMOR), ad8e0 (mst429_status_MSTVAL) |
| 0x34402000 | bff50 | 8b998 (Ser_WDOGINT) |
| 0x34403000 | bff14 | ad8e0 (mst429_status_MSTTR) |
| 0x34404000 | bfefc | d7074 |
| 0x34405000 | bfed4 | 8c9bc (Ser_SDRPS) |
| 0x34406000 | bfec8 | 8c9bc (Ser_SDRPJ) |
| 0x34408000/9000/A000/B000 [ch 0..3] | bffd0(idx) | 9bea4 |
| 0x34408000,8800,8C00,9000,9400,9C00,A000 | 8accc..8ad14 | 8a144 |
| 0x34410000/1000/2000/3000 [ch 0..3] | bff80(idx) | 94b34, 9648c |
| 0x34414000 | bff20 | b67dc |
| 0x34415000 | bff2c | c8240 |
| 0x34416000 | bff38, bff68 | 9b2a8 |
| 0x34417000 | bff44 | 8b998 (Ser_TRPRG) |
| 0x34418000 | bff5c | c017c, c0624 |
| 0x34419000/0x3441A000 | c0024(idx) | 9af28 |
| 0x3441B000/B400/B800 | c0078(idx) | 9230c, 92388, 92404, 92480, c00e8 |
| 0x3441BC00 | bff74 | b9ec0 |

Register-object constructors: `FUN_000fab94(obj, base, name)` ("Ser_*" serial registers),
`FUN_0009ca84`, `FUN_000fa8c8` (mst429 status). Strings like
`HA_MULTI_SEGMENT::StopAcquisition(): Access to register %s failed` show registers are named objects.

## Files (the author's working tree: the firmware image, Ghidra output and manuals are not published)
- `extracted/main_ram_at_0x40000.bin` — flat image
- `extracted/main_decompiled.c` — Ghidra decompile of all functions (`//==== NAME @ ADDR` headers)
- `extracted/main_listing.asm` — disassembly (`;==== NAME @ ADDR` headers, `;->` refs)
- `extracted/func_index.tsv` — entry, name, size, callers, callees, io refs (addr:R/W), strings
- `extracted/vtables.txt` — function-pointer tables (vtables) in data
- `extracted/hw_getters.txt`, `hw_named_objects.txt`, `io_register_hits.txt`
- `extracted/boot_decompiled.c` — boot monitor decompile (RAM base 0)
- Ghidra project: `ghidra/LC584.gpr` (do not open concurrently for writing)
- Reports: `docs/NN_topic.md`

## Hardware facts from the LC684 service manual (sibling model; the manual is not in this repository)
- **CPU board** F9601-11 (96 MHz) / F9602-1 (200 MHz), MPC603e. Schematics `manuals/Schematics/S9601-11.pdf`, `S9602-1.pdf` (scanned images).
  Two "worlds": 32-bit (CPU, DRAM, VGA 65545) and an **8/16-bit 68030-style bus** via **MC68150 dynamic bus sizer**
  (16 MHz bus clock, _BAS/_BDS, _DSACK1..0 acknowledge, bus error after ~153 wait states via GAL RETINE).
  **The acquisition board is the only 16-bit peripheral.** Decode GALs: GRANDS (main: VGA/DRAM/card/flash/acq/other), PETITS (8-bit CS), A30 mux (IRQ ctl, small periph, serial I/F, flash 1/2, status regs).
- **Serial interface** (GALs SEVERE/SAVEUR): each read/write access to the serial address shifts ONE bit (the byte's MSB); 8 accesses per byte; command byte then data.
  Device select by address: _SSER, _SFPR, _SLED, SRTC; clock _SCKA; data SDWA/SDRA (Acquisition board devices) and SDWD/SDRD (Digital/CPU-board devices: RTC 68HC68T1, option GAL CLExxx, front-panel LED).
  => the firmware "Ser_*" register objects are almost certainly these bit-serial devices on the acquisition board.
- **Interrupt controller uPD71059**: L0 acquisition board, L1 small periph, L2 RS232, L3 GPIB, L4 small periph/acq (unused), L5 RTC (128 Hz), L6 **time base (acq board)**, L7 test.
- Watchdog TL7770 must be serviced every few ms; RTC 128 Hz interrupt keeps bus active.
- Flash: 2x Intel 28F008 (1 MB) with 12 V Vpp switch (_EPPP); NVRAM 32 kB battery-backed; floppy controller MCS3201 (polled); Centronics write-only latches; PCMCIA I/II; GPIB/RS232 board F9301-4 (TNT4882 + ST16C650, "address 0180 0000–0180 00FF" in manual's notation).
- **Acquisition main board F9615-3** (schematic `manuals/Schematics/9615-3/Page N.pdf`, 60 pages): MTC428 EPLD pair (µP control/transfer controller), HFE444/HFE428 front-end hybrid + MFE437, HSY430 switchyard (channel interleave), HTR420 trigger discriminator, MTR418, **MST429A smart trigger**, HAM435 (MSH437 S&H + MAD422 500 MS/s 8-bit ADC), HMM436 acquisition memory (MAM424, up to 4 MB/ch), MNX427 min/max/histogram, buffer memory SIMM DRAM (16 MB), **MCG426 clock generator** (12.5 MHz–2 GHz sampling clocks), **MTB411A time base** (TDC interpolator, real-time computation).
- Front end: relays RL0..RL6 (50Ω/1MΩ, ÷10 (50Ω path), ÷20 (1MΩ path), AC/DC, cal), offset, fine gain, BWL 25/200 MHz; one precision DAC + circular memory refreshing a multiple sample-and-hold (all analog controls, incl. trigger thresholds). DC cal control common to 4 channels; 2 analog controls per channel.
- Channel modes: 4-ch (each ADC pair per input), 2-ch (ch2, ch3 inputs, ADCs combined), 1-ch (PP096 adapter between ch2/ch3 BNCs, all 4 ADCs). Register `digitizerInSel` values 0x66 (4-ch) and 0xA5 (1/2-ch) shown in Fig 4-9/4-10.
- Trigger coupling: AC (~10 Hz), LF REJ (50 kHz HP), HF REJ (50 kHz LP), TBWL (25 MHz LP); TV trigger LM1881 (bit TVS, _TVINV).
