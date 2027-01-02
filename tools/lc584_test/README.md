# LC584 test programs loaded from floppy

The LC584 boot monitor tries **floppy → PCMCIA → internal flash** and runs the first `A:\LECROY_P\*.BIN`
it finds (docs/02 §1.2). A test program on a floppy, or on a floppy emulator, therefore replaces the
scope firmware for one boot. **The internal flash is never written:** take the floppy (or USB stick) out and the
scope boots normally again.

- **Build:** `python3 build.py monitor.S`, `python3 build.py pp_probe.S` and `python3 build.py blink.S` (needs
  `clang` with the PowerPC target and `mtools`). `monitor.S` and `pp_probe.S` share `lc584_defs.inc` (constants,
  macros) and `lc584_io.inc` (bus probes, RS-232, hex output, screen console).
- **Outputs:** for each program, `<name>.bin` (the LECROY_P file) and `<name>.img` (a 1.44 MB FAT12 image with
  `LECROY_P\<NAME>.BIN`). Put the `.img` on the floppy emulator's USB stick. Only one program per image, because
  the boot runs the first `*.BIN` it finds.
- **Build stamp:** `build.py` writes `lc584_build.inc` (macro `PRINT_BUILD`, included by `lc584_defs.inc`):
  `build <local date time> src <sha1 of the program and all .inc files, 8 hex>`. The monitor prints it in its
  banner and at the top of `?`; pp_probe in its banner. build.py also prints it with every build. Equal hash =
  equal source; the time tells rebuilds apart.
- **HFE:** `build.py` also writes `<name>.hfe` (HxC HFE v1, IBM PC HD interface, 500 kbit/s, 84 tracks × 2 sides,
  the same header as a 1.44 MB image converted by the HxC software) for a Gotek running the HxC firmware. It uses
  `hxcfe` from `$HXCFE`, the PATH, or `GoTek/HcX/HxCFloppyEmulator/build/`; without it, only the `.img` is made.

## Start with blink.img: does the program run at all?
`blink.S` only flashes the **front-panel LED** (about 0.3 s on, 0.3 s off) forever. It uses no RS-232, no display
and no timebase. The LED is the one the firmware drives through `front_led_set` (0x2ED47C). That routine shifts one
bit into 0x3440_D100 (bit 7), latches it at 0x3440_D200 and deselects at 0x3440_F000. The firmware lights it while
the screen saver has the display off.

| What you see | Meaning |
|---|---|
| LED flashes | The boot monitor loaded and started our program; the LED path works. Go on to `pp_probe.img`. |
| Scope boots normally | The boot did not find the file and fell back to the internal flash. Check the floppy emulator's image selection. |
| Scope sits dark, LED never flashes | The file was loaded but never got far, or loading itself stalled. Watch the emulator's track display. |

`pp_probe` shows the same LED as checkpoints (see below), so a hang there shows which stage stopped.

The file format is checked against the original `LC58X.BIN`:
1. Literal-only LZSS.
2. One record {u32 LE address, u32 LE length, code}, loaded at 0x0004_0000.
3. The boot jumps there through `rfi`, with MSR = 0xB030 and its BATs: DRAM cached; 0x2000_0000 and 0x3000_0000
   uncached and guarded.

The program uses the boot's resident machine-check handler (0x200) with the bus-probe flag at 0x140, the same
way as boot service 0x180. An address that never sends `_DSACK` is therefore counted as a failure; it does not
crash the program.

## monitor: serial monitor, no new floppy image per test
`monitor.img` / `monitor.hfe` boots into a command line on RS-232 (115200 8N1, no handshake; 9600 on a 2661). It shows the same
start-up LED codes as pp_probe (1, 2, 3, 4; 5, 6, 7 on failures). After that, the LED toggles every 0.5 s while
the monitor waits for input. Typed lines are echoed, and everything also appears on the scope screen, which
wraps to the top and clears each new row. Numbers are hex; b/h/w = byte, halfword, word. **Every access goes
through the bus-error probe**, so an address that never answers prints `--` or `bus error at ...` and the
monitor keeps running. **Addresses that no data BAT maps are refused** (`..`, `no data BAT for ...`). The boot's
BATs, read back on the scope, are DBAT 0000_0000 (cached), 2000_0000, 3000_0000 and A000_0000 (uncached, guarded),
256 MB each; IBAT 0000_0000, F000_0000, 3000_0000 and 8000_0000. SDR1 = 0, so there are no page tables, and
HID0 = C000 (both caches on). An access outside the DBATs takes a DSI exception, and the boot handles that by
restarting: the first monitor build rebooted on `rw 50000000`.

