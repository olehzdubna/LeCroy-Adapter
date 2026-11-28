# 02 — Power-up, initialization, identification and self-tests

Scope: LC584 firmware 9.3.0 (LC58X.BIN, 2003-03-27) and boot monitor "Monitor PPC603E V5.0 28-Sep-98".
Addresses: boot monitor = RAM address (ROM file offset + 0x148 for the copied part; ROM runs at 0xFFF00000);
main program = RAM address (image loaded at 0x40000). `FUN_xxxxxx` = Ghidra name. Proposed names
are in `docs/names_02_init.csv` (entries named `boot_*`, addresses < 0x20000, belong to the boot-monitor
image `boot_ram_at_0x0.bin`; all others to the main program). **(guess)** marks inferences that are not proven by code.

Helper scripts: `scratch/init/` (`dis.py` capstone disassembler, `fn.py` decompile extractor,
`idx.py`/`reach.py`/`sumstr.py` call-graph walkers over `func_index.tsv`, `callargs.py`).
Detailed working notes: `scratch/init/boot_notes.md`, `diag_notes.md`, `id_notes.md`.

---------------------------------------------------------------------------------------------------

## 0. Executive summary (for the SoC replacement)

* **The CPU board has almost no configurable hardware.** DRAM, bus sizer and decode are GAL-based;
  the boot monitor only programs the PPC BATs/HID0, sizes DRAM through one latch (0x34700001),
  initialises the uPD71059 interrupt controller and the 68HC68T1 RTC, and loads LC58X.BIN.
  No memory test, no display init and no front-panel traffic happen in the boot.
* **The main program relies on resident boot-monitor services** at fixed low addresses:
  `0x110` read timebase, `0x160` µs delay, `0x180` *bus-probe* (read with machine-check trap →
  0 = absent), `0x1a0` install IRQ handler for vector level n, `0x1c0/0x1c4` FP save/restore,
  `0x3a0` set IRQ mask (returns old). Plus RAM 0x144 = DRAM size. Call counts in the main program:
  0x160 ×117, 0x3a0 ×82 (39 functions), 0x110 ×17, 0x180 ×16, 0x1a0 ×10, 0x1c0 ×3; the flash-update code
  also uses 0x390 (Vpp on) and 0x90/0x94 (DBAT0 restore). A replacement must emulate these
  (or the main program must be patched).
* **Everything on the acquisition board is detected by bus-probing** (`0x180`) and by
  read-back tests; a missing chip produces "No <chip> detected on board" in the *HA HW Error* log
  and error class 0xF. The firmware never downloads an FPGA/CPLD bitstream: MTC428 must already be
  programmed ("Or MTC428 not programmed" message, `FUN_0008b198`).
* **Board identity** = (a) signature byte 0x96 at MTC428 base+7 (or high nibble 0x1 at +6),
  (b) 2 KB I²C EEPROM (24LC16 via PCD8584 at 0x23410600) whose first 4 chars are "9614"/"9615"/"9616"
  followed by work-order/test-date header and per-hybrid calibration records,
  (c) Ser_SDRPS straps and Ser_SDRPJ DIP switch (model / memory / bandwidth options),
  (d) the number of populated channels and MAM memory chips found by probing.
  These feed a property table (MODEL_FAMILY, NUM_CHANNELS, USER_ACQ_MEMORY_SIZE, ...) used by the UI.
* **Two acquisition-board windows** are used by the firmware: the bit-serial devices at
  0x3440_0000–0x3441_FFFF (Ser_* objects) and a parallel register/memory window at
  **0x2300_0000–0x234B_FFFF and 0x2800_0000** (HA address map `FUN_000bb55c`, see §3.2).
* **No real power-on self-test** of ADCs or memories exists: the "test" is the probing/read-back in §3/§5.1
  (MTC428 signature, buffer-memory and MNX427 pattern read-back, 64 MAM chips BEEF/DEAD read-back).
  Real pattern tests exist only in the RS-232 Extended Debugger (jumper 0x34200000 bit1) and boot monitor.
* **Model** (LC584A/AM/AL/AXL, LC564A, LC554DL/LC564DL, DDA-110/120/125, LC68x) = Ser_SDRPJ DIP value
  + EEPROM board type + measured MAM memory + channel count + DRAM size (§4.5). Serial number lives in RTC RAM,
  ScopeID/option keys are derived from the acquisition-board EEPROM string and stored in flash sector 0x1F.

---------------------------------------------------------------------------------------------------

## 1. Boot monitor (ROM 0xFFF00000, RAM copy at 0x40..0x1C078)

### 1.1 Reset path
| Step | Address | What it does | Hardware |
|---|---|---|---|
| reset vector | 0xFFF00100 | MSR=0x1040 (ME, IP); copy ROM 0xFFF00188..0xFFF1C1C0 → RAM 0x40; `ba 0x100` | DRAM must work without setup (GAL controller) |
| `boot_reset_entry` | 0x1530 | DBAT0 0x0000_0000 256 MB cached; DBAT1 0x2000_0000 256 MB I+G; DBAT2 0x3000_0000 256 MB I+G; DBAT3 0xA000_0000 256 MB I+G; IBAT0 0 cached, IBAT1 0xF000_0000, IBAT2 0x3000_0000, IBAT3 0x8000_0000; MSR=0x3030 (FP ME IR DR); HID0=0xC000 (I+D cache on); DEC=0xC3500 | CPU only |
| `0x173c` | 0x173c | stack r1 = 0x2FFFC | |
| `boot_early_init` | 0x29e4 | `boot_rtc_init` 0x2828 → `boot_pic_init` 0x184c → enable EE | RTC, PIC |
| `boot_main` | 0x5398 | zero BSS 0x1C100–0x2A5E0; debugger check; `boot_hw_init`; load; jump | see below |
| loop | 0x1630 | if boot_main returns: dump regs (0x2af4) forever | |

`boot_rtc_init` (0x2828) – bit-serial device at **0x3440C000** (write data bit = MSB at base+0x100,
chip-select at base+0x200, deselect-all at 0x3440F000). Bytes sent (68HC68T1 protocol):
`B1 B0 00` (write ctrl=0xB0, int=0x00), `30` + 8 read clocks (read status = IRQ acknowledge),
`B1 B0 05` (ctrl=0xB0, interrupt ctrl=0x05 → periodic interrupt, 128 Hz per manual).

`boot_pic_init` (0x184c) – uPD71059 at 0x34000000 (A0=0) / 0x34000001 (A0=1):
`0x1B` (ICW1), `0xFF` (all masked), then `0xC4` (priority). Dispatcher `boot_irq_dispatch` (0x1918):
read vector at **0x34100000** (level = bits 2..0), **write 0 to 0x34800000 (watchdog retrigger)**,
call handler table 0x1B0A8[level], specific EOI `0x60|level` to 0x34000000.

