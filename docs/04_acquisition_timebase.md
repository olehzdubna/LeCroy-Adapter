# 04 — Acquisition control, acquisition modes, timebase

Scope: how the LC584 firmware (PPC603e, image at 0x40000) programs the timebase, arms/stops
acquisitions, handles the trigger, the RIS/sequence/roll modes and reads waveform data back.
All addresses are firmware (CPU) addresses; function addresses refer to
`extracted/main_decompiled.c`. "(guess)" marks an inference without direct proof.
Helper scripts: `scratch/acq/` (`fn.sh ADDR [asm]` print function, `ppcdis.py ADDR N`
capstone disassembly — Ghidra misses many tiny methods, `rd.py w|d|f ADDR N` dump constants),
`scratch/acq/regs/` (vtable/bitfield tools), `scratch/acq/tb/` (`fd.py`, `tables.py`),
`scratch/acq/fsm/` (extracted decompile of the FSM / memory system).

Cross references: `06_hardware_interface.md` (bus/connector, bit-serial decode),
`02_init_and_selftest.md` (board detection), service manual Ch.3/Ch.4 (not in this repository).

---------------------------------------------------------------------------------------------

## 1. Key finding: the acquisition board is driven through a PARALLEL window at 0x23xx_xxxx

The overview's 0x3440_0000–0x3441_BFFF area is **only the bit-serial bus** (`Ser_*` objects,
`FUN_00192b50`, see 06). The time base, clock generator, trigger ASIC, acquisition memories and the
buffer memory are accessed through a parallel window whose bases are held in a small
**board address object** built by `FUN_000bb55c` (pointer stored in `DAT_00305b24`, i.e. field +8
of the acquisition-system object at `0x305b1c`). There are no direct xrefs: every chip constructor
gets its base from a getter.

| Field | Base | Getter | Chip (chip select in schematic) |
|---|---|---|---|
| +00 | **0x2800_0000** | bb5f0; bb5dc = base + ch·0x80_0000 | **BUFFER_MEM** – 16-bit SIMM DRAM, one 8 MB window per channel, 4 MB used (bb5f8 → 0x40_0000; top 0x20000 reserved, 8f6d0) |
| +04 | **0x2300_0000** | bb76c / bb818 / bb86c | **HMM436 / MAM424** acquisition memory |
| +08 | 0x2340_0000 | bb608.. (+ch·4) | no users found |
| +0C | 0x2341_0000 | bb89c | PCF8584-style I²C controllers (base+0x100·n, n=0..6; data +0, S1 +2) – probe bus (guess) |
| +10/+14 | **0x2342_0000** | bb664 / bb66c | **MST429A** smart trigger (_SMST) |
| +18 | **0x2343_0000** | bb674 | **MTB411(A)** time base / TDC (_SMTB) |
| +1C | **0x2344_0000** | bb67c | **MCG426** clock generator (_SMCG) |
| +20 | 0x2345_0000 | bb684 | no users found |
| +24 | 0x2346_0000 | bb68c | `cc_beep` (CALBNC/CALOSC/BUZZ/POWERSD) register |
| +28 | **0x234A_0000** | bb694 (`|0x8000>>ch`), bb6f4 (`|0xF000`) | **MDA430** per-channel (display/persistence accelerator) |
| +2C | **0x2348_0000** | bb700 (`|0x8000>>ch`), bb760 (`|0xF000`) | **MNX427** per-channel min/max |
| +30 | **0x2349_0000** | bb894 | **MTC428** transfer controller CPLDs (board signature 0x96 at +7) |
| +34 | 0x234B_0000 | bb600 | no users found |

* The boot monitor maps this with DBAT1: 0x2000_0000–0x2FFF_FFFF identity, WIMG = cache-inhibited +
  guarded (boot `0x1548..0x155c`, BATL low bits 0x2A). DBAT2 does the same for 0x3000_0000
  (bit-serial window and system I/O).
* Per-channel chips use a **one-hot channel select in address bits 15..12**: ch A = 0x8000,
  B = 0x4000, C = 0x2000, D = 0x1000. 0xF000 = broadcast write to all four.
* Board detection (`FUN_0008b198`): probe 0x2349_0007 with the monitor bus-error probe
  (`func_0x180`). If MTC428 revision (+6) has high nibble 1, write 10 to +8. Otherwise +7 must
  read **0x96** ("Wrong 9614-3 Signature … instead of 96h", "MTC428 not programmed").
* The open question for the hardware side: how 0x23xx/0x28xx is decoded on the CPU board (GRANDS)
  versus the 0x34xx window described in 06. The firmware uses both.

### 1.1 Register access model (all chips)

All acquisition registers are **8-bit** (a few 16-bit). Multi-byte registers are
**big-endian, MSB first, at consecutive byte addresses**. Register objects keep a shadow, and most
write classes only write when the value changed. **A replacement driver must force one initial write
of every register.**