| Command | Does |
|---|---|
| `rb\|rh\|rw addr [n]` | read n items (default 1), 16 bytes per line; `--` = bus error; a key stops a long dump |
| `wb\|wh\|ww addr v [v ...]` | write values to consecutive addresses |
| `fb\|fh\|fw addr n v` | fill n items with v |
| `lb\|lh\|lw addr [v]` | read (or write v) back to back until a key arrives, then print ok / bus-error counts and the last value. For scope triggering, e.g. `lb 23490007` while probing PP1/PP2 |
| `g [addr [arg]]` | call addr with r3 = arg (default: the last S-record entry, else 0x0010_0000), print the returned r3 |
| `S0`..`S9` lines | Motorola S-records, not echoed. S1/S2/S3 data is written (checksum first) and the caches synced; S7/S8/S9 prints `loaded N records, B bytes, E errors, entry X` |
| `?` | help |

Backspace/DEL edit, Ctrl-C drops the line. Memory: the monitor's code is at 0x0004_0000 (8 KB), the stack below
0x003E_FF00, the state at 0x003F_0000. Load programs elsewhere, from 0x0010_0000 up. A program for `g` is
called with the EABI: keep r1, return with `blr` (the monitor saves r14..r31 itself). It must write any byte to
0x3480_0000 now and then (watchdog) if it runs for long.

**Host tool** `mon.py` (Python 3 + pyserial, on the computer with the serial cable):

```
python3 mon.py /dev/ttyUSB0 cmd "rb 23490000 10" "rh 28000000 8"
python3 mon.py /dev/ttyUSB0 load prog.bin 100000 --go 20     # raw binary at 0x100000, then g 100000 20
python3 mon.py COM3 load prog.srec --go                      # S-record file as is (objcopy -O srec)
```

`load` sends 32-byte S3 records without waiting. The monitor parses them faster than they arrive, so this
takes about 0.2 s per KB at 115200 baud. Any terminal works for interactive use (`picocom -b 115200 /dev/ttyUSB0`,
PuTTY).

**New monitor builds need no floppy:** the code is position independent, so the running monitor can load the
next build somewhere else and jump to it. `build.py` leaves `monitor.o`; `text_section('monitor.o')` from
`build.py` gives the raw code. Then: `mon.py PORT --timeout 40 load mon_code.bin 100000 --go`. The new copy
re-initialises everything, blinks its start-up LED codes (about 8 s) and prints its banner.

**First hardware session (2026-10-29, over SSH to the PC with the cable):** commands, a 30-value write line
(no lost echo at 115200), S-record load and `g` all work. Readbacks: `rb 23490000 10` = the MTC428 values
as in pp_probe. `rb A0000000 10` = all bus errors (DBAT3 is mapped, but nothing answers there). `rb 2F000000 4` =
`00`s. `rh 28000000 8` = `0000 0000 C700 0000 2100 FD00 B000 8900`: buffer data again only in the upper byte.

**Emulator check:** `python3 emu_mon.py monitor.bin ..` runs a scripted session: every command, a bus-error
window at 0x2F00_0000, refused addresses without a BAT, an S-record load with a bad record, and `g`. With `EMU_PTY=file` the fake UART is a
pseudo-terminal whose name is written to `file`, for testing `mon.py` against it.

## Calling the scope firmware's own routines
The monitor can put the scope firmware into RAM where the boot would put it, and call its routines one at a time,
without starting `main`. Shown on the scope on 2026-10-29.

1. **Room:** at start the monitor copies itself into the top 1 MB of DRAM (64 MB here: 0x03F0_0000) and lowers the
   DRAM size at RAM 0x144 by that 1 MB. The firmware's heap runs from the end of its BSS (0x3B4CF0) up to that size
   (`0x2f7fb8`), so it never reaches the monitor. A chain-loaded monitor goes 1 MB lower each time.
2. **Image:** `python3 mon.py PORT fwload LC58X.BIN` uploads the LZSS file (115200 baud, about 2.5 min for
   1.7 MB, checked with `k`). It then runs the boot's own code:
   - `0xc254` LZSS decoder, with `fw_memsrc.code` as its input routine, to 0x200000;
   - `0xba50` record copy to 0x40000;
   - `0xb8c0` cache sync.

   For the **flash copy** instead, which needs no upload: `g 1340` (DBAT1 → flash), `g b764 3` (open
   `LECROY_P\*.BIN` on the internal flash; `3E8` = found), `g c254 200000 bad8`, `g 1380`, `g ba50 200000 <len>`,
   `g b8c0`.