### 1.2 `boot_main` (0x5398) decisions
1. **Debugger mode** if `0x34700001 & 0x20` (jumper) **or** PCMCIA attribute memory 0x38000003.. reads
   `"DBENABLE"` → remote debug agent `0x399c` on UART 0x34300080 instead of loading.
2. `boot_hw_init` (0x2dc0):
   * if `0x34700000 & 0x40` (cold-boot request from RETINE, **guess**) → clear NVRAM 0x34600000–0x34607FFF;
     write 0x40 to 0x34700000 (acknowledge).
   * `boot_dram_size` (0x2ca0): DRAM MAP bits in latch **0x34700001** (mask 0x44, shadow 0x1B92C);
     writes marker n at n MB (8,16,32,64) and reads back address 0 to detect aliasing; checks
     0x08000000 = 0x55AA; picks MAP 0x04/0x40/0x44; result (bytes) → **RAM 0x144** (main `FUN_002f7f94`, default 8 MB).
   * install IRQ handlers: level 2 = `0x277c` (RTC status read = 128 Hz tick ack), level 4 = GPIB ISR
     (debug only); unmask.
3. `boot_probe_devices` (0xb568): floppy (0x345C0000 status bit3==0) → flag 0x20, GPIB 0x343000C0 → 4,
   UART 0x34300080 → 8 (bus-probe).
4. `boot_load_main_program` (0xb690): DBAT1 temporarily → 0xF000_0000 (flash readable);
   try sources **floppy (1) → PCMCIA card (0) → internal flash (3)**; first FAT12 medium that has
   `LECROY_P\*.BIN` wins. PCMCIA status from 0x34700000 (bit4 set = no card, bit2 = ready,
   bit5 = WP, bit3 = battery — **guess**), card sectors at 0x38000000+n·512; flash sectors at
   0xFFF20000+n·512 wrapping into 0xFFE00000 (second 28F008).
   LZSS-decode to 0x200000 (`0xc254`), CRC-32 (`0xb9e0`, stored at 0x1B9AC, **never compared**),
   copy {addr,len,data} records (`0xba50`), flush/invalidate caches (`0xb8c0`), RAM 0x10/0x14 = loaded range.
5. `boot_rfi_to_context` (0x3e30): SRR0=0x40000, MSR=0xB030 (EE FP ME IR DR), HID0=0xC000, `rfi`.
   If nothing could be loaded it still jumps to 0x40000 (works only after a warm reset).

### 1.3 What the boot does **not** do
No DRAM test (memory tests exist only as interactive debugger commands, `0x15364`, patterns
0000 FFFF 0001 FFFE 5555 AAAA 3333 6666 CCCC 9999 1248), no VGA init, no front-panel I/O (FP routines
0xd8c4..0xdb38 and the "AUTOSETUP + MENU + RETURN" strings are present but unreferenced), no acquisition
board access except the RTC/serial-interface. The "LC5xx/PowerPC Hex Debugger" (0xb1e4) is dead code.

Unhandled exceptions print `vect=0x%x: pc=0x%x` byte-by-byte to the Centronics data latch
0x34580000 and spin until the watchdog resets the CPU.

---------------------------------------------------------------------------------------------------

## 2. Main program start-up

### 2.1 C runtime
| Address | Name | Action |
|---|---|---|
| 0x40000 | `_start` | r1=0x37FF0, r13=0x349B10 (SDA), r2=0x30B350 (SDA2); `bl crt_init`; `b exit` |
| 0x2f99f4 | `crt_init` | → `crt_clear_bss` 0x2f9940: memset(0x341B6C, 0, 0x73184) (BSS to 0x3B4CF0), argv={"a.out"}, then **`static_ctors` 0x302f7c**; then `main` 0x2f81f4 |
| 0x302f7c | `static_ctors` | 125 module initialisers (list in the decompile). Pure software except: `0x8c458` constructs the **HA object 0x305B1C** (`HA_ctor` 0x8ae50: logs "THA HW Error"/"HA HW Info", lock "HA HW Access", address map `0xbb55c`), `0xd7074` creates Ser_SDROV (0x34404000) register object, `0x1085f4` constructs the property object 0x30B868 (vtable 0x1086E8). No register writes. |
| 0x2f81f4 | `main` | `early_hw_init` 0x2f7e40; `system_init` 0x19ea24; `main_loop` 0x19e9dc |
| 0x2f87f8 | `exit` | run atexit list (never reached) |

### 2.2 `early_hw_init` (0x2f7e40)
1. `0x280358` – math tables (no HW).
2. write **0x40 → 0x34700000** (same acknowledge as boot).
3. DRAM size from RAM 0x144 → 0x3B4B60.
4. debugger-enable: `0x34700001 & 0x20` or PCMCIA "DBENABLE" → 0x3ADC60.
5. `probe_serial_ports` 0x2761c0: bus-probe 0x34300080 (RS-232, option 0x2B) and 0x343000C0 (GPIB, 0x2A).
6. if RS-232 present and **0x34200000 bit1 == 0** (debug jumper/switch, **guess**) → configure port and enter
   the *Extended Debugger for PowerPC* on RS-232 (`0x1845a8`; see §5.4).

### 2.3 `system_init` (0x19ea24) – ordered list
Hardware touched is from the transitive call graph (depth ≤ 6); `wd` = watchdog writes to 0x34800000
which almost every routine does.