| Class (ctor) | Access | Write/read code |
|---|---|---|
| f87b8 / 9c334 | write-only byte; shadow at +8, addr at +0xC | `f8870` = `stb` + shadow; `f88e8` = flush shadow; `9c3d8` = append to a register script |
| f892c / f8a30 / f8b34 | direct 8 / 16 / 32-bit R/W | `lbz/stb`, `lhz/sth`, `lwz/stw` |
| f9db4, f9fac | 8-bit commit-on-change | vt+0x38 `f97b0` → `f97e8` (write if changed or force flag) → `f9e90`/`fa06c` `stb` |
| f9ea4(addr,n≤4) | n-byte commit | `f9f78`: bytes of the left-justified shadow to addr, addr+1, … |
| fa07c / fa184 | 16-bit commit (`sth` at consecutive halfwords) | `fa150` / `fa244` |
| fa43c/9c77c, fa520/9c880, fa604/9c984 | read 8 / 16 / 32-bit | `lbz` / `lhz` / `lwz` |
| f8c38(reg,shift,width,name) | named bitfield inside a register | `f8ddc` set, `f8d80` get (bits counted from LSB of the byte) |
| 9d448 / 9d638 / ace28 | "dual path": immediate write or append to a deferred list | list at acqsys+0x8C (`9d314` capacity 1000, flush `9d404`) |
| 9d190 list | register script, 0x1E entries; used inside the ISR | `9d2c8` run writes; `9d0b8` run reads (size in addr bits 31:30) |
| fab94 / fa8c8 (`Ser_*`) | bit-serial read via `192b50(addr,0,0x39,buf,8)` | see 06 |

---------------------------------------------------------------------------------------------

## 2. Chip register maps (as used for acquisition)

### 2.1 MCG426 clock generator — 0x2344_0000 (ctor `a1f5c`)

| Addr | Write | Read |
|---|---|---|
| 0x23440000 | **SS** (byte, shadow): 1 = start (a2848), 0 = stop (a2944); a28f4 queues the 1 | **ST** |
| 0x23440001 | **CS** (commit) | CS readback |
| 0x23440002 | **FD** (commit) | FD readback |
| 0x23440003 | **MC** (byte): 0 written at start/clear (a29cc, a29f4 queued); master clear (guess) | **RT** (a2990, &0xFF; coarse trigger phase) |

ST bits (dump `a1414`): 7:5 signature (0 = correct), 4 **S2EDGE** (sample on both edges),
3 **_ACQ** (acquisition in progress), 2 **RAMPSP** (TDC busy), 1 **_TRIGD** (triggered),
0 **_BUSY** (MCG started).

CS bits (dump `a16b8`, bitfields in `a1f5c`): 6 **ENPDCK** (peak-detect clock; never set by
acquisition code), 5:4 **ENPP** (0 no interleave, 1 = 2-channel, 2 = 4-channel interleave),
3 **ENMTB** (MTB divider in the path; set with FD index 13), 2 **ENPHDET** (phase detector out;
set 1 in ctor), 1 **SEXTCK** (external clock), 0 **SEXTREF** (external 10 MHz reference).
`a2a44`: clock mode 2 → SEXTCK = 1; mode 1 → SEXTREF = 1; 0 → both 0.

FD (dump `a19c0`): fields DFD7, DFD6, DFD5, DFD43, DFD21, DFD0. Output = 2 GHz / N;
TBCK = TSCK = output / 32, further divided by 1/2/4 according to ENPP. DFD43 = 3 means "FD_MTB".
On the instrument a digitizer samples every 250 ps · N · C, with C = 1, 2, 4 for ENPP 0, 1, 2. The C digitizers
of an input sample in turn, one clock (250 ps · N) apart (measured, docs/12 §11.10).

**FD code table** (divisors at `0xa31f8`, codes at `0xa3206`, 14 entries):

| idx | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| N | 1 | 2 | 4 | 5 | 8 | 10 | 16 | 20 | 40 | 50 | 80 | 100 | 160 | FD_MTB |
| FD | 01 | 28 | 6A | 6D | 6C | EF | EE | 30 | 72 | 75 | 74 | F7 | F6 | 7D |

Index 13 (0x7D): the MCG divides by 100, ENMTB = 1 and the MTB411 FD register adds a further ÷M
(total N = 100·M). `a2b5c` writes 0xEE first when FD changes, then the new code, then ENMTB.

MCG object constants: +0x58 = 5e-10 (2 GHz → T0 = 500 ps; 250 ps if S2EDGE, `9acc4`),
+0x60 = +0x68 = 2e-9, +0x70 = 4e-9, +0x78 = 5e-12, +0x80 = 100 (FD_MTB pre-divide),
+0x84 = 0x40 (block size, see 3.4).

Table `0xa3214` (8 ints per ENPP mode, timebase object +0x44, `c10f8`):
`16 15 14 13 16 16 16 16 / 1e 1c 1a 18 1e 1e 1e 1e / 2e 2c 2a 28 2e 2e 2e 2e` (hex). Probably
the per-digitizer pipeline latency in samples (guess). A flag at +0x48 (8 GS/s) doubles it.

### 2.2 MTB411(A) time base / TDC — 0x2343_0000 (ctor `b27a4`)