3. **C runtime without `main`:** `g 2f9940` (`crt_clear_bss_and_ctors`: BSS clear, argv, the 125 static
   constructors; returns argc = 1).
4. **Calls:** `g addr a0..a7` with r2/r13 from `c` (default: 9.3.0's 0x30B350 / 0x349B10). Examples on the scope:
   `g 2f7f94` (get_dram_size) = 03E00000; `g 8b198 305b1c` (AcqBoard_detect on the HA object) = 1, and the
   firmware's write of 0x0A to MTC428+8 shows up in `rb 23490000 10`.

**Acquisition-board identification (`AcqPanel_Identify`), run on the scope 2026-10-29.** After `fwload` and
`g 2f9940`:

```
g 280358                      math tables (the harmless part of early_hw_init)
ww 3b4b60 <RAM 0x144>         DRAM size variable, as early_hw_init sets it
g 107410                      props_reset
wb 3a9f22 b                   MODEL_FAMILY = 11
g 8b30c 305b1c 30b630         AcqBoard_identify: I2C (PCD8584 at 0x23410600), ID switches, board-ID EEPROM
g 8b998 305b1c                AcqBoard_init = HA_CreateHardware: serial registers, channels, MAMs, digitizer,
                              timebase, trigger, sequencer objects
g 8b6b8 305b1c 30b630         HA_SetMemoryIndex
g 8be7c 305b1c                -> 4 channels
g 1079ec 30b868               the whole AcqPanel_Identify (property object 0x30B868): ran without a fault
```

`mon.py PORT log 3e709c 3e8b80` prints the HA error and info logs; `mon.py PORT props` prints the property table.
None of the I2C waits needs interrupts: they are bounded retries on boot service `0x160`. The info log from the
scope:

```
Found 9614-3 acquisition board with valid board test id.
Board ID: Rev. D  ECO   89  WO   28-0065
Tested:   23-10-2001 14:45  version 114
MAM Aaa  detected ... MAM Ddb  detected            (32 MAM424: channels A..D x 4 paths x 2)
WARNING! too many acquisition memory chips (MAMs) for this model
Found 4 active channels.
MST429 does support odd or even path recognition
```

**`AcqPanel_Init` (0x107c80, same object), run on the scope.** It needs one more `system_init` step first:
- The first try faulted with a call to 0 (pc = 0) at the end of `0xccd0c` → `0x81a40` → `0x78838` → `0x77e0c` →
  `0x1dd9a4`. That is the clock hook at 0x31F8C8, which `Rtc_Init` installs in `system_init` step 6.
- `g 1dedb0` (the clock module's init: remote commands, `Rtc_Init(0x1ded68)`, a 31 ms scheduler task) fixes it.
  Rtc_Init also registers its IRQ level 2 handler and turns on the 68HC68T1 periodic interrupt. The MSR stays
  0x3030 (EE off), so that interrupt never reaches the CPU.
- `0xccd0c` sets its run-once flag (0x309F10 + 0x3c) before it builds anything. After that fault it had to be
  cleared (`ww 309f4c 0`) before the retry.
- `g 107c80 30b868` then ran through: calibration/DSP objects, `$$CC_*` / `$$HA_*` / `AUTO_SETUP` commands,
  service pages, temperature monitor, probe ADC. **INITIALIZED = 1.**

The error log stays empty. Properties: IDENTIFIED 1, MODEL_FAMILY 11, NUM_CHANNELS 4, USER_ACQ_MEMORY_SIZE
2 000 000 ("2M", memory class 0x11), MAX_SEQ_SEGMENTS 6000, MAX_INTERLEAVED_SWEEPS 50, IS_DDA 0,
FIRMWARE_FAMILY "LC58X", ACQ_BOARD_IDSTR "WO   28-0065, Tested: 2001-10-23 14:45". The memory warning means the board has more MAMs than the model selected by the
SDRPS/SDRPJ straps.

**The whole start-up and the main loop (2026-10-29).** `mon.py PORT script fw_sysinit.txt` runs main_loop's
start-up step by step: all 63 commands, in system_init's order. Details are in the file's header. Then
`n 1f01000` runs main-loop passes (`fw_mainpass.code`: `cadaloops_step(0x31C51C, 0)` plus the user-event check)
with MSR EE on during each pass, so the firmware's interrupt handlers run. Any key on RS-232 returns to the prompt.

What makes this work:
- **RS-232 stays with the monitor.** The chip probe `0x1240b8` is patched to `li r3,0; blr`. `0x190d7c` then
  installs the dummy serial driver (`0x124444`…), and the monitor's polled UART is never touched.
- **The monitor's crash catcher stays registered.** `0x2f81cc` is skipped (it would register the firmware's own
  exception callback), and `g`/`n` re-register `exc_catch` before every call.
- **No AUTOEXEC.** `mass_storage_init_autoexec` is skipped.
- **Screen:** `v 0` stops the monitor's screen output before `display_init`.

Result on the scope, the first time: no exception in any of the 63 steps (two beeps).
- **Calibration:** the first main-loop passes ran the firmware's auto-calibration, about 4 s per pass:
  - digitizer delay measurements DI #0..15;
  - front-end offset/gain fits.
- **Then the loop runs:** about 27 passes per second, with no new log lines.
- **The calibration logged 2906 errors.** Examples:
  - `Effect 2.7e+06 out of range for curve fe Voff1 h th. C` (and D, growing up to 1e14);
  - `Channel 2: Item 1 (...) cannot adjust Zero Offset`;
  - `Less than 2 levels in fit to extract GO`;
  - for every digitizer, `DI #n Delay Measurement: Number of fit points = 0 < 20`.

  DI #8..15 (channels C/D) read nearly constant levels (256/256, 768/768). DI #0..7 span about −11000..+20000. To
  check against the scope's own firmware.

**Second run (IMG_0949): "Wrong processor mem config: 64M min reqd" and a crash.**
- **The message:** `Model_BuildName` compares the DRAM size variable 0x3B4B60 with 64 MB for 2 M memory. The
  script had set that variable from RAM 0x144, which the monitor lowers, and after several chain-loads 0x144 was
  down to 56 MB. Only status pages read 0x3B4B60; the heap (0x2f7fb8) reads 0x144. So the script now writes the
  true size (`{dram}`) there. The monitor keeps the true size at RAM 0x14C (marker "LCMN" at 0x148) and always
  takes the same top-1 MB slot.
- **The crash, 10 s into the loop:** `0700 pc=0`, a call to address 0. It came through
  Readout_Segments 0xbcdd0 → AcqMem_transfer_segment 0xa9170 → 0xa0264 → `0x9e698`, a register object's vtable
  method at +0x38. The object was `param_1[idx + 1]` of the readout descriptor, with `idx` taken from its +0x30.
  The cause was not pinned down at first, because `exc_catch` did not keep r28, which held the descriptor. It
  now saves r14..r31 at the fault, and `e` prints them.
- **Third run (64 MB check fixed):** the same path crashed again after 15 s (`0400`, pc = garbage). With the
  registers it decodes:
  - the readout descriptor (r28 = 0x43E724) is `[cfg 0x43CF98, path objects 0x43E744 / 0x43E9A4 / 0x43EC04 /
    0x43EE64, count 2]`;
  - cfg: +0 0x4000, +4 2, +8 shift 11 (2048 points per path), +0x14 0xC39, +0x18 0x2835, +0x30 path index 5;
  - `FUN_0009fcd0` sets the index as 0x2835 >> 11 = 5, beyond the 4 path objects (2 in use). `param_1[6]` is the
    heap word two words before the descriptor, so the register object is garbage and its vtable call jumps into
    nowhere.

  The readout asks for an address beyond the window the firmware configured for this memory layout. This fits
  "WARNING! too many acquisition memory chips (MAMs) for this model" at identification: 32 MAM424 on the
  board, but the model setting expects fewer.
- The first run (screen: controls partly working, a noisy trace, then frozen with the standby LED blinking)
  probably ended the same way. The front panel blinks standby once the CPU stops serving it.

**Resolved: interrupts must be on during start-up (2026-10-29).** `fw_boot.txt` lets 9.3.0 boot itself:
- two patches only:
  - RS-232 probe → none;
  - `0x2f81cc` → `blr`, keeping `exc_catch`;
- then `mon.py PORT run "n 40000"`, i.e. `_start` with MSR EE on, as after the boot's `rfi` with 0xB030.

The scope **works normally**: calibration, all knobs and buttons, sysinfo shows 9.3.0. The crashes and
calibration errors above came from `fw_sysinit.txt` running system_init with EE off. The firmware calibrates and
acquires during start-up and needs its end-of-acquisition and RTC interrupts for that. The "too many MAMs"
warning is harmless:
- SDRPJ & 0xFE = 2 sets model flag +0x28, so `Model_RequiredMamPaths` says 1 while MAM_Detect counts the
  board's 4;
- MAM_Detect only logs it and keeps 4 paths;
- memory class 0x11 = AL, 2 M points per channel, correct for this LC584AL.

**Hook into the running firmware (`h`, `q`).** `fw_boot.txt` ends with `h 1a7c9c`. `0x1a7c9c` is the
user-event check that main_loop (and the event handler's modal loops) call on every pass.
- **The patch:** its first four instructions (`stwu`, `mflr`, `stw`, `lis`: nothing PC-relative) move to a
  trampoline in the monitor's state, followed by a jump back to `0x1a7cac`. The entry becomes
  `lis/ori r12, fw_hook; mtctr r12; bctr`.
- **Fast path:** `fw_hook` reads the UART status (r0/r11/r12 only) and continues through the trampoline.
- **A byte on RS-232:** the firmware's r2..r31, CR, MSR and LR go onto its stack and the monitor prompt opens.
  The firmware's interrupts stay on (RTC tick, its scheduler tasks, acquisition interrupts); only its main loop
  waits. `g` keeps that MSR, so firmware routines can be called in their normal environment.
- **`q`** restores everything and continues through the trampoline.

`mon.py` pauses the firmware just by connecting (its Ctrl-C byte), so a typical call is
`mon.py PORT cmd "props" "q"`. `run "n 40000"` starts it; stopping that run pauses the firmware rather than
ending it. Not scheduler-based: `0x19e4b4` tasks run from the RTC interrupt (`0x1ded68` → `0x19e370` at
32 Hz), the wrong place for a prompt. Tested in `emu_mon.py` with a fake main loop (pause, `q`, pause again).

**On the scope (2026-10-29 15:24):**
- 9.3.0 booted with the hook installed. After 60 s, `run --seconds 60` sent a key and the firmware paused
  ("firmware paused in its main loop (interrupts still on)"); no exception.
- While paused: `props` showed INITIALIZED 1 (all properties as after a normal start); `g 1dd590 3f80000` (the
  clock) and `g 8be7c 305b1c` (4 channels) answered. `q` resumed it, and the scope worked normally again: all
  controls OK (confirmed by the user).
- For scratch buffers in `g` calls, use the monitor's own MB (e.g. 0x3F80000): the firmware heap ends below it.
  Anything else above 0x3B4CF0 may belong to the firmware heap. The earlier helpers loaded at 0x1F0xxxx were in
  the heap range too.

Two checks against the running firmware (power cycle before the second run):
- The self-booted 9.3.0 without the hook ran from 14:56 until the power cycle at 15:21 with no exception.
- The banner after the power cycle showed the new build stamp.

Sequence after power-on (Gotek with monitor.hfe):

```
python3 mon.py PORT fwload LC58X_930.BIN          # 9.3.0 into RAM, about 2.5 min
python3 mon.py PORT script fw_boot.txt            # 2 patches, screen off, hook
python3 mon.py PORT run "n 40000" --seconds 5     # _start with interrupts: the firmware boots and runs
python3 mon.py PORT cmd "props" "q"               # pause, look, resume
```

**Before letting 9.3.0 run:** back up the NVRAM and the RTC RAM. They are saved in `eeprom/`, not published
(`mon.py dump 34600000 8000`, and `rtc_read 0x1dd1f0(0, buf, 0x20)`). The 1 s parameter saver, `panel_init` and
the option-key code write there, and the scope's own firmware is 8.9.0.

**The scope's flash holds a different build: 8.9.0** ("Friday, June 01, 2001 8:17 AM [softeng] build 6"; LZSS
file 0x19588C bytes, records 0x2F149C, loaded range to 0x330EB4, r13 = 0x348E58, r2 = 0x2FDB90). All addresses in
docs/ are from **9.3.0** (`extracted/LC58X.BIN.lzss`, "Thursday, March 27, 2003"; records 0x302174; image sum
`k 40000 301b6c` = 6A982D55). Use `fwload` with the 9.3.0 file. The flash is only read, never written.

**Crashes return to the prompt.** The boot sends every exception through 0x14dc → `0x2bb0`. That prints
`vect=.. pc=..` to the Centronics latch, then calls the callback set with boot service `0xc0` (at 0x1C670). Only
if the callback returns does the boot spin into a watchdog reset.
- The monitor registers `exc_catch` at start and again before every `g`, because the firmware registers its own
  callback in `system_init`. `exc_catch` never returns: it prints the report, sets up RS-232 again and continues
  at the prompt on a fresh stack. Firmware and data in RAM stay as they were.
- A load or store outside the BATs is a 603e **TLB miss** (0x1100 load, 0x1200 store, 0x1000 fetch), handled on
  the shadow GPRs. The boot's path then saves the wrong r0 as the vector, so the monitor puts stubs at those
  three vectors. Each stub records the true vector and DMISS/IMISS first.
- Tested on the scope:

  ```
  > g 8b198 50000000                       (AcqBoard_detect with this = 0x5000_0000)
  *** exception 1100 pc=0008B1A8 srr1=400A3030 dar=00000000 dsisr=00000000
      TLB miss (no BAT) at 50000038; r0, r2, r3 below are stale
      r1=03AEFF48 r0..r3=...
      back: FFFFFFFF 03A00E60
  ```

  Also `1200` for a store to 0x6000_0000, `0400` for a jump to 0x5000_0000, `0700` for an illegal instruction. The
  backtrace follows EABI frames from the r1 at the fault (the back chain of `0x2bb0`'s frame). `FFFFFFFF` is a
  return-address slot not yet written by the faulting function.
- A routine that hangs without an exception still needs a reset.
- `w`/`f` writes to DRAM now sync the caches, so code poked in with `ww` runs. Before this fix, the CPU fetched
  stale memory and took a `0700`.

**Cautions:**
- Routines from `system_init` onwards install interrupt handlers, unmask the PIC (`0x3a0`) and take over the RS-232
  port (its own driver, settings from NVRAM), so the monitor would lose its port. Several write NVRAM (panel
  setups, option keys).
- Never call the flash-update code (boot service `0x390` = Vpp on).

`emu_mon.py` with `EMU_BOOT=extracted/boot_ram_at_0x0.bin` loads the boot's RAM image at 0, so the boot's loader
routines run in the emulator too. `fwload` through `EMU_PTY` reproduces the scope result (sum 6A982D55).

## pp_probe: which PP line selects which window

**LED checkpoints.** Each code is a group of flashes, followed by about 1 s dark:

| Flashes | Stage reached | If it stops here, the hang is in |
|---|---|---|
| 1 | program started | `uart_init` (bus probes at 0x3430_0000) |
| 2 (5 = RS-232 chip did not answer) | RS-232 set up | `vga_init` (65545 init, frame-buffer clear) |
| 3 (6 = 65545 did not answer) | 65545 init done | banner output |
| 4 (7 = no RS-232 output: absent or TX timeout) | banner sent | — |
| then LED on for 1 s every cycle (about 4 s) | measuring | LED stays on solid: the timebase does not run (`wait_ticks`) |

The program loops forever. The timing comes from the 8 MHz timebase. Each cycle starts with the RS-232 report of the previous cycle (see below).

| Time | Activity |
|---|---|
| 1.0 s | quiet (watchdog writes to 0x3480_0000 only): **cycle marker** |
| 0.5 s | phase 1: byte reads 0x2349_0007 (MTC428 signature, register window) |
| 0.1 s | quiet |
| 0.5 s | phase 2: halfword reads 0x2800_0000 (buffer memory, channel 1) |
| 0.1 s | quiet |
| 0.5 s | phase 3: 0x2880_0000 (channel 2) |
| 0.1 s | quiet |
| 0.5 s | phase 4: 0x2900_0000 (channel 3) |
| 0.1 s | quiet |
| 0.5 s | phase 5: 0x2980_0000 (channel 4) |
| 0.1 s | quiet, then repeat |

**Measure:**
1. On the original CPU board, connect scope channel 1 to **GRANDS-B (A20) pin 12 = PP1** and channel 2 to
   **pin 13 = PP2**. Use 0.5 s/div, roll mode or a long single shot.
2. Each phase shows as a 0.5 s band of pulses on whichever PP line its window uses. The band's direction gives
   the active level.
3. If PP1/PP2 are per-channel selects, phases 2–5 will differ from each other. If they are window selects,
   phases 2–5 will look identical.
4. A logic analyser on PP1, PP2, BA23, BA24 and `_BAS` (and `_DSACK0/1`) shows the same at cycle level.

**RS-232 output: 115200 baud (9600 on a 2661), 8N1, no handshake.** It goes to the scope's RS-232 port at 0x3430_0080. The main
firmware supports two chips there and picks one by **bit 7 of 0x3430_0000** (0x190E40); the program does the same:
- **0:** an SCN2661C-type EPCI with registers every 2 bytes (driver 0x124200), as on the F9301-4 option board.
- **1:** a 16450/16550-family UART with registers every byte (driver 0x122E34). The divisor table at 0x124034
  assumes the standard 1.8432 MHz clock: divisor 12 gives 9600 baud, divisor 1 115200 (used since the third run;
  the scope's own RS-232 setup offers 115200). The 2661 path stays at 9600: its internal rate table ends at 19200.

The first version assumed the 2661 only. On a 16550 its mode bytes landed in the modem control register, and
0xFE switches the UART into internal loopback, which swallows every character. Use a null-modem cable to the PC.

After the banner, a diagnostic line shows what the program found:
```
uart=1 34300000=80 34200000=08 65545 probe before/after 3C3=1: 0/1
65545 3CC=.. XR00=.. XR01=.. XR02=.. XR06=.. XR0E=..
      XR28=.. XR51=.. XR52=.. XR72=.. XR73=..
RS-232 34300080..87: .. .. .. .. .. .. .. ..  SCR 5A-> ..
GPIB   343000C0..C7: .. .. .. .. .. .. .. ..
MTC428 23490000..0F: .. .. .. .. .. .. .. .. .. .. .. .. .. .. .. ..
```
The dump lines are raw byte reads, each one a bus probe (`--` = bus error). `SCR 5A->` writes 0x5A to the
16550 scratch register and reads it back: a real 16450/16550 returns `5A`, and an empty bus does not. For the
MTC428, the firmware (0x8B198) accepts either 0x96 at +7, or a high nibble of 1 at +6 (a newer part).

**First hardware run (2026-10-29):** `34300000=FF`, `34200000=F7` (bit 3 = 0: no TFT; the display is the internal
CRT on the 65545's VGA output), `XR00=DA`, MTC428 +7 = `00`. All five windows answered with no bus errors, about
240 000 reads per 0.5 s phase.

**Second run (2026-10-29, IMG_0940):**
- **RS-232:** a real 16550A at 0x3430_0080.
  - The scratch test passed (`5A`), IIR = `C1` (FIFOs on), and LCR/MCR = `03 03` as programmed.
  - MSR = `B0`: CTS, DSR and DCD all asserted.
  - LSR = `00` only because the diag text was still being sent.
  - 0x3430_0000 reads `FF`. Its bit 7 picks the 16550 driver, as in the firmware.
- **GPIB:** `CB FF 00 FF 00 FF 00 FF`, so something answers at the even addresses.
- **MTC428:** +6 = `1D`, the newer part (high nibble 1, rev 1.D), which the firmware accepts through its +6/+8
  check. +7 = `00` is therefore normal, not a missing board. The other registers: +2 = `41`, +8 = `01`, +9 = `03`.
- **Buffer reads (halfword):** the low byte was `00` every time (`FE00 7D00 FF00 7F00`). The 8-bit sample data
  seems to sit on the upper byte lane, D15..8.

The next build adds a **16550 loopback line**: `16550 loopback 55->0055 in 0000208D ticks`. It switches on
internal loopback (MCR bit 4), sends 0x55 and times its arrival with the 8 MHz timebase. One 8N1 character at
9600 baud is about 0x208D (8333) ticks. A matching time proves that the baud-rate clock and divisor are right,
which leaves the cable. `100` means nothing came back within 1 s.

**Third run (2026-10-29, IMG_0944):** RS-232 output reaches the PC (9600 8N1) once the cable crosses RX and TX.
The service manual (Chapter 4) names the chip as an ST16C650: 16550-compatible, 32-byte FIFOs, RTS/CTS wired,
DCD biased, DTR not wired; DB-9 male, like a PC. The stock firmware's RS-232 remote control can use RTS/CTS
handshake, and the '650 can do that in hardware. For it, use a null-modem cable that also crosses RTS and CTS.
Our programs need only TX, RX and GND.
- **Loopback:** `55->055 in 000021E8 ticks` (8680 ticks, 1.085 ms, 10.4 bit times). That matches 9600 baud
  plus the 16550's start latency, so the 1.8432 MHz clock and divisor 12 are right.
- **MSR:** `A1` with this cable: DCD and DSR set, CTS now off (bit 0 = CTS changed). The program ignores CTS
  and the 16550 has no automatic flow control, so this does not stop transmission.
- **At 115200 (IMG_0948):** loopback `000002C0` ticks (704; one character = 694), so divisor 1 is right.
- **Unchanged:** the 65545 and MTC428 values and the GPIB dump. The buffer low byte is still `00` (`FE00 7D00
  DF00 7F00`), and there were no bus errors after 0x98 cycles.
- `uart`: 0 = 2661, 1 = 16550.
- `65545 probe before/after 3C3=1`: whether the 65545 answered a read of 0x3CC before and after the
  video-subsystem enable (0x3C3 = 1, the firmware's first 65545 write). 1 = answered. The display init runs only
  if the second probe answers. The first hardware run probed before the enable, got no answer (LED code 6), and
  skipped the display.
- The XR values are read back from the 65545 after the init: chip ID (XR00), configuration, display type (XR51),
  and panel power (XR72).

A banner is printed at start-up, then one report per cycle (about every 4 s) for the cycle just finished. Values
are hex; `ok` = reads answered, `berr` = bus errors, `last` = last data read:

```
LC584 PP probe (tools/lc584_test/pp_probe.S)
phases: 1 = 23490007 (byte), 2..5 = buffer ch1..ch4 (halfword)
cycle 00000001
  1 23490007 ok=000007D0 berr=00000000 last=0096
  2 28000000 ok=000007D0 berr=00000000 last=1231
  ...
```

This is the output of `emu_pp.py`, which runs the program in Unicorn with a fake UART and registers. On the
scope, phase 1 should read `last=0096` (the MTC428 signature). A window that never answers shows `ok=0` and a
large `berr`.

If the option board is absent, the program runs without output, and the counters stay in RAM at
0x003F_0000 + 32·(phase−1).

**Screen output.** The same text appears on the scope's LCD as white 8×16 characters (Terminus font) on an 80×30
console. The banner and diagnostic lines stay on rows 0–7, and the result table is redrawn from row 8 every cycle. The 65545 init is
generated by `build.py` straight from the firmware image (`extracted/main_ram_at_0x40000.bin`):
- **Source:** the register tables that `Vga_InitDetectPanel` (0x7061C) replays on its 640×480 path:
  - XR (0x3D6/7);
  - XR for the SHARP panel, applied only if 0x3420_0000 bit 3 = 1 and bits 7..4 = 0, as in the firmware;
  - misc 0x3C2 = 0xEB, 0x3DA = 0, DAC mask 0x3C6 = 0xFF;
  - SR, CRTC, GR, AR;
  - XR51 = 0xC4, XR52 = 0x41.

  In total, 486 port writes in the firmware's order. The program then sets palette 0 = dark blue and 1 = white, and
  clears the 640×480×8 frame buffer at 0x3040_0000. Blue rather than black means a working
  display is obviously lit even before any text appears.
- **Generated file:** `lc584_gen.inc`. Fonts come from `/usr/share/consolefonts/Lat15-Terminus16.psf.gz`.
- **Emulator render:** `emu_screen.png`, from `python3 emu_pp.py pp_probe.bin .. emu_screen.png`.
- **Not verified on hardware:** the write sequence is exact, but the emulator cannot show whether the panel lights
  up. If the screen stays dark or shows garbage, the backlight or panel power is controlled somewhere the firmware
  touches outside `Vga_InitDetectPanel`, or the panel is the 800×600 type. Tell me which; RS-232 output is
  unaffected.

**What to expect if something goes wrong:**
- No banner: check the cable (null-modem) and 115200 8N1 (9600 for a 2661). The program does not poll DSR. However, a 2661 only
  transmits while its **CTS input is asserted**, so use a full null-modem cable (PC RTS → scope CTS) with the
  terminal's RTS on, or a cable with the handshake lines looped back. If TxRDY does not come within about 1 s,
  the program turns RS-232 output off for the rest of the run, and the screen still gets everything. (The first
  version waited 1 s per character instead, so the screen filled at one character per second.)
- If the scope resets every few seconds, the watchdog needs a different retrigger, so tell me.

**Encoding note:** clang assembles `mftb` as `mfspr rN,268`, which the 603e does not take for the time base. The
source uses the `MFTBL` macro, which emits the classic `mftb` opcode (0x7C0C42E6) that the boot monitor uses.

**Emulator check:** `python3 emu_pp.py pp_probe.bin ..` or `blink.bin` (needs `pip install unicorn`). The emulator
prints the order of events, for example `on off [uart setup] on off on off [vga] …`. With `EMU_NOCTS=1`, TxRDY
never comes, so the run shows the RS-232 timeout path.