| # | Call | Purpose | Hardware |
|---|---|---|---|
| 1 | `0x27a5e0` | restore 0xF0-byte system parameters from **NVRAM block 1 (0x34605000)** if signature AAAA 5555 55AA … AAAB (0x27a700); init GPIB driver (0x1205d8) and RS-232 driver (0x124200); schedule 1 s NVRAM write-back task (0x27a680) | NVRAM, UART 0x343000[80-87] |
| 2 | `hw_option_probe` 0x276230 | probe GPIB/RS-232 again (0x2761c0); printers/storage (0x276258): internal printer 0x34540000 bit3 (opt 0x2E GP01), Centronics 0x34580000 + 0x34500000 bit4==0 (0x2F CENT), floppy 0x345C0000 bit3==0 (0x2D FD01), PCMCIA-HDD 0x34300200 (writes 0x34300240=0; 0x30 HD01); CPU 0x603E constant (0x28 CPUP) | bus probes |
| 3 | **prop+0xC = `AcqPanel_Identify` 0x1079ec** | **acquisition board identification and HA object tree construction – §3** | whole acq board |
| 4 | prop+0x54(0,100000,1) = 0x10843c → `0xfca2c` | if IDENTIFIED: 100 ms **power-on beep** (CALOSC_BEEP bit2 _BUZZ on/off) | 0x23460000 |
| 5 | prop get(2), get(6) | MODEL_FAMILY → 0x3A9F22, NUM_CHANNELS → 0x3ABFA8 | – |
| 6 | `0x1dedb0` | clock/time module: RTC IRQ handler level 2 (0x1dd3e0 via 0x1dd0c4), 31 ms task | RTC 0x3440C000 |
| 7 | `display_init` 0x1da3ec | → 0x2ed718 → `vga_init` 0x7061c: options VGAC (0x29), TFT type from **0x34200000 bit3 (TFT present) / bits7..4 (0x00 = SHARP TFS1, 0x80 = NEC TFN1)**; C&T 65545 regs at 0x30000000+0x3Cx/0x3Dx, frame buffer 0x30400000; 640x480 or 800x600 | VGA, 0x34200000 |
| 8 | `0x1e0028` | log "Boot on %d-%b-%Y at %H:%M:%S" (RTC time) | RTC |
| 9 | `0x1c6c40`, `0x190d7c(0)`, `0x194b20`, `0x2f81cc`, `0x300044` | menu system, remote I/O configuration (RS-232/GPIB ports), command table | UART/GPIB |
| 10 | `0x44cc0` | if IS_DDA: enable DDA options (0x1A,4,6,8 + 1,2,3 or 0x16,0x1D,0x1E if IS_FUSION) | – |
| 11 | `0x1d1fa8` | software options / option keys / demo-option tamper detection ("TAMPER DETECTION: All demo options expired"); reads serial devices 0x3440D030/0x3440D090 | RTC RAM / option GAL (see §4) |
| 12 | `0x2768a0` | firmware version string "9.3.0 … build" | – |
| 13 | `0x28a5d4`,`0x22d92c`,`0x147148`,`0x1bd63c`,`0x5ddb4`,`0x181e6c` | register panels of several modules | – |
| 14 | `panel_init` 0x27a7f4 | recall last front-panel setup from NVRAM blocks 1/2 (0x34605000/0x34607000) ("SY_PanelInit: Unsupported NVL size") | NVRAM |
| 15 | `0x1a4584`, `0x1a1678` | waveform objects ("Acquisition Board Not Recognized" if no HA), probe arrival handling | – |
| 16 | **prop+0x10 = `AcqPanel_Init` 0x107c80** | if IDENTIFIED: construct calibration/DSP objects (`0xccd0c`: autosetup 0x71a2c, digitizer calibration 0x81a04 "CalDiD/CalDiG/CalDiO", trigger-threshold cal 0x7f8b4, etc.), register service menus (`0xa513c` "961x-3 Board Controls & Diagnostics", `0x108a20` "Hardware Development", CAL BNC setup, timebase/trigger), probe ADC panel 0x11fcbc, autosetup 0xf68d8; set INITIALIZED if 4 channels | indirect |
| 17 | `0x44db4`…`0x1c2d94` | more module init (math, storage, remote) | – |
| 18 | `0x19a3e0`,`0x1d4220`,`0x1a7634`,`0x188764` | UI, option table display, flash-update panel | – |
| 19 | `0x190130` | registers `$$DB_SELF_TEST` panel (§5.2) | – |
| 20 | `0x18f7ec` | debugger profiler panel | – |
| 21 | prop+0x54 again | second beep (only if IDENTIFIED) | 0x23460000 |
| 22 | `fp_init` 0x1ba7b8 | **front-panel 68HC05** restart/version check over serial device 0x3440E000 with 0x34700000 bit7 handshake (§4) | FP |
| 23 | `0x3a0(0)` | unmask all interrupts | PIC |
| 24 | `0x1e0088`,`0x1b5428`,`0x1e93e0` | – | – |
| 25 | **prop+0x14 = `AcqPanel_Start` 0x107d44** | temperature monitor `0xbaaec` → `0xbaf4c`: if the stored overheat counter says the last power-off was caused by overheating, show WARNING screen and wait for CLEAR SWEEPS | NVRAM/I²C ADC |
| 26 | `0x27a890`,`0x22da10` | recall panel, start acquisition | acq |
| 27 | `0x1faf2c` | mass-storage init (floppy 0x34300800.., PCMCIA 0x38000000, 0x34700000/01 status) and execute **AUTOEXEC.DSO** if present | floppy, card |

Then `main_loop` (0x19e9dc): `0x192e64(10)` (status-byte update), `0x1e16c0(0)`, endless
`0x19ecbc` (CADALOOPS scheduler: acquisition/processing/display states) + `0x1a7c9c/0x1a747c` (user events).

### 2.4 Interrupt usage in the main program (`0x1a0` install calls)
| vector level | handler | installed by | device |
|---|---|---|---|
| 0 | 0x122dc0 / 0x1244a8 | 0x122e34 / 0x1244e0 | RS-232 UART 0x34300080 (alternate mode) |
| 1 | 0x0b8448, 0x0b8478 | `0xb84c0` (acquisition sequencer start) | acquisition board (end of acquisition / segment) |
| 2 | 0x1dd3e0 | 0x1dd0c4 | RTC 68HC68T1 periodic tick (reads status via 0x3440C000) |
| 4 | 0x1214b0 / 0x122620 | 0x121170 / 0x1222e4 | GPIB TNT4882 0x343000C0.. |
| 5 | 0x122d94 / 0x12447c / 0x1252e0 | 0x122e34 / 0x1244e0 / 0x1250c8 | RS-232 UART |
Note: the vector numbers used by firmware do not match the manual's level table (manual: L2 RS232,
L3 GPIB, L5 RTC, L6 timebase) – the uPD71059 vector byte is programmed so that `vector & 7` is the
firmware's index; **the board wiring decides the mapping – verify on the schematic**.

**Two RS-232 chips at 0x3430_0080** (`0x124120` picks the driver). Bit 7 of **0x3430_0000** (`0x190e40`) says
which chip is fitted:
- **0:** a 2661 EPCI, registers every 2 bytes, driver `0x1244e0`.
- **1:** a 16450/16550 family UART, registers every byte, driver `0x122e34`.
  - `0x122dec` tells the variants apart: with LCR = 0xBF it writes 0x55 to register 7 and reads it back. A match
    gives type 4, otherwise type 3. Type 3 gets EFR = 0x1A and XON/XOFF = 0x11/0x13; type 4 gets MCR bit 5
    (automatic flow control).
  - Divisors are in `0x12402c` (high byte) and `0x124034` (low byte): 384/96/48/24/12/6/2/1, so the UART runs from
    a 1.8432 MHz clock.