Offsets come from table `0xb4284`. Names are set by static init `b4088` (strings at 0x3098cc..).

| Addr | Write (bytes) | Read | Use |
|---|---|---|---|
| +0x00 | **CD** (1, commit) | CD direct | ctor writes 0x80 and reads it back: bit7 sticks → MTB411**A** (T3/T4 exist). Init value: bit7 = bit3 = A-flag, other bits 0 |
| +0x01 | **SS** (1): bit0 = start (b3ca4 direct, b3c38 queued; b3d04 clears) | **ST** | ST bit2: c18a4 waits; bit3 = 1 "not yet triggered"; bit4 = 1 triggered/done (c174c) |
| +0x02 | **PE** (2) = pre − 1 (1..65536) | PE (16) | pre-trigger block count (b39b0) |
| +0x04 | **MD** (2) | – | (meaning unknown) |
| +0x06 | **MA** (2) | – | (meaning unknown) |
| +0x08 | **EDEACL** (1) | – | |
| +0x0A | – | "no manual" (16) | |
| +0x0C | **ITTEP** (1) | **IT** (16) | interpolator (TDC fine time) |
| +0x0E | **CLR** (1, write 0) | – | clear before arm (b3bc0 / b3be8) |
| +0x10 | **PO** (4) = post − 2 | PO (32) | post-trigger block count (b39b0) |
| +0x14 | **RMIclr** (1) | **RT** (32) | real-time (coarse) counter |
| +0x18 / +0x19 | **CTS** / **LTS** (write 0) | – | latch timestamp (b3918 / b3940) |
| +0x1A / +0x1C | – | **TShi** (16) / **TSlo** (32) | trigger timestamp (sequence time stamps) |
| +0x20 / +0x24 / +0x30 / +0x34 | **T1 / T2 / T3 / T4** (4, dual path) | 32-bit | loaded by MST429 code (ae404); smart-trigger time limits (guess) |
| +0x28 | **FD** (4) = M − 1 (b3e60) | FD (b3ec0 returns +1) | low-rate divider with MCG FD_MTB |
| +0x2C | **DV** (1) from table `0xb42d8` = 3e 3a 38 2e 2a 28 1e 1a 18 0e 0a 08 | – | calibrator-output divider (used by 8fd74; guess) |

### 2.3 MST429A smart trigger — 0x2342_0000 (ctor `ad8e0`, qualifier `ad040`)

Qualifier objects qual1..3 and "trig", each with sub-registers `_1 pat_h, _2 pat_l, _3 lat,
_4 time, _5 cond`, plus valcasc, trigcasc, sync and MCLR. The layout depends on the board-revision
character at acqsys+0x30 (`8c1dc`):
* rev 'B': qualifier bases +0, +2, +1, +3; sub-offsets {0, 0x10, 0x08, 0x18, 0x04}; valcasc +0x1C,
  sync +0x1D, trigcasc +0x1E, MCLR +0x1F (always force-written);
* others: qualifier bases +0, +8, +0x10, +0x18, sub-registers +0..+4; valcasc +7, trigcasc +0xF,
  sync +0x17, MCLR +0x1F.

`b0a14` (called from the multi-segment ISR path `b8df8`) uses hard-coded addresses:
0x23420018..1C ← 00 01 2F 20 1E; 0x23420010..14 ← 00 00 29 20 A7; +07 ← 41; +0F ← 20;
+17 ← C0; +1F ← FF. Status comes back on the serial side: MSTTR 0x3440_3000 (direct `lbz`, bit7)
and MSTVAL 0x3440_1000 (bit-serial). Trigger programming details belong to the trigger report.

### 2.4 MTC428 transfer controller — 0x2349_0000 (ctor `b4b84`)

| Off | Name | Notes |
|---|---|---|
| +0 | mode | bits 5:4 transfer command (b5428): 0 idle, 1 read the HMM without storing (a9170), 2 buffer memory → MNX427 (a954c, a97fc), 3 HMM → buffer memory (a9170, a9284) (measured 2026-12-28); bits 1:0 combine (b55c0); read bit3 = ready (b5394, retried after 100 ms) |
| +1 | hmm addr | high nibble = channel mask (table: 80 40 20 10 f0 a0 50 c0 30 90 60 e0 d0 b0 70), low bits = MAM 0..3 (b45d4) |
| +2 | fifo stat | |
| +3 | RST cmd | bits 3..0 pulsed 1 then 0 (b51cc) |
| +4 | scan cntr | 16-bit write, low 14 bits = word count; starts the transfer (b5530). Read bit15 = busy (wait loop b52d8). Chunks ≤ 0x3FFF |
| +6 | rev no | nibbles; MDA430 is only created if rev > 2.1 |
| +7 | signature | 0x96 |
| +8 | DRAM add inc | 6 bits, 1 at init (10 on rev-1x boards) |
| +9 | MAM status | |
| +C | BUFF add | 4-byte write / 32-bit read (no setter found) |

### 2.5 HMM436 / MAM424 acquisition memory — 0x2300_0000

Address: `A = 0x23000000 | (0x8000>>ch) | (0x800>>mam) | (sub<<5)`, mam 0..3, sub 0..3 (bb76c).
Broadcast forms: bb818 = `0x23000000 | {0x1F300,0x1F200,0x1F100}[k] | sub<<5` ("mam wa a..d", 9ff48).
bb86c = A | 0x30000.

| Off | Write (9de88) | Read (9f1b4) |
|---|---|---|
| +0 | SA (2) start address | SA (16) |
| +2 | MD (2) | MD |
| +4 | CS (1) command: 0x01, 0x06, 0x10, 0x3D (sequence 0x3D → 0x06 → 0x10 at arm) | EA (16) end/stop address |
| +6 | – | ED (16) |
| +8 | SR (1): bit0 = first MAM of chain, bits 4/2/3 set/clear | ST (byte; bit6 = this MAM holds the stop point) |
| +9 | OA (1): 0 or &=0x0F | OA/IA |
| +C | – | SG (16) segment |
| +F | TC (1, commit, 8) | TC |

MAM detection: `9eb3c` (counts MAMs per HMM path: 1, 2 or 4 MAM424 per channel), `9e7e8`
(MAM size 256 K or 32 K samples).

### 2.6 MNX427 min/max — 0x2348_0000 | chsel (ctor `aa648` / `ab85c`)

Mode +0, Compute +2, Format +4, MnMx +6 (1 byte each), Min +8 / Max +A (16), First +C / Last +E
(16), Trans +0x14, MemAdr +0x16, MemReg +0x18 (2×16), MemMem +0x1C (2×16). Presence test `abf08`
(byte pattern at +4). Three functions (details: chips/lc584/mnx427.md §4):

* normal readout and min/max, also per screen column (`Readout_Segments`, `a954c`): **Mode = 0x08, Compute = 0x61**;
* histogram of the ADC codes (`aaf84`, `ac158`): **Mode = 0x0C, Compute = 0x73**. Earlier versions called this
  the peak-detect readout, which was wrong;
* level crossings, "transitions" (`ab19c`, `ac260`): **Mode = 0x06**.

The software starts its own min/max from 0x7E00 / 0x8100.

### 2.7 MDA430 — 0x234A_0000 | chsel (ctor `a70d8`, base `a6c98`)

16-bit registers: Ctrl +0 (bits 5:4 = channel index), Status +2, Mode +4, Cmd +6,
**AcqPoints** +8 (2×16 write / 32 read), MapColSize +0xE, PmapMaxPop +0x10, PmapDataMSB +0x14,
PmapCol +0x18, PmapRow +0x1A, ReadOutWindow +0x1C, MinMaxColumn/MinMax +0x1E, Identity +0x20.
Persistence-map/display helper; not needed to capture waveforms (guess).

---------------------------------------------------------------------------------------------

## 3. Timebase

### 3.1 TIME/DIV, record length, sample rate

* **TIME/DIV** is an index byte (`0x30b6b0`, parameter object `10386c`) into the double table at
  **`0x1055e8`**: 1 ps, 2, 5, … 10 ks (1-2-5, 49 entries, idx 0..48). Index 0x64 = external clock.
  Enable mask at `0x30b207` allows idx 7..45 = **200 ps/div … 1000 s/div** (below 1 ns/div only in RIS).
* **Requested points** (MSIZ) come from the int table at **`0x10523c`**: 5, 10, 25, 50, 100, 250, 500,
  1 k … 100 M (1-2.5-5). The next table (2048…1048576) holds power-of-two sizes (use unconfirmed).
* `d0990` (WAHoriz_ComputeSamplePeriod): period = Quantise(10·tdiv / N).
  `d0b70`: if the record does not fit memory, N ← 0.8·N, retried up to 100 times
  ("Unable to adjust Time and Points check memory").
* **Quantise** (`c112c`): r = p/T0, K = 1 ns/T0. If r ≤ K, round r up in {1,2,4}·T0. Otherwise
  round r/K up in {1,2,4,5}·10ⁿ and multiply by K·T0. **Allowed sample periods: 500 ps, 1 ns,
  2 ns, 4 ns, 5 ns, 10 ns, 20 ns, 40 ns, 50 ns, …** (÷C when interleaved).