The floppy test program (tools/lc584_test) follows the same rule.

---------------------------------------------------------------------------------------------------

## 3. Acquisition-board identification and HA bring-up (`AcqPanel_Identify` 0x1079ec)

Order of operations (all on the global HA object 0x305B1C):

1. `props_reset` 0x107410 – clear the 22 acquisition properties (0 IDENTIFIED, 1 INITIALIZED (set by 0x107c80 only when 4 channels),
   2 MODEL_FAMILY, 3 MODEL_ID_NAME, 4 FIRMWARE_FAMILY, 5 SERIAL_NUMBER_FORMAT, 6 NUM_CHANNELS,
   7 ACQ_BOARD_IDSTR, 8 USER_ACQ_MEMORY_SIZE, 9 MAX_SEQ_SEGMENTS, 10 MAX_INTERLEAVED_SWEEPS,
   11 MIN_POINTS_PER_SCREEN, 12 POOR_INTLV_TIME_PERFORMANCE, 13 OFFSET_IN_DIVISIONS, 14 IS_DDA,
   15 DISABLE_2MV_DUE_TO_NOISE, 16 IS_FUSION, 17 BANDWIDTH, 18 MAX_CHANNEL_SAMPLE_RATE,
   19 MAX_COMBINED_CHANNELS, 20 IS_WAVERUNNER, 21 IS_JITTER_ANALYZER; names at 0x108782).
2. **`HA_DetectBoard` 0x8b198** – bus-probe the MTC428 base (HA map +0x30 = **0x23490000**).
   * no response → "No 9614-3 acquisition board !" / "Or MTC428 not programmed" → option **0x37 NO_3**
     ("Scope has no acq. card") is set, the rest of the HA init is skipped.
   * `(base+6) & 0xF0 == 0x10` → write 0x0A to base+8, must read back 0x0A (else "MTC428 detected but not writable … instead of 0Ah");
   * else `base+7 == 0x96` → accept; otherwise "Wrong 9614-3 Signature, Read %02Xh at address %08Xh instead of 96h".
3. MODEL_FAMILY = 11 (0x3A9F22 = 0x0B) – the only family this firmware supports ("LC58X").
4. **`HA_ReadBoardOptions` 0x8b30c**:
   * `i2c_init` 0x106704: PCD8584/PCF8584 I²C controller at **0x23410000 + 0x600** (bus 6 of a
     0x100-stride table 0x10687C): S1=0x80, S0'=0x55 (own address, read-back must give 0x55),
     S1=0xA0, S2=0x18 (clock), S1=0xC1. Success → options 0x36 (I2C), 0x2C (CLBZ), 0x05 (CKIO).
   * `HA_IdSwitches_ctor` 0x8c8a0 → 0x8c9bc: **Ser_SDRPS** (0x34405000) read: bit5 → "tester" flag,
     bit6 → 5 vs 10 (stored, meaning TBD); **Ser_SDRPJ** (0x34406000) byte stored (+9).
   * `BoardId_get` 0x8cd68 → `BoardId_ctor` 0x8ce04: read the **2 KB EEPROM** (8 × 256 B pages,
     I²C bus 6, device 0xA0|page·2) via 0x8ea20; first 4 ASCII chars "9614"/"9615"/"9616" → board
     type 1/2/3; header bytes 4..0x13 → WO number/item, test date, version (0x8d670, printed as
     "WO %4d-%04d, Tested: %02d-%02d-%04d %02d:%02d version%4d"); then records with 12-byte tags
     from table 0x8ECC0 (`9614-3 A..E` 192/88 B, `9614-3 STd1..4` 204 B, `9615-3 OvlA..E` 20 B,
     `9615-3 S23D` 16 B, `9616-3 FU_A..E` 204/96 B, `9616-3 F_EX` 36 B) parsed into calibration objects.
     Log line: "Found 9614-3 / 9615-3 / 9616-3 / 4963-32 tester acquisition board with (no) valid board test id."
     If EEPROM unreadable: "Board ID can't be resolved".
   * SDRPJ bit0 → option 0x32 CKTR (rear-panel BNCs); `SDRPJ & 0xFE` ∈ {0,2,4,8,0x20,0x26,0x2A}
     selects model flags in struct 0x30B630 (+0x10..+0x48), anything else → +0x3C ("unknown") – see §4.3.
5. **`HA_CreateHardware` 0x8b998** (only once, only for family 11):
   | Order | Object | Address(es) | Notes |
   |---|---|---|---|
   | a | 0x8cbac | – | helper |
   | b | Ser_SDRAD, Ser_OVHAMOR, Ser_WDOGINT, Ser_OVFEOR, Ser_TRPRG (`SerReg_ctor` 0xfab94) | 0x34400000, 0x34401000, 0x34402000, 0x34400000, 0x34417000 | bit-serial registers |
   | c | `HA_Channels_ctor` 0xa85a0 → `HA_DetectChannels` 0xa8730 | see §3.1 | "Found %d active channels." |
   | d | 0xd6af0 | – | schedules periodic task |
   | e | `CalOscBeep_ctor` 0x8ffb8 "cc beep" | **0x23460000** (map +0x24) | register CALOSC_BEEP: bits7-5 _CALBNC, bit4 _CALOSC, bit2 _BUZZ, bit0 _POWERSD; initialised with bits 7..5,4,2 = 0 |
   | f | `HA_Digitizer_ctor` 0xc84e0 | 0x34416000, 0x34418000 (digitizerInSel), 0x3441BC00, 0x34400000 | DI delay/gain/offset, FE gain provec |
   | g | `HA_Timebase_ctor` 0xc0c90 | MCG426 (map +0x18/+0x1C = 0x23430000/0x23440000), MTB411 | sample-rate base ×1 or ×2 (flag +0x18 of 0x30B630) |
   | h | `CalOut_ctor` 0x8fc58 "CAL out ampl" | 0x3441B000/B400/B800 | if beep/cal object present |
   | i | `HA_Trigger_ctor` 0xc1dd0 | MST429 (0x34401000 MSTVAL, 0x34403000 MSTTR, map +0x14 0x23420000), 0x34414000 "TC ctrl", 0x34415000 "trig TV Ext", 0x3441B000.. | |
   | j | 0xc2e64 | – | |
   | k | `HA_AcqSequencer_ctor` 0xb7790 "mulseg" | – | |
   | l | `Tester4963_ctor` 0x8a144 (only if SDRPS bit5 = tester) | 0x34408000–0x3440A000 | "HAD int/ext offset/gain/delay" – production tester only |
6. `HA_SetMemoryIndex` 0x8b6b8 – memory-size class 0x3A9F21 = position of HA memory size (HA vfunc +0x14,
   from MAM count) in the 23-entry threshold table at 0x105298 (2 K … 100 M points); adjusts model flags;
   sets IS_DDA (prop 0xE) from flag +0x40.
7. NUM_CHANNELS = HA+0xA4 (min 2). MAX_SEQ_SEGMENTS from table 0x1052F4[memory class] (1…8000), overridden
   to 6000 / 400 / 1000 / 250 by model flags. MAX_INTERLEAVED_SWEEPS = 50. FIRMWARE_FAMILY = "LC58X",
   ACQ_BOARD_IDSTR = WO/test string. IDENTIFIED = 1.
8. Further panels: vertical (0x11d5f4), probes (0xe40f8 PROBE_ARRIVAL/PROBE_INTERRUPT), …

**Verified on the user's LC584 (2026-10-29),** by calling these routines from the serial monitor with 9.3.0
loaded into RAM (tools/lc584_test/README.md):
- 9614-3 board, EEPROM "Rev. D ECO 89 WO 28-0065, tested 23-10-2001 14:45, version 114";
- 32 MAM424 detected, with "WARNING! too many acquisition memory chips (MAMs) for this model";
- 4 active channels; "MST429 does support odd or even path recognition";
- memory class 0x11 = 2 M points; MAX_SEQ_SEGMENTS 6000.

The scope's own flash holds firmware 8.9.0, not 9.3.0. Loaded into RAM and started at `_start` with MSR EE on,
9.3.0 runs normally on this LC584AL: calibration, controls, sysinfo "9.3.0". Two patches keep the monitor's
serial port and crash catcher. Running system_init with EE off breaks calibration and later the acquisition
readout: the start-up calibration needs the end-of-acquisition and RTC interrupts. The "too many acquisition
memory chips (MAMs) for this model" warning is cosmetic: SDRPJ & 0xFE = 2 sets model flag +0x28 until
HA_SetMemoryIndex clears it.

### 3.1 Channel / memory population detection (`HA_DetectChannels` 0xa8730)
For each of the 4 channels it creates objects whose constructors bus-probe their chips
(`HwPresence_ctor` 0x90828: probe, else log "No <name> detected on board" + error 0xF):
* **MTC428** controller at 0x23490000 (`0xb4b84`; registers "mtc mode", "mtc hmm addr", "mtc scan cntr",
  "mtc rev no", "mtc fifo stat", "mtc RST cmd", "mtc DRAM add"…), revision read by 0xb5614.
* **BUFFER MEM** (`0x8f6d0`/`0x8f840`): base 0x28000000 + ch·0x800000, 4 MB window each
  ("No BUFFER Memory detected on channel").
* **MNX427** min/max chip per channel (`0xab85c`, address map +0x2C | (0x8000>>ch), 0xF000 = broadcast)
  ("No MNX427 detected on channel").
* **MDA430** per channel (`0xa70d8`, map +0x28 | (0x8000>>ch)) – only if MTC428 revision > 2.1.
* **MAM424** acquisition-memory chips (`HA_DetectMAMs` 0x9eb3c): 4 channels × 4 HMM paths × 4 chips at
  0x23000000 | (0x8000>>ch) | (0x800>>path) | chip<<5. Presence test `0x9e9c8`: bus-probe, write
  0xBEEF/0xDEAD to the first two 16-bit registers, low 12 bits must read back 0xEEF/0xEAD
  (logs "<MAM> detected"). Type from register +8 bit3 (`0x9eaf0`): type 1/2 → address bits 11/14
  (table 0xA1140). All chips must be the same type; number of complete paths per channel = memory
  multiplier; compared with the model requirement `0x9eed8` (4 normally, 2 or 1 for reduced models / tester):
  "No acquisition memory chips (MAMs)", "not enough acquisition memory chips (MAMs) for this model",
  "WARNING! too many acquisition memory chips".
* Result: 4 channels if MNX+buffer on all 4 (and MAMs on all 4 unless tester), 2 channels if
  channel index 2 is complete ("Incomplete or missplaced 2 channels board" otherwise),
  else "No complete channels where detected" / "Board configuration not supported" (error class 0xF).

### 3.2 HA address map (`HA_AddrMap_ctor` 0xbb55c, object at *(0x305B24))
| Field | Value | Used by (getter) | Device (from users) |
|---|---|---|---|
| +0x00 | 0x2800_0000 | 0xbb5dc (+ch·0x800000), 0xbb5f0 | buffer memory (SIMM DRAM) |
| +0x04 | 0x2300_0000 | 0xbb76c/0xbb818/0xbb86c | HMM436 / MAM424 memory chips |
| +0x08 | 0x2340_0000 | ? | |
| +0x0C | 0x2341_0000 | 0xbb89c | I²C controller PCD8584 (+0x600) |
| +0x10/+0x14 | 0x2342_0000 | 0xbb66c | trigger (MST429) |
| +0x18 | 0x2343_0000 | 0xbb674 | timebase (MCG426) |
| +0x1C | 0x2344_0000 | 0xbb67c | timebase (MTB411) |
| +0x20 | 0x2345_0000 | ? | |
| +0x24 | 0x2346_0000 | 0xbb68c | CALOSC_BEEP register |
| +0x28 | 0x234A_0000 | 0xbb694/0xbb6f4 (|0x8000>>ch, 0xF000 all) | MDA430 |
| +0x2C | 0x2348_0000 | 0xbb700/0xbb760 | MNX427 |
| +0x30 | 0x2349_0000 | 0xbb894 | MTC428 (signature at +6/+7) |
| +0x34 | 0x234B_0000 | ? | |
DBAT1 maps 0x2000_0000–0x2FFF_FFFF cache-inhibited/guarded for these accesses.

---------------------------------------------------------------------------------------------------

## 4. CPU-board identification, options, front panel

### 4.1 Bit-serial device interface (CPU-board side)
Generic driver `SerBus_Transfer` 0x192b50(base, mode 0=read/1=write, flags, buf, nbits) (boot copy 0xddb4):
each bit = one access to **base+0x100** (write: byte MSB is shifted out; read: bit = value>>7);
flags 0x01 = write base+0x200 (select/start), 0x04 = write **0x3440F000** (deselect all),
0x10 = mask IRQs (mask 0x34) and lock. Every bit also writes 0x34800000=0 (TL7770 watchdog).