* **Interleave / combine**: C = 1/2/4 for combine mode 0/1/2 (`914b4`) → MCG ENPP. The fastest period
  per mode (`aa0a8`) is the first T0·N·C ≥ Tmin, divided by C. Tmin = 0.5 ns (1 ns on the reduced
  model, option `0x30b630`+0x18). With S2EDGE (T0 = 250 ps) this gives:

  | Active channels | combine | ENPP | Max rate | digitizerInSel (serial 0x34418000) |
  |---|---|---|---|---|
  | 4 | 0 | 0 | 2 GS/s | 0x66 |
  | 2 (ch2/ch3) | 1 | 1 | 4 GS/s | 0xA5 |
  | 1 | 2 | 2 (1 at 8 GS/s, see below) | 8 GS/s (125 ps) | 0xA5 |

  This matches manual Ch.3 (2/4/8 GS/s). `c13cc` special case: at p = T0/2 in mode 2 the hardware
  ratio is forced to 1 and **ENPP is set to 1** (literal code). The +0x48 latency flag is set. It
  reports "Sample period too fast for the ADCs" if p·4·4 < 2 ns. Measured on the instrument (docs/12
  §11.10, §11.12): ENPP 1 gives the four digitizers two sampling phases, one clock apart (records 1 and 3
  together, 2 and 4 together); ENPP 2 gives four. At 8 GS/s the two phases are 250 ps apart, and the DI delay
  DACs give the 125 ps: with digitizers 3 and 4 set 125 ps late the input is sampled every 125 ps. Which
  digitizers the firmware delays was not read.
  digitizerInSel (`c0624`, serial device _TRAD 0x3441_8000, `192b50` flags 0x3A): OR of
  per-channel rows at `0xc0a08`. Config 10 → 0x66, configs 0–3 → 0xA5 (0xAA / 0x55 also occur).
  The alternative board class `c017c` uses 0xAA / 0x55 / 0x5A / 0x66 selected by channel mask.
* **Divider selection** (`a2d08`): N = round(period / T0). If N is in the FD table use the code;
  else if N is a multiple of 100 use code 0x7D + MTB FD = N/100 − 1; else "Invalid frequency
  division factor". Slowest rate example: 1000 s/div with 10 k points → 1 s period
  → N = 2·10⁹ → MTB FD = 2·10⁷ − 1.
* **Memory depth** (`a8e00`, `9eb3c`): max points = 16·C·G·blocks / segments. G = 4 normally (1 or 2 in
  reduced modes, char at +0x6C, `8c840`). blocks = MAMs (1/2/4) × MAM size / 16, with MAM size
  256 K (32 K if `0x3090bc` = 0). Divided by 8 if model byte `0x3a9f21` = 0x0D, by 2 if 0x0F.
  This reproduces the manual's record lengths (e.g. LC684DXL 4 M / 8 M / 16 M for 4/2/1 ch).
  "Acquisition Memory size: %s data points per channel" is in the version screen (`278d70`).
* **External clock**: ratio fixed 2 (FD = 0x28), SEXTCK = 1. **External reference**: SEXTREF = 1.

### 3.2 Pre/post-trigger (horizontal position)

* Delay is stored in units of 0.02 div, limits −500000 … +500 (−10000 div post-trigger … +10 div
  pre-trigger). Pre-trigger time = min(delay, 10 div)·tdiv.
* Block = **64·C samples** (MCG +0x84 = 0x40, `c1064`).
  Delay in samples D = (trigger offset + pre-trigger time) / period.
* `b7cac`: pre = max(1, ceil(D / block)); post = max(2, ceil((N − D) / block) + 1).
* `b39b0` writes **MTB PE (0x23430002, 16-bit) = pre − 1** (clamped 1..65536) and **MTB PO
  (0x23430010, 32-bit) = post − 2**. The fine trigger position inside a block comes from the TDC
  readout (§5.3).

### 3.3 Timebase programming order — `c1270` (Timebase vtbl+0x34)

1. `a2a44` MCG CS: SEXTCK / SEXTREF (clock source), commit CS.
2. `c13cc` / `a2d08`: ratio, interleave and divider checks.
3. `a2b08` MCG CS.ENPP (stored also in `DAT_00309304`), commit.
4. `a2b5c` MCG FD (0xEE then code), CS.ENMTB = (idx == 13), commit.
5. If idx 13: `b3e60` MTB FD = M − 1.
6. `b39b0` MTB PE, PO.

Caller chain: WA horizontal parameters → `d15cc` (WA_ApplyHorizontal) → `b8108`
(MulSeg_SetupAcquisition; `b7e14` for external clock) → `b7cac` → Timebase vtbl+0x34 `c1270`.

### 3.4 Roll mode and RIS bin size

* Roll (`d079c`) is chosen when there is no external clock, combine mode 0, single segment,
  period·points ≥ 5 s and period ≥ ~10 µs. That is ≥ 0.5 s/div, as in the manual.
* RIS (`d0b70`): bin step = smallest {1,2,4,5}·10ⁿ ps that gives ≤ 50 bins and ≥ 10 ps (5 ps if
  Ser_SDRPS bit6 is set, `8c9bc`). 10 ps ↔ the manual's "RIS 25 GS/s" is approximate. Status
  text: "RIS of %2d Bins" (`be378`).

---------------------------------------------------------------------------------------------

## 4. Acquisition state machine and modes

### 4.1 FSM — `ccea0` (state at object +0x38, names from `cd488`)

States: **0 STOPPED, 1 AUTO, 2 NORMAL, 3 SINGLE** (trigger mode = FSM state).

```
           user TRMD / Run              (re)arm
 STOPPED ───────────────► cd734 "fsm start" ──► MulSeg start (b84c0) ──► wait
    ▲                         configure: d15cc → b8108/b7e14 → c1270       │
    │                         d1848 → b84c0 (install L6 ISR, arm)          │
    │                                                                      ▼
    │       ISR (L6 _ITMB) b8448/b8478 → b8bf0: per-trigger handling, segment step, done flag
    │                                                                      │
    │   done poll b7980 (mulseg[4]) ◄──────────────────────────────────────┘
    │          │
    │          ▼
    │   readout cd5bc → d1f08 → b9190 → bcdd0 / bd1e4 (RIS)
    │   post "ACQ_WAVEFORMS_UPDATED"
    │          │
    └─ SINGLE: go STOPPED ──┘  AUTO/NORMAL: re-arm (c16e4)
```

* **AUTO** timeout (`ce140`) = max(30 ms, 1.3 × record time + |negative delay|, nseg × 16 ms).
  When it expires and MTB ST bit3 still says "not triggered", the acquisition is force-stopped and
  read out untriggered (`c1728`).
* "SLOW TRIGGER" message after 0.2 s without trigger (`ce2a8`/`ce44c`). SINGLE falls back to STOP
  after completion.
* Messages: "fsm=%s", "fsm start", "fsm read lds=%d".

### 4.2 Arm / stop / clear register sequences (Timebase vtable `c1c10`)

| Operation | Function | Register writes (in order) |
|---|---|---|
| StartAcquisition | `c15f0` | settle delay `cad78` (monitor 0x160 µs wait) → **MTB CLR(0x2343000E) ← 0** → **MCG MC(0x23440003) ← 0** → **MTB SS(0x23430001) bit0 ← 1** → **MCG SS(0x23440000) ← 1**; errors "MTB411/MCG426 StartAcquisition error" |
| Re-arm | `c16e4` | MTB SS bit0 ← 1; MCG SS ← 1 |
| Clear | `c1908` | MTB CLR ← 0; MCG MC ← 0 |
| Queued start | `c19b4` | same as start, appended to the register script (used by the ISR) |
| Stop | `c17a0` | default: MCG SS ← 0 only; order and extra steps selected by flags 0x309a80..0x309a90 |
| Force-stop / auto | `c1728`, `c174c` | checks MTB ST bit3/bit4; bit4 → `192e64(0x44)` (ack/IRQ, guess) |
| Wait | `c18a4` | spin while MTB ST bit2 = 0 |

Per-segment MAM arm (multi-segment start `b84c0`): MAM CS command sequence 0x3D → 0x06 → 0x10,
SR bit0 marks the first MAM of the chain, SA = segment start address (`bec98`).
HA_MULTI_SEGMENT::StopAcquisition (`b88e8`) accesses the broadcast "mam wa a..d SA/MD" registers by
name ("Access to register %s failed").

### 4.3 Interrupts

* Monitor service `0x1a0(slot, handler)` installs a handler; slot = 7 − uPD71059 level.
  `0x3a0(mask)` masks interrupts (writes 0x34000001).
* `b84c0` installs the **level-6 timebase interrupt (_ITMB)** handler **`b8448`**, or the assembly
  fast handler **`b8478`** in fast-sequence mode (register scripts `9d190` executed inside the ISR).
* **No handler was found for L0 (acquisition board).** End-of-acquisition is signalled by the
  _ITMB interrupt plus a software done flag polled by the FSM (`b7980`).

### 4.4 ISR dispatch — `b8bf0` (mode byte at mulseg+0x1C)

* **Mode 0 normal / 3**: `b8d4c` reads the trigger record (MAM stop address via `a0688` = MAM EA/ST,
  TDC values via `c1a14`), clears, steps to the next segment, then re-arms (sequence) or sets done.
* **Mode 1 RIS**: `be0c8`. Trigger time in ps → bin = t mod (nbins·width), width = Ts / nbins.
  A new sweep replaces a bin only if its trigger is closer to the bin centre. Gives up after 2000
  extra sweeps ("RIS acquisition could not complete", "Incomplete RIS acquisition (%d of %d)",
  `bd1e4`). Debug "D %4d E %4d F %4d p %2d %6d IT %3d RT %3d" (`bf0b0`).
* **Mode 2 roll**: `be784` copies MAM data by CPU into per-channel rings of 25,600 samples (51,200 bytes: the
  samples are words); the mechanism is in docs/chips/lc584/mam424_hmm436.md §3.2.

### 4.5 Sequence (segmented) mode

* Segments are laid out in MAM memory (`bec98` computes start addresses). The trigger time stamp
  of each segment comes from MTB **TShi/TSlo** (LTS latch, `b3940`) and is converted to ps
  (`bf248`) for the TRIGTIME array ("Segment Time since Segment 1").
* Fast sequence (manual: ~30 µs dead time) uses the assembly ISR `b8478` with precomputed
  register scripts (`b8e9c`, `b8fcc`). The MST429 is re-cycled per segment by `b0a14`.

### 4.6 Peak detect, averaging, extrema

* MCG ENPDCK is never set by acquisition code. Min/max per screen column uses the MNX427 with
  Mode 0x08, Compute 0x61; the CPU reads Min and Max after each column. It runs during the transfer
  (`Readout_Segments`, command 3) or again on the stored record (`a954c`, command 2). `a97fc` is
  the level-crossing search, not min/max.