| Base | Device | Firmware use |
|---|---|---|
| 0x3440C000 | RTC 68HC68T1 | read 0x1dd1f0(addr), write 0x1dd280(addr\|0x80); regs 0x20–0x26 BCD time, 0x30 status (bit0 periodic IRQ), 0x31/0x32 ← 0xB0/0x05; 32 B battery RAM (serial number, option-key marker) |
| 0x3440D000 | write: front-panel LED (bit7, 0x2ed47c); read: CLExxx option PAL at D000+{90,30,A0,50,80,C0,20,E0} (0x1d3754) | 12 nibble signatures 9,9,1,4,C,8,9,1,3,2,8,9 each with one data bit → 12-bit hardware option mask (0x1d37f0) |
| 0x3440E000 | front-panel 68HC05 (S9615-52) | handshake with 0x34700000 bit7 (see 4.2) |
| 0x3440F000 | deselect all | |
| 0x34400000–0x3441FFFF | acquisition-board serial registers (Ser_*) | see 06_hardware_interface.md |

### 4.2 Front panel 68HC05 (`fp_init` 0x1ba7b8, `Fp_Poll` 0x1ba160)
Byte handshake: wait 0x34700000.bit7==0 (≤160 polls), write 0x34700000=0x80, shift 8 bits through
0x3440E100, wait bit7 set (≤1000), write 0x34700000=0. Transmit first writes 0x40 and waits 800 µs.
On the 93xx CPU cards that bit is a ≈10 µs `-FPRT` pulse (panel 68HC05 reset), and the LC584 capture shows an
8.5 µs `-FPRT` pulse before a command (docs/chips/93xx/cpu_card_pals.md §4.1). Host commands: init `81 5A 0D` (0x1200c4), restart/version `81 53 06`
(0x1200f0, reply must start with 0x5F). Poll every 30 ms, ≤0x22 bytes:
`5F vv` heartbeat — **vv must be 0x0C** else "FP_Handle: 68HC05 version mismatch"; `5E` alive;
`5D cc` "BAD_CODE"; `55 a b` GPIB address / RS-232 settings stored in the FP; `1s bbbbbb` button
press/release (button 0 unmapped → "LC534 Front Panel, with A0 resistor" key map); `01 0rrrrr dd`
rotary encoder + signed delta. >0xA6 polls (~5 s) without heartbeat → "FP_Handle: watchdog limit
exceeded" → restart (`0x1ba8ac`, "FP_Restart: timeout").

### 4.3 Status / jumper registers on the CPU board
| Register | Bits | Meaning | Evidence |
|---|---|---|---|
| 0x34200000 R | bit1 | 0 → start Extended Debugger on RS-232 | 0x2f7e40 |
| | bit3 | TFT panel present | 0x7061c |
| | bits7..4 | panel type 0x0 SHARP (opt 0x3B TFS1), 0x8 NEC (0x3A TFN1) | 0x7061c |
| 0x34700000 R | bit7 | FP ready (handshake) | 0x12019c |
| | bit6 | cold-boot request → NVRAM cleared by boot (**guess**: RETINE) | boot 0x2dc0 |
| | bits 2,3,4,5 | PCMCIA card status (ready, battery, absent, WP – **guess**) | boot 0xac78, main 0x12ad9c |
| 0x34700000 W | 0x80/0x40/0x00 | FP handshake; 0x40 = `-FPRT` pulse (panel reset), written at every boot | 0x2f7e40 |
| 0x34700001 R | bit5 | debugger-enable jumper | boot 0x5398, 0x2f7e40 |
| | bit6 | PCMCIA SWAP jumper (flash mapping) | 0x276364 |
| 0x34700001 W | 0x44 mask | DRAM MAP1..0 (plus Vpp / card type bits per manual) | boot 0x2c74 |
| 0x34800000 W | any | watchdog retrigger | everywhere |
| 0x34100000 R | vector | uPD71059 interrupt vector (level = bits 2..0) | boot 0x1918 |
| 0x34000000/01 W | | uPD71059 command / mask | boot 0x184c, 0x418 |

### 4.4 Serial number, ScopeID, option keys
* **Serial number**: RTC RAM bytes 0..7 = {0xAAAA, hi16, lo16, 0x5555}, value ≤ 99999 (`0x2767e8`);
  model+serial string "%s%05ld" (e.g. LC584AL12345) = property 5. (Manual: written with LeCalsoft over GPIB.)
* **ScopeID** (`0x1d255c`) = crc32(property 7) & 0xFFFFFF ^ 0x7B3F99, printed "%06X-%02X" with
  checksum ((b2+b1+b0)&0xFF)^0x39. Property 7 is the **acquisition-board EEPROM** WO/test string,
  so the ScopeID (and thus option keys) follows the acquisition board, not the CPU board. Default 0x12345.
* **Option keys**: 8 slots × 17 chars (RAM 0x36AEB1) stored in **flash sector 0x1F** (0x1F0000, 28F008
  commands 0x50/0x20/0xD0/0x70/0x40, Vpp via boot stub; `0x2f7d54` read, `0x2f7db0` write). That sector
  lies beyond the end of our flash dump. RTC RAM bytes 8..10 = 11 01 69 marks "key write in progress".
  Key decoding `0x1d26bc` not analysed; demo keys expire using RTC time ("TAMPER DETECTION").
* **Option table** 0x31E300 (0x44 × 0x1C: class soft/hard/system, name, description, present flag,
  group, bit): `Option_Set` 0x1d33b0, `Option_Get` 0x1d3440. Hardware-presence entries are set by
  bus-probing: 0x28 CPUP, 0x29 VGAC, 0x2A GPIB, 0x2B R232, 0x2D FD01, 0x2E GP01, 0x2F CENT, 0x30 HD01,
  0x36 I2C/0x2C CLBZ/0x05 CKIO (acq PCD8584 answers), 0x32 CKTR (SDRPJ bit0), 0x37 NO_3, 0x3A/0x3B TFT.