* **No hardware averaging registers** were found. Averaging, extrema and ERES are software
  processing.

---------------------------------------------------------------------------------------------

## 5. Readout

### 5.1 Data path

```
ADC (HAM435, 8-bit, 500 MS/s each) → HMM436/MAM424 (0x2300_0000, per ch, 1/2/4 MAMs)
   → MNX427 (pass-through or min/max) → MTC428 transfer → BUFFER_MEM DRAM 0x2800_0000 + ch·0x80_0000
   → CPU reads the DRAM (no DMA engine found; plain loads)
```

### 5.2 Transfer sequence — `a9170` (HMM → buffer), `a97fc` (level crossings of the stored record), `a8da8`, `a977c`

1. `a0264`: MAM SA / count set-up (start at the computed segment start / stop address).
2. MNX gate off.
3. MTC **hmm addr** (0x23490001) ← channel mask | MAM.
4. MTC **mode** cmd ← 1 (HMM read, nothing stored).
5. MTC **scan cntr** (0x23490004, 16-bit) ← samples in front of the record; wait bit15 = 0 (`b52d8`).
6. MNX gate on; MTC cmd ← 3 (store).
7. scan cntr ← n (≤ 0x3FFF per chunk, or one screen column); wait; repeat for the rest.

Readout entry points: `cd5bc` → `d1f08` → `b9190` (MulSeg_Readout) → `bcdd0` (segments) /
`bd1e4` (RIS). "WA_READOUT" (`d319c`), "last_readout" (`d1bd0`).

### 5.3 Data format and trigger position

* Buffer memory holds **16-bit signed words, ADC code in the high byte** (MNX min/max reset values
  0x7E00 / 0x8100; buffer test pattern 0x5500 / 0xAA00 / 0xFF00).
* **Trigger time** (`c1a14` / `b3d60`): wait MCG ST.RAMPSP = 0, then read MTB TShi, TSlo, IT
  (interpolator), RT, and MCG RT_r. Coarse time = RT·8 − (MCG_RT >> 5).
  The fine offset uses the TDC calibration in the timebase object (`bf248`, constants
  5e-12 = 5 ps TDC LSB?, guess).
* The MAM stop address (EA, ST bit6 marks the MAM holding the stop point) gives the circular-buffer
  wrap point. Data are re-ordered by the start-address computation (`bec98`).

---------------------------------------------------------------------------------------------

## 6. Minimal sequence for new software (ran on the instrument 2026-12-13)

- Reference: `sw/model/lc584.c` (`lc584_init`, `lc584_acq_arm`, `lc584_acq_stop`, `lc584_acq_transfer`). Results:
  docs/12 §11.3 and §11.4.
- Scope: 4 channels, 100 MS/s, no trigger; software stops the acquisition. Blocks are 64 samples.
- All register accesses are byte accesses. "← 2 bytes" means the most significant byte first, at the lower address.

**Set-up, once:**
1. Detect the board (docs/12 §11.2). MTC428: RST ← 0F, then 00; DRAM add inc ← 01.
2. Buffer test on each channel. Each MNX427: Mode ← 03, wait 8 µs, Mode ← 80; Format test; Mode ← 80, 00. Then the
   same reset through the broadcast address.
3. MAM presence test on each chip (docs/chips/lc584/mam424_hmm436.md §4). Then through the two write-all
   addresses: SA and MD ← 0, SR ← 04 twice, TC ← 08.
4. MCG426: CS ← 04 (ENPHDET).
5. MTB411: CD ← 80 and read it back (bit 7 set = MTB411A), then CD ← 88 (00 on the plain part). SS, PE, MD, MA,
   PO, T1, T2 (T3, T4 on the A part), FD and DV ← 0. CLR ← 0. MCG MC ← 0.
6. MCG ST bit 4 gives the base period: 1 = 250 ps, 0 = 500 ps.
7. Serial: HSY path word ← EDEEF5F6 (32 bits), digitizerInSel ← 66 (8 bits).
8. Analog set-up (docs/12 §11.4): CALOSC_BEEP ← 00. Then per channel:
   - digitizer trims: all eight fields ← 0x200; the four delays ← 90;
   - front-end gain DAC ← 0x1000, offset DAC ← 0x1FFF;
   - front-end word ← 0x107600 (frames 0, 2) or 0x407600 (frames 1, 3).

**Acquisition of N samples with the trigger point at sample D:**
1. seglen = ceil(N/64) + 3 blocks; pre = ceil(D/64); post = ceil((N − D)/64) + 1.
2. MCG FD ← EE, then the divider code (72 for 10 ns at the 250 ps base, 30 at 500 ps).
3. MTB PE ← pre − 1 (2 bytes), PO ← post − 2 (4 bytes), CTS ← 0.
4. MAM chips a, through write-all: CS ← 3D, OA ← 0, SA ← 0, MD ← seglen, CS ← 06, SR ← 05, CS ← 10.
   Chips b: SR ← 04, CS ← 10.
5. Start: MTB CLR ← 0, MCG MC ← 0, MTB SS ← 01, MCG SS ← 01.
6. Wait at least N sample periods.
7. Stop: MCG SS ← 00. The stop block is EA (2 bytes at +4) of channel D, path d, chip a. Then MTB CLR ← 0, MCG MC ← 0.
8. Place the record. It starts back = post·64 + D − 21 samples before the start of the stop block (21 = the
   4-channel latency of 22, less 1).
   - Q = ceil(back/64); read start block rs = (stop − Q) modulo seglen; skip = 64·Q − back.
9. Readout set-up:
   - MTC428 mode ← 00. MNX427 broadcast: Mode ← 80, 08; Compute ← 61; MnMx ← 01.
   - Buffer window: read word 0 of channel A and write it back. The transfer stores from the buffer address
     accessed last.
   - MAM chips a: CS ← 3D, OA ← 0, SA ← rs, MD ← seglen − rs, CS ← 06, SR ← 05, CS ← 10, SR ← 05.
   - MAM chips b: the same with SA ← 0, MD ← 7FFF, SR ← 04.
   - MAM chips a: SA ← 0, MD ← seglen. The counter reloads these when it reaches the end of the ring.
10. Skip: MNX Compute ← 41 (gate closed); MTC428 hmm addr ← F0, mode ← 10, scan cntr ← skip (2 bytes).
11. Store: MNX Compute ← 61; MTC428 mode ← 30; scan cntr ← N, in counts of 0x3FFF or less.
    - After each mode or count write, wait until bit 7 of MTC428 +4 reads 0.
12. Results: N words per channel from buffer word 0, the signed ADC code in the high byte. MNX427 Min (+8) and
    Max (+A) per channel. MNX broadcast Mode ← 88.

- Ran for N = 64 to 100,000. The skip count is exact to the sample (docs/12 §11.3).
- A skip count of 0 was not tried. The driver moves D by one sample when the skip would be 0.
- The calibration square wave is recorded on all four channels with this set-up (docs/12 §11.4).
- A square wave on the channel 1 BNC is recorded with the same set-up, through ÷10 and ÷100 (docs/12 §11.5).
- The CAL BNC output on the channel 2 BNC is recorded too. It is in the buffer of record channel 3 (docs/12
  §11.6).
- The same signal on the channel 3 BNC is in the buffer of record channel 2 (docs/12 §11.7), and on the
  channel 4 BNC in that of record channel 4 (docs/12 §11.8).
- With a two-channel path word of the switchyard an input fills two adjacent buffers, with a one-channel word
  all four (docs/12 §11.9). The interleave clock was not set for this.
- With MCG ENPP 1 or 2 the same sequence samples these buffers in turn: 100, 200 and 400 MS/s for the input
  with N = 40, 20, 10. The order at one index is record 2, 1 (4, 3) for two buffers and 2, 4, 1, 3 for four
  (docs/12 §11.10).
- With another divider code in MCG FD the same sequence runs at 500 and 800 MS/s, 1 and 2 GS/s on all four
  channels (N = 8, 5, 4, 2; ENPP 0). The block counts and the latency value 22 stayed as at 100 MS/s (docs/12
  §11.11).
- With N = 1 (FD code 0x01) and ENPP 2 or 1 one input is sampled at 4 or 8 GS/s. The 16 delay DACs have to be
  set for it: 125 ps between the digitizers at 8 GS/s, and the four ADCs of each one aligned. The host did
  that and merged the four buffers (docs/12 §11.12).
- Not done yet: calibrated offset and gain trims (at 2 GS/s the four ADCs of a digitizer differ by up to
  4 counts), the trigger and its time measurement, the latency value for each rate, the delay calibration
  and the merge of the buffers in the firmware.

---------------------------------------------------------------------------------------------

## 7. Open questions

* CPU-board decode of the 0x23xx_xxxx / 0x28xx_xxxx windows versus the 0x34xx window (see 06);
  0x23400000, 0x23450000 and 0x234B0000 have no users found.
* Which digitizers the firmware delays at 8 GS/s (ENPP 1 gives two clock phases only, §3.1), and the meaning
  of the latency table `0xa3214`.
* MTB registers MD, MA, EDEACL, ITTEP, and the exact meanings of the ST bits; how IT/RT combine into
  ps (TDC calibration constants, `bf248`).
* MTC428 command 3 stores (§6 step 11), and "BUFF add" reads the bytes stored [measured 2026-12-13]. Whether the
  transfer can run concurrently with re-arm is open.
* Source of the trigger offset (vfunc +0x14 on `8bed8`) used in the delay computation.
* Which model byte `0x3a9f21` corresponds to LC584 AL/AM/AXL memory options.
* `192e64(0x44)` called on MTB ST bit4 (interrupt acknowledge?).
* Table `0x10523c` second half (powers of two) usage; `DAT_003093a4` readout mode 3.
* The LC684 manual's timebase schematic sheet ("Timebase 1/6") is missing, so the MCG/MTB pinout
  cannot be cross-checked.