### 4.5 Model determination (everything comes from the acquisition board + DRAM size)
| Source | Read by | Meaning |
|---|---|---|
| MTC428 0x23490007 == 0x96 (or 0x23490006 hi nibble 1) | 0x8b198 | acquisition board present & programmed |
| EEPROM bytes 0..3 "9614"/"9615"/"9616" | 0x8e8bc | board type 1/2/3 (9615-3 → model "LC68x") |
| Ser_SDRPS bit5 | 0x8c9bc | 4963-32 production tester attached (creates HAD registers 0x34408000..) |
| Ser_SDRPS bit6 | 0x8c9bc | constant 5 (set) / 10 (clear) → 0x309308, timebase uses 4000−x (**meaning unknown**) |
| Ser_SDRPJ bit0 | 0x8b30c | CKTR option (rear-panel ext. clock / trigger BNCs) |
| Ser_SDRPJ & 0xFE = 0x00 | 0x8b30c | LC584A |
| = 0x02 | | LC584AM / AL / AXL (variant from memory size) |
| = 0x04 | | DDA-120/125 |
| = 0x08 | | DDA-110 |
| = 0x20 | | LC564A |
| = 0x26 / 0x2A | | LC554DL / LC564DL |
| other | | "%02x is an illegal jumper combination for %dM MAMs" |
| MAM type × populated paths (§3.1) | 0x9eb3c, 0x8b6b8 | memory per channel → class 0x3A9F21 (0x0D A, 0x0F AM, 0x11 AL, 0x12 AXL) |
| channel count (§3.1) | 0xa8730 | 2 or 4 channels → name char '4' |
| SHARP TFT (0x34200000) | 0x106900 | name char 'D' |
| DRAM size (RAM 0x144) | 0x106900 | ≥16 MB needed for A/AM, ≥64 MB for AL/AXL/DDA |
`Model_BuildName` 0x106900 starts from "LC580_" and patches characters; FIRMWARE_FAMILY "LC58X" is compared
with the .FLA signature during flash update (`0x27cdd0` "Acq. system identified, comparing signatures …
Firmware families match, allowing update / mismatch, denying"; if the acq system is not identified the
update is allowed). The status page `0x278d70` shows serial, versions, soft/hard options,
"Main Processor RAM size:%4dM bytes" and "Acquisition Memory size: %s data points per channel".


---------------------------------------------------------------------------------------------------

## 5. Self-tests and diagnostics

Key finding: **there is no dedicated power-on ADC/memory pattern test** in this firmware. What the manual
calls "a test of the oscilloscope's ADCs and memories" is the presence/signature/read-back probing done
while the HA object tree is built (§3) plus the automatic calibration that follows (other report).
All results go to named logs (HA object: +0x7C "HA HW Error", +0x80 "HA HW Info", +0x18 "HA HW Access";
+0x84 per-channel failure mask, 0xF = all channels; viewable on the "LOGS LIST" service page 0x1e1ed4).

### 5.1 Power-on checks (in execution order)
| Check | Function | Hardware access | Pass criterion | Failure message / effect |
|---|---|---|---|---|
| RS-232 / GPIB present | 0x2761c0 | bus-probe 0x34300080 / 0x343000C0 | bus ack | option 0x2B/0x2A not set |
| printers, floppy, PCMCIA-HDD | 0x276258 | probes 0x34540000, 0x34580000+0x34500000, 0x345C0000, 0x34300200 | ack + status bit | option not set |
| acq board signature | 0x8b198 | probe 0x23490000; +7 == 0x96, or +6 hi-nibble 1 and +8 write/read 0x0A | ack + value | "No 9614-3 acquisition board ! / Or MTC428 not programmed", "Wrong 9614-3 Signature, Read %02Xh at address %08Xh instead of 96h"; option 0x37 NO_3; later "Acquisition Board Not Recognized" (0x1a4690, system message sev 3) |
| I²C controller | 0x105f44 | PCD8584 at 0x23410600: write S0'=0x55, read back | 0x55 | no I²C → no EEPROM, no probe/temperature via I²C |
| board-ID EEPROM | 0x8ea20/0x8ce04 | 8 × 256 B from 24LC16 (bus 6, 0xA0) | header "961x" + records | "Board ID can't be resolved", "WO_Date and WO_Item can't be resolved", "… with no valid board test id." |
| block presence | 0x90828 (HwPresence) | bus-probe of MTC428, MCG426, MTB411, MNX427, MDA430, BUFFER MEM, cc beep | ack | "No <name> detected on board", mask 0xF |
| buffer memory | 0x8f6d0/0x8f840 | 0x28000000+ch·0x800000: write 0x0000,0x5500,0xAA00,0xFF00, read back | all match | "No BUFFER Memory detected on channel N" |
| MNX427 | 0xabf08 | write FF 55 AA 00 to base+4.., read back | match | "No MNX427 detected on channel N" |
| MAM424 chips | 0x9eb3c / 0x9e9c8 | 64 chips; write 0xBEEF/0xDEAD, low 12 bits read back; type bit | same type, paths ≥ model requirement | "No MAMs detected on HMM path %s", "No acquisition memory chips (MAMs)", "not enough acquisition memory chips (MAMs) for this model", "WARNING! too many acquisition memory chips" |
| MTC428 revision | 0xb5614 | "mtc rev no" register | > 2.1 for MDA430 support | MDA objects silently skipped |
| channel completeness | 0xa8730 | (results above) | 4 or 2 (ch index 2) complete | "Incomplete or missplaced 2 channels board", "No complete channels where detected", "Board configuration not supported" |
| model / memory consistency | 0x106900 | SDRPJ, MAM size, DRAM size | table | "Wrong acq mem config for LC584A_/AM/AL/AXL/LC564A_/DDA-1x0/LC554/LC564", "Wrong OPJs for 9615: DDA-110 not supported", "Wrong acq card for LC554/LC564", "Wrong processor mem config", "Unknown LC584 or LC684 Model!", "%02x is an illegal jumper combination for %dM MAMs" |
| front panel | 0x1ba7b8/0x1ba160 | 68HC05 restart + heartbeat | reply 0x5F 0x0C | "FP_Handle: 68HC05 version mismatch", "watchdog limit exceeded", "FP_Restart: timeout" |
| last shutdown | 0xbaf4c | overheat counter | – | "The last power-off was caused by overheating" screen |

### 5.2 Hidden service pages (table 0x3696E8, registered by 0x107c80 only when an acq board is present)
| Slot | Page | Entry | Exercises |
|---|---|---|---|
| 0 | CAL BNC Setup | 0xfcef8 | CALOSC_BEEP _CALBNC modes (square, 25 ns pulse, trigger out, ground, Vcc, test trigger) |
| 1 | Channels | 0x11a980 | front-end settings |
| 2 | Timebase Trigger | 0x101bc8 | MCG426/MTB411/MST429 settings |
| 4 | Trigger Hysteresis | 0xa5bcc | trigger comparator hysteresis measurement |
| 5 | Board Test Results | 0x8f4c8 | EEPROM board-test record ("WO … Tested: … version", "Show Block") |
| 6 | Probe ADC Data | 0x11fc70 | watchdog/probe ADC (ADC0858) readings |
| 7 | Hardware Development | 0x108978 | engineering controls |
| 8 | Autosetup Log | 0xf59d4 | |
| 9 | **961x-3 Board Controls & Diagnostics** | 0xa474c | 4 pages: control curves / tune workpoints (digitizer delay, gain, offset, FE gain, trigger level), MEASURE HW, LOGS LIST, PROBES CAL; register help (bit tables CALOSC_BEEP 0x903c8, MCG426_ST 0xa1414, MCG426_CS 0xa16b8, MCG426_FD 0xa19c0, MTR CONTROL 0xb630c); **HW Manual** = browse the global named-register list (head 0x30AB80), read now / modify any register; HA Test; trigger path; overheating limit |
Remote equivalents: `$$HA_MANUAL_CONTROL`/`$$HA_MC` (0xa51f4: "name,value" sets a register field and writes it, query dumps all), `$$HA_HISTO`, `$$HA_VAL`, `$$HA_TRIGGER_COMPARATOR_HYSTERSIS`, `$$I2C` (raw I²C), `$$WA_TEMPERATURE`, `$$WA_WATCHDOG_ADC`, `$$BREV`, `$$BOARD_ECO`, `$$BOARD_WORK_ORDER`, `$$SY_MEMORY_INFO`, `$$SY_FLASH`, `$$SY_CRC`, `$$WA_PROM(_COEF)`, `$$CL_PROM_REAL`. **The named-register list + `$$HA_MC` is the most useful tool for bring-up of a replacement CPU: it names and dumps every acquisition register.**

### 5.3 Other tests
| Test | Entry | What it does | Pass/fail |
|---|---|---|---|
| SELF TEST (`$$DB_SELF_TEST`, menu 0x1901a4) | 0x190130 / 0x1903e4 | random front-panel key/knob event generator ("Self test events %7d") – UI soak test, **no hardware** | none |
| HA TEST (setup page 0xc44c8) | 0xc3398/0xc35fc | builds synthetic waveforms from TDC-interpolator / real-time-counter histograms (types L01/L12/L23/Hyst/Ntrn) into M1..M4 | engineering, none |
| FP TEST: START BUTTON / KNOB TEST | 0x1bab74 / 0x1ba96c | tick off 56 keys / 20 knobs as they are operated (68HC05 link) | "test passed" when all seen |
| FLPY TEST (0x1f58d4) | 0x127a98/0x129d00 | linear/random seek, read, write+verify on floppy 0x345C0000 | PASS/FAIL with retry counts |
| HDD test (0x1f5e80, `$$MS_TEST`) | – | PCMCIA ATA disk read/write | pass/fail counters |
| COMM_TEST (`$$COMM_TEST…`) | 0x195154/0x194fb0 | receive N bytes 'A'..'Z' from remote port | "bad byte %d" |
| `*TST?` | 0x27c4b8 | recalls default panel, restarts acquisition FSM; no hardware result (**guess**: always 0) | – |
| Temperature monitor | 0xbac9c | §6 | warn / power down |

### 5.4 Extended Debugger (RS-232; 0x34200000 bit1 = 0 at boot) – `0x1845a8`, parser 0x1846c4
Prompt "*LC". Memory tests: M0..M4/MA (0x187008, 8/11/12/16-bit pattern tests, patterns 0000/FFFF,
counter, decount, FFFE,0001,5AA5,C33C), MT/MX (0x1865e8, byte/word/long counter and pattern tests ≤8 MB),
MT.x (0x185e74, mode 0x50 = acquisition memory window **0x22000000–0x22FFFFFF**, 4 × 4 MB), MM (0x1874c4,
indirect test through an address/data port: control word at base (0x300, 0x308=clear), auto-increment
address register base+0xC, data base+0xE – **guess**: MTC428 buffer-DRAM port), **MN = NVL test** (0x188bb4:
NVRAM 0x34600000 len 0x5000, "Ramp Test", "Random Test", "Alt Bits", "Alt Bytes", "Sliding 1", saves and
restores contents, "0 Errors on NVL test"), EP addr (bus-probe), ER/EW/EB/EC/EM (read/write/block/stats/macro
loops), ES (switch to GPIB), **FLASH A** (0x1887fc: reprogram both 28F008 from a RAM image, Vpp = bit7 of
0x34700001, erase 31 × 64 KB blocks, program/verify), QU exit. Unknown commands fall to the base hex
debugger 0x2d29f0 (download, display/set memory, REBOOT).


---------------------------------------------------------------------------------------------------

## 6. Temperature / power-down supervision (runs from start-up)
`TempMonitor_ctor` 0xbab58 / periodic 0xbac9c: temperature from the I²C "watchdog" ADC channel 2
(`0x10ec60` → thermistor THAM, **guess** from schematic; `0x10ecc8` falls back to bit-serial device
0x34417000 command 0x39 when no I²C option 0x36), logged "measured T for overheating = %d".
Limits (object fields): warn at limit−10 ("Please check cooling system"), shut-down warning at limit−5
("Scope will turn-off soon") with buzzer, and above the limit an NVRAM overheat counter is incremented and
`0x90380` sets CALOSC_BEEP bit0 **_POWERSD** (hardware power shut-down). At the next boot `0xbaf4c`
shows "The last power-off was caused by overheating…" until CLEAR SWEEPS is pressed.

---------------------------------------------------------------------------------------------------

## 7. Open questions
1. **Two acquisition-board windows.** Firmware uses 0x2300_0000–0x234B_FFFF / 0x2800_0000 (parallel
   registers, MAMs, buffer memory; debugger also tests 0x2200_0000) in addition to 0x3440_0000 (bit-serial).
   The schematic study (06) found only the 0x34xx window decoded by GRANDS. Which CPU-board decode/connector
   path produces the 0x2xxx_xxxx cycles (32-bit extension connector? different GAL term)? Must be resolved
   before designing the bridge.
2. IRQ numbering: firmware vector indices (0 RS-232-alt, 1 acquisition, 2 RTC, 4 GPIB, 5 RS-232) vs manual
   levels (L0 acq, L2 RS-232, L3 GPIB, L5 RTC, L6 timebase). Check uPD71059 input wiring; level 6 (_ITMB)
   was not seen installed in the main program by `0x1a0` – maybe handled through another path.
3. Ser_SDRPS bit6 meaning (5 vs 10 → timebase constant 4000−x) and remaining SDRPS straps T1..T9 bits not
   referenced by 0x8c9bc.
4. 0x34700000 bit meanings (cold-boot bit6, PCMCIA bits 2–5) and 0x34700001 write bits other than MAP and
   Vpp (bit7) are inferred, not proven.
5. Option-key algorithm (0x1d26bc) not analysed; option keys live in flash sector 0x1F which is missing from
   our dump (dump ends at 0x1E0004) – back it up from the real instrument before experimenting.
6. Where exactly does the first automatic calibration run at power-up (objects created in 0x107c80 /
   `0xccd0c`)? Covered by the calibration report.
7. TRPRG (0x34417000) is also used as the ProBus probe serial / temperature fallback (cmd 0x39, 0x10f1cc);
   its full role belongs to the probe/trigger reports.
8. The boot's CRC-32 of the image is never checked; boot falls through to 0x40000 even if loading failed.

