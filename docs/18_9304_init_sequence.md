# 18 — 9304 main-board initialisation in firmware 6.7.0, to replicate on the BBB

Status: map from static analysis of 6.7.0 (2026-11-14), first parts checked on the real 9304 through the rev C
adapter. Tags: **[read]** seen in code, **[inferred]**, **[measured]** on the board.

The plan: replicate the steps in order, one block at a time, each as an `adaptertest` command, skipping
everything that concerns the 68020 and the CPU card. Sources: `extracted/93xx670/app_decompiled.c`, docs/15
(6.7.0 overview), docs/16 (§3.3a: what the board answers), docs/09 (9374 8.2.2, same design family).

## 0. Conventions in 6.7.0

- **Reset path [read]:** `_reset` 0x14C → `vec59_3918` (early hardware, identification) → `0x30F4` →
  `vec62_c049c` → **`FUN_c04a4` (init, §2)** → `FUN_c0584` (main loop, never returns).
- **Delays:** `FUN_3070(n)` is a busy-wait of n loop counts, not µs [read]. Its real duration is still open.
- **Interrupt mask:** `FUN_324c(n)` sets the interrupt mask to level n [read].
- **Serial driver `FUN_7d558(dev, wr, reg, buf, len)` [read]:**
  - The device table is in RAM at 0x0040_AD7E, copied from ROM 0x10573C (RAM = ROM + 0x305642).
  - It masks interrupts to level 5 for the whole transfer.
  - **Write:** n bits, MSB first, bit 7 of each byte to dev+0x100. Then a write to dev+0x200 (latch strobe),
    then a write to 0x0140_F000 (deselect).
  - **Read:** n×8 reads of bit 7 at dev+0x100, then deselect. No select write before a read.
  - **1-bit devices 12/13/19** (0x0140_5000 / 6000 / 2000) are read as bit 7 of the base address.
- **Hard-option bits** at 0x0040_60FE:
  - 0x4000 = no acquisition board;
  - 0x2000 = I2C/ProBus option (set as 0x2010 when the PCD8584 answers);
  - 0x10 = CAL DAC present.

## 1. Before the init driver (`vec59_3918`): the main-board steps

| Step | Accesses | BBB |
|---|---|---|
| CPU-card register 0x0110_0000 ← 0x40 | possibly the main-board reset/attention control [inferred] | CTRL `_RESET` (`ad reset 0`) |
| `FUN_3420` | status device 11 (0x0140_4000), 2 bytes; 0xFF → hard option 0x200 | `ser 1404000 10` |
| `FUN_331c` identification | byte probes, BERR-guarded: 0x02C0_0000 (silent → 0x4000), 0x0310_0000, 0x0370_0000; 0x02D0_0000 ← 0x55AA, byte at +1 = 0 → class 0 | `id`, `t16`: **passes** [measured] |
| `FUN_7ebd6` PCD8584 | 0x0308_0602 ← 0x80, 0x0308_0600 ← 0x55, read back = 0x55; 0x0602 ← 0xA0, 0x0600 ← 0x18; 0x0602 ← 0xC1. Success sets 0x2010 | writes acknowledged, **reads silent** [measured]; on the 9304 maybe the ProBus option is absent |
| no PCD8584, class 0 | status device 11, 1 byte; bit 4 = 0 → 0x10 (CAL DAC) | |

## 2. `FUN_c04a4`: the 37 top-level steps

Steps with main-board hardware are in bold. The others are software, NVRAM, RTC or display set-up [read], and
steps 23–35 have no static hardware path [inferred].

| # | Function | What | Hardware |
|---|---|---|---|
| 1 | 51040 | status log | — |
| **2** | **b5fee** | CL_PROM: calibration EEPROM image over I2C (only with 0x2000) | PCD8584 |
| 3 | 3c5c | class descriptor (class 0 → ROM 0xE8FAB) | — |
| **4** | **3aa4a** | buffer-memory probe and sizing | parallel |
| 5 | c0720 | counts | — |
| **6** | **360e** | model name from status device 11 | serial |
| 7 | bf034 | memory parameters | — |
| 8 | 3adae | DAC address map (pointers only, §3) | — |
| 9–17 | 53348, 4bf12, 515fa, 7a496, 4ec52, 4f398, 4f17e, 7f53c(0), befa2 | NVRAM, RTC, I/O configuration, trace descriptors | CPU card |
| **18** | **3a8a8** | acquisition pointers, CAL output, **starts the 30 ms overload poll** | parallel, serial |
| 19 | 324c(0) | interrupts enabled (the poll starts running) | — |
| **20** | **c0478** | power-on beep | 0x0320_0006 |
| **21** | **b5df4** | power-on autocalibration | heavy (§4) |
| **22** | **34c3e** | ProBus / watchdog ADC (only with 0x2000) | serial 18/19 |
| 23–35 | 1bf22 … 82090 | software | — |
| **36** | **c0478** | second beep | 0x0320_0006 |
| **37** | **81f08** | front panel `81 5A 0D`, then FP_Handle | CPU-card device 3 |

Then the main loop `c0584`: remote I/O, `7a0c4`, **`44ecc` WA_Cont → `2b84a`**, which does the first complete
hardware write and arms the acquisition (§5).

## 3. Main-board register map used by the init [read]

| Address | Width | Block | Use |
|---|---|---|---|
| 0x0200/0240/0280/02C0_0000 | 16 | buffer memory ch1–4 | data in D15..8, +0x10 = data start, sizing at +0x100 |
| 0x0310/0314/0318/031C_0000 | 16 | 6.7.0's "MMC413" window; on the 9304 `_SMNX` = A224 **MNX401** min/max (docs/chips/93xx/mnx401.md) | 0x0310_0000 ← mode word (shadow 0x0041_8A30), +2 ← 0; fill = shadow \| 0x43E |
| 0x0320_0000..05 | 8 | MST412 (6 bytes) | defaults `bf ff ff ff ff 00` (ROM 0xEE93C), one byte per call |
| **0x0320_0006** | 8 | `_SWREG` A439: RMIE, buzzer (bit 2), CAL mux (bits 7..5) | normal 0x60 [measured: beep works] |
| 0x0320_0007 | 8 | ADC-BUF | |
| 0x0330_0000.. | 8/16/32 | MTB411 time base | +0x00 mode (shadow 0x0041_895E \| 8), +0x01 arm (1 run / 0 stop; read: bit 3 tested before arming, bit 5 = busy), +2, +4, +6, +8, +0xE, +0x10, +0x18/19, +0x20/24/28 (32-bit), +0x2C CAL frequency |
| 0x0300_0000 + 4·ch, +2 | 16 | DAC gain/offset per channel | 0x7FFF at the start of autocal |
| 0x0300_0010, 18/1A/1C/1E | 16 | DAC trigger thresholds | |
| 0x0300_0014 | 16 | CAL DAC | |
| 0x0300_0040.. (+0x40 alias), 0x0300_0054/56 | 16 | DAC writes during autocal, CAL amplitude | |
| serial 4..7 = 0x0141_0000..3000 | 16 bits | front end ch1–4 (MFE) | **relays, 50 Ω** |
| serial 8 = 0x0141_4000 | 16 bits on class 0 (40 on the 9350/9370) | trigger (MTR) | external path, CAL ×10 |
| serial 10 = 0x0141_5000 | 16 bits | EXT-TV-SEL | |
| serial 14 = 0x0141_6000 | 24-bit frames | per-channel registers | not in the class 0 apply (part 5 note) |
| serial 18 = 0x0141_7000, 19 = 0x0140_2000 | | ADC0858 watchdog ADC, EOC | |
| serial 23 = 0x0141_B000 | 32 bits | trigger source select | not written on class 0 |
| serial 11 = 0x0140_4000, 12 = 0x0140_5000 | 8 / 1 bit | status, overload sum | `c0`, `00` [measured] |

## 4. Step details

- **#4 3aa4a, buffer sizing [read]:**
  - For each channel 3..0 (`3a584`), 16-bit accesses at base+0x100+k·0x200, k < 8: write 0xFF00, write
    0x1500, read it back, check that base+0x100 did not alias, write 0.
  - A channel counts as present with at least 0x800 points.
  - Then it sizes the last channel up to 4096 steps (2 MB span). The memory class is the largest table entry
    ≤ the size (table at bank 2 0x10015C). [measured: 65,536 points, but see docs/16 §3.3a: BA22 does not
    reach the PSRAMs, and CPU writes hit 4-word groups]
- **#18 3a8a8:** pointers as in §3, then CAL output (`3f164` → `45558(4)`):
  - 0x0330_000E ← 0;
  - 0x0330_002C ← frequency (table 0xF13F0, NVRAM 0x0100_6261);
  - CAL mode from NVRAM;
  - with 0x10: 0x0300_0056 ← amplitude;
  - delay, then 0x0320_0006 ← shadow.

  It then schedules the **30 ms overload poll** `LAB_3d53a`:
  - 1-bit read of 0x0140_5000;
  - if set: status device 11; bits 0x01..0x08 = ch1–4, 0x20 = external trigger;
  - the overloaded input is then switched to 1 MΩ (coupling 2 in NVRAM) and the hardware re-applied
    (`3bf5e`).
  - **This is the 50 Ω protection. It switches relays on its own.**
- **#20/#36 c0478, beep:** 0x0320_0006 ← shadow | 0x04, delay 100000, then ← shadow & ~0x04 (100 ms).
- **#21 b5df4, autocal** (only when a channel is present):
  - every gain/offset DAC ← 0x7FFF;
  - `b5cfc(0)`: stops the acquisition (0x0330_0001 ← 0);
  - writes device 10 and each channel's FE word, then waits for the relays to settle (50000 counts, 150000
    when the coupling changes);
  - `a90f6`: MTB set-up (+0xE ← 0, +0 ← 0, +0x28 ← points−1, +2 ← 0xFFFF, +0x10 ← 1, +6 ← 0, +4 ← n, +0x18 ← 0);
  - per gain range and channel: CAL DAC at 0x0300_0054; the ×10 bit in the trigger frame; gain/offset DAC
    sweeps at 0x0300_0040+4·ch (10 values from 0xFCF3C, FFDC…2198) and +0x42; measures from buffer memory;
  - re-check every 600 s.
  - Still to analyse: `a7f0a`, `a7b5c`, `a7ff6`, `bcc08`, the measurement path, `3d380` (FE cal word).
- **#22 34c3e** (only with 0x2000):
  - ADC0858 on device 18; EOC on device 19, polled up to 400 × delay 30;
  - commands 0x8E0 (12 bits), reads, 0xCD0 write with 0x4F0 verify, 0x880.
- **#37 81f08:** front panel, as in docs/16 §2 (done on the BBB: `fp init`).

## 5. First hardware apply (main loop, `44ecc` → `2b84a`) [read]

1. **`29eae`, time base:**
   - MST412 6 bytes to 0x0320_0000..05 (`27f14`, one byte per call);
   - then MTB411: +0x0E ← 0, +0x08 ← 0, +0x00 ← mode | 8, +6, +4 (16-bit), +0x28 (32-bit), +2 (16-bit),
     +0x10, +0x20, +0x24 (32-bit);
   - then 0x0320_0006 ← shadow;
   - then `2b160`: +0x18/+0x19 ← 0, +2.
2. **`3bf5e`, front end and trigger:**
   - per channel: FE serial device 4+ch, 16 bits; then gain/offset DACs;
   - thresholds 0x0300_0018/1A/1C/1E/10;
   - trigger device 8, 40 bits;
   - device 10, 16 bits; device 23, 32 bits; CAL DAC 0x0300_0014.
   - **Relay sequencing (`3b9b6`):** when FE bits 0x8002 change, the word is first written with bit 1 forced,
     then a 3000-count wait, then the final word. Bits 1 and 15 are relay or 50 Ω bits.
3. **Arm:** 0x0330_0001 ← 1. Before arming, bit 3 of the read-back is tested; bit 5 is waited on as busy.

## 6. Order for the BBB, one block at a time

| Part | Content | Risk | Status |
|---|---|---|---|
| 1 | identification, sizing, status reads, beep | none | done (`t16`, `mem`, `ser`, `beep`) |
| 2 | MST412 defaults, MTB411 stop and idle registers (§5.1), no arming | none known; no relays | **`init9304`** (2026-11-15); MTB411 still reads `ff`, its status is not used |
| 3 | 0x0310_0000 (6.7.0 "MMC413"; on the 9304 the MNX401, docs/chips/93xx/mnx401.md) and device 14 | low | **nothing at power-on on class 0** (2026-11-15, below): 0x0310_0000 belongs to part 7, device 14 to part 5 |
| 4 | DAC writes: gain/offset 0x7FFF, thresholds | analog levels only | gain/offset and thresholds (mid-scale, our choice) in **`init9304`** |
| 5 | front ends and trigger (devices 4–8, 10) with the relay sequencing | **relays, 50 Ω** | write path built: `sw/model/m93xx_fe.c`, `fe` command; 50 Ω refused unless `fe 50 on` with the watch running. **Relays click on all four channels** (2026-11-15, below). **Edge trigger on a channel works** (`trig`, `acqt`, below), **threshold calibrated** (`tcal`, 2026-11-16, below); EXT, TV and the qualified modes not done |
| 6 | the overload poll (30 ms) on the BBB | it protects the 50 Ω inputs | **done** (2026-11-15): `ovl`, task OVLD, on after `init9304`; an overloaded channel goes to DC 1 MΩ, EXT loses TRAC50 (`m93xx_overload_action`) |
| 7 | arm and read back a first acquisition | | **forced acquisitions work, in time order** (2026-11-15, below): MTB reads with the fixed-time read (docs/16 §3.3a), record placed from EA (+0x0A); `acq`, `tb` |
| 8 | vertical calibration: gain DAC and zero per channel and range | analog levels only | **done** (2026-11-16, below): `vcal`, `fe <ch> <V/div> <cpl> [offset div]` applies it; 25 counts/div, zero 0, checked against a 3 V square; saved on the µSD card (`cal save`, loaded by `init9304`); interleave matched |

**`init9304` (adaptertest, `sw/model/m93xx_init.c`)** runs parts 1, 2 and the gain/offset half of 4 in 6.7.0 order:
identification, sizing of channels 4..1, gain/offset DACs to 0x7FFF, MST412 defaults, MTB411 idle, `_SWREG`, then
the 100 ms power-on beep. A step that gets BERR is logged and the others still run. First run on the 9304
(2026-11-15): all steps pass, 65,536 points per channel.

**Part 2 by hand (2026-11-15), every multi-byte register written one byte at a time, high byte first:**
- **autocal set-up** (`b5cfc` + `a90f6`): +0x01 ← 0, +0x0E ← 0, +0x00 ← 0, +0x28 ← 19 (32-bit), +0x02 ← 0xFFFF,
  +0x10 ← 1 (32-bit), +0x06 ← 0, +0x04 ← 9, +0x18 ← 0. These are the values for class 0:
  - base period 10 ns (`DAT_0041764a`);
  - autocal 128 points at 200 ns (ROM 0xFCF78/0xFCF7C);
  - interleave 4 × 4 (descriptor 0xE8FAB +0x0D/+0x0E);
  - so FD = 200/10 − 1 and +4 = 128/16 + 1.
- **first apply** (`29eae` + `2b160`):
  - MST412 `bf ff ff ff ff 00`;
  - +0x0E ← 0, +0x08 ← 0, +0x00 ← 8, +0x06 ← 0, +0x04 ← 9, +0x28 ← 19, +0x02 ← 0x10, +0x10 ← 0x40, +0x20 ← 0,
    +0x24 ← 0;
  - `_SWREG` ← 0x60, +0x18 ← 0.
- **Result:** all writes acknowledged, every MTB411 register still reads `ff` (docs/16 §3.3a).

**Part 3 on class 0 [read, 2026-11-15]:** 6.7.0 writes neither block during init.
- **0x0310_0000** (16-bit mode word, +2 cleared) is written only while acquiring:
  - `2be4a`, called by the acquisition stopper `2ba0e`: mode ← shadow 0x0041_8A30 | 0x43E, +2 ← 0, then
    MTB +0x01 ← 1, a delay, MTB +0x0C ← 1 (forced trigger);
  - the calibration acquisitions (around 0xA6C80 and 0xB8F00): mode ← shadow, or 0x307, then MTB arm, wait on
    MTB status `& 0x21` / `& 0x96`, read MTB +0x0C or +0x14;
  - `acb10` after a readout: +2 ← 0.

  On class 0 the shadow stays 0; only the special mode of `33c5c` sets it (0x100 | 0x400 | count). This
  belongs to **part 7**.
- **Serial device 14** (24-bit: 2 bytes per channel from 0x0040_9B7C + 12·ch, then the common byte
  0x0041_8A2E; register index per channel from ROM 0xF0068 = 0, 4, 2, 6) is sent by `3b820`. In the apply its
  caller is `40de6`, which runs only with flag 0x0041_86A6 bit 2, so **not on class 0**. The calibration
  routines `acc06`/`ad804` and `b8f2a` also call it [open: whether on class 0].
- **The thresholds** (rest of part 4): on class 0, two computed trigger levels go to 0x0300_0012 (path A) and
  0x0300_0010 (path B) through `3bd5c`. The 16-byte copy of `3be96` to 0x0300_0010..1F is the other classes'
  path. Both come from the trigger settings, so they wait for part 5.

**Part 6 [read 2026-11-15, running on the BBB]:**
- **6.7.0 `LAB_3d53a`:**
  - reschedules itself every 0.03 s;
  - reads the 1-bit device 12 (`7d558(12, read, len 0)`);
  - only when that is set and the hardware is real, reads one byte of device 11, passes it to `36b84` when
    the ProBus option is present, then to `3d3a8`.
- **`3d3a8` on a 4-channel board** (bit masks at ROM 0xF0106):
  - **status 0x01/0x02/0x04/0x08 = ch1–4.** Once per channel (flag at 0x0041_7356 + 32·ch + 0x15): the
    coupling becomes 2 in NVRAM (0x0100_6264 + 12·ch + 0x0A) and in RAM, +9 ← 1, `2d312(ch, 1)`, event
    0x44 + ch;
  - **0x20 = external trigger.** Once (0x0041_8AB2): the trigger coupling becomes 2, message
    "OVERLOAD on External Trigger Input.", event 0x48;
  - if anything changed, `3d5b8` then the front-end apply `3bf5e` (relays).
- **BBB:**
  - `bus_serial_bit()` samples a 1-bit device with no clock, strobe or deselect;
  - `m93xx_overload_poll()` latches each input once and counts every overloaded poll;
  - task OVLD (priority 90) runs it every 30 ms under the command lock and prints "OVERLOAD on …".
- **First run on the 9304:** 169 polls in 5 s, device 12 = 0, status `c0`.

**Part 5, firmware side [read 2026-11-15].** On class 0, 0x0041_8A1D is true (set for class 0 only), so the
9304 takes the "reduced" paths of the apply `3bf5e`. They differ from the 9374/9350 paths that §3/§5 first assumed:
- **no device 23**;
- the **trigger frame is 16 bits**;
- only **two threshold DACs**;
- **device 10 goes through the relay sequencer**.

The apply runs:
1. `3c3e2`: CAL DAC value, 0x7FFF by default;
2. `3c450`: FE words;
3. `3c58c` → `3c974`: trigger bytes and levels;
4. `3ce28` → `3cb10`: device 10;
5. `3c5fc`: trigger byte flags;
6. then the writes: `3c1e2` (per channel: FE word through `3b9b6`, gain/offset DACs through `3bee2`), `3c2ac`
   (thresholds `3bd5c`, trigger `3bc42`), `3c2e2` (device 10 through `3b9b6(4, …)`, CAL DAC `3bcf4`);
7. finally `3c38c(1)`.

**FE word, devices 4..7, 16 bits:** `3d380(range, coupling)` = ROM 0xF00BE[range] | ROM 0xF00F6[coupling], then
\| 0x20 when the bandwidth limit is on (0x0041_7352 > 0), \| 0x10 on the channel that is trigger source A,
\| 0x08 on trigger source B.

| Coupling (`VERT_COUPLING` enum, 0x0D382F) | 0 DC 50 Ω | 1 ground | 2 DC 1 MΩ | 3 ground | 4 AC 1 MΩ |
|---|---|---|---|---|---|
| bits | `8003` | `0002` | `8002` | `0002` | `8000` |

| Range (`FIXED_VERT_GAIN` index) | 10 2 mV | 11 5 mV | 12 10 mV | 13 20 mV | 14 50 mV | 15 0.1 V | 16 0.2 V | 17 0.5 V | 18 1 V | 19 2 V | 20 5 V |
|---|---|---|---|---|---|---|---|---|---|---|---|
| bits | `6044` | `5044` | `4840` | `4480` | `4280` | `4180` | `0840` | `0480` | `0280` | `0180` | `0180` |

- Bit 0 = **50 Ω** (only DC 50 Ω has it), bit 15 = signal / ground, bit 1 = DC / AC (ground keeps bit 1).
- Bit 14 separates 2 mV–0.1 V from 0.2 V–5 V; bits 13..8 are a one-hot gain select; bits 7/6 and 2 vary with
  the range.
- **Relays:** `3b9b6` grades mask 0xC003 (bits 15, 14, 1, 0) as relay changes (return 3), and a change of bit 1,
  or of bits 15/14 with bit 1 off, as 5. The caller turns that into a settling wait.
- **Relay sequencing:** if bits 0x8002 go from both set to both clear, the word is first sent with bit 1 still set,
  then after `3070(3000)` the final word (and the mirror for clear → set). With the table above that transition
  never happens; it matters for masked words such as the calibration's `FE & 0x7FFE` (ground, no 50 Ω).
- The overload fallback "coupling 2" is DC 1 MΩ (`8002`).

**Trigger, device 8, 16 bits** (`3bc42`): byte 0 = path A (0x0041_8A3C), byte 1 = path B (0x0041_8A3D), built by
`3c7c4`:
- bits 6..3 = coupling code from ROM 0xEFE34 `01 03 05 04 03 00`, or `08 0a 0c 04 03 00` with the bandwidth
  limit;
- bit 2 = 1 for a channel source;
- bits 1..0 = slope (01 / 10), 11 for trigger coupling 4;
- bit 7 of byte 0 comes from 0x0041_8AA6 bit 25 (`3c3e2`: set by default).

**Thresholds:** path A → 0x0300_0012, path B → 0x0300_0010 (`3adae`). **CAL DAC:** 0x0300_0014.

**Device 10, 16 bits, through `3b9b6(4)`** (`3cb10`):
- base value ROM 0xF0070[trigger mode] = `eb ab 6b 2cb eb f7`, 0xF8 / 0xD7 in two special cases, \| 0x10;
- an EXT source on path A adds 0x4000 (0x6000 with a flag), and 0x1000 for EXT rather than EXT/10;
- EXT on path B adds 0x3000, EXT/10 on path B adds 0x2000;
- bits 0x7000 are graded as relays (return 3).

**Device 14:** sent only on the other path of `3bf5e` (flag 0x0041_86A6 bit 2), so **not on the 9304**.

**Part 5, hardware side [read from SCHEMA-9304A-3, 2026-11-15; agreeing with the firmware above].**
- **Sheets:** uP control 8-18..8-20 (PDF 237–239); FE channel A 8-23..8-25 (PDF 242–244), B/C/D 8-26..8-34
  (refs 2xxx/3xxx/4xxx); FE trigger 8-35/8-36 (PDF 254/255).
- **Serial decoder A4 (74HCT138):** Y0..Y3 = `_TRFE_A.._D` (devices 4–7), Y4 = `_TRFE_T` (8), Y5 = `_TRTV_T` (10),
  **Y6 not connected** (device 14 has no hardware), Y7 = `_TRPAG` (watchdog ADC). Device 23 (0x0141_B000) has
  BA15 = 1, which disables A4, so it has no hardware either.
- **All registers are 74HC594s cleared by `_RESET`.** After a reset, or with nothing written yet, every input is
  disconnected (amplifier on `VCAL_x`), the attenuator is in, AC, and **no 50 Ω anywhere**.
- **Relays:** driven by ULN2003, bit = 1 = coil energized.

**FE register, channel A refs** (A1005 = bits 15..8, A1008 = bits 7..0):

| Bit | Net | Function, bit = 1 |
|---|---|---|
| 15 | `RECAL` → RL1000 | input connected; 0 = amplifier on `VCAL_A`, BNC on 1 MΩ to ground ("ground" coupling). ANDed in hardware with the channel's overload comparator |
| 14 | `REDIV10` → RL1002 | attenuator (950 k / 52.63 k, about ÷19) **out**; 0 = attenuator in |
| 13..8 | `GA2mV` `GA5mV` `GA10mV` `GA20mV` `GA50mV` `GA100mV` | MFE409 (A1003) gain select, one-hot |
| 7 / 6 | `ADINV_A` / `_ADINV_A` | SP9750 ADC code inversion (complementary) |
| 5 | `BWL` | bandwidth limit (270 pF on `ADCIN_A`) |
| 4 / 3 | `OUTOMTR2` / `OUTOMTR1` | channel pick-off to trigger comparator 2 / 1 (DG403 A1006) |
| 2 | (DG201 A1002) | offset `OF_A` through the ÷10 divider (the 2 and 5 mV ranges) |
| 1 | `REAC` → RL1003 | DC (shorts the coupling capacitor C1019); 0 = AC |
| 0 | `RE50` → RL1001 | **50 Ω** termination (2 × 100 Ω) |

`BWLO_A` = NOR(bit 14, bit 0) adds 33 pF when both are 0.

**Trigger register, device 8, 16 bits** (A5005 = bits 15..8 = comparator 2 = firmware path A, byte 0x0041_8A3C;
A5004 = bits 7..0 = comparator 1 = path B):
- per byte, from bit 7 down: [`CAL40` / `TRAC50` | TBWL | HFREJ | AC | DC | `SET_IMTRx` | SNEG | SPOS];
- bit 15 `CAL40` picks the calibrator tap (1/40 or 1/4);
- bit 7 `TRAC50` requests **EXT 50 Ω** (RL5001), gated in hardware by `_OVFE_T`.

**Device 10, 16 bits** (A5009 = bits 15..8, A5008 = bits 7..0):
- 15 `TVINV`; 14 `TEXT_ON_MTR2` (RL5003); 13 `TEXT_ON_MTR1` (RL5002); 12 `EXT10` (RL5000, 1 = ×1, 0 = ÷10);
  11 `SETHDTV`; 10 `SET875`; 9/8 `MB`/`MA` (TV select);
- 7..0 `_STI _STW SVS _STAT ST3 ST2 ST1 ST0` to the time base.

**Overload [read]:**
- Each channel has a thermal sensor: a diode pair coupled to the 50 Ω resistors, against an ambient pair (LM339).
- On overload `_OVFE_x` goes low and **releases RL1000 by itself (BNC disconnected), but not RL1001 (50 Ω)**. So
  the firmware must clear bits 0 and 15, which 6.7.0 does by forcing coupling 2 (DC 1 MΩ, `8002`).
- For EXT, `_OVFE_T` drops the 50 Ω relay RL5001 directly.
- Status A6 (74HCT165, read through /Q7):
  - D0..D3 = `_OVFE_A.._D`, D4 = `_PPOFF`, D5 = `_OVFE_T`, D6/D7 not traced. A bit reads 1 when its line is low.
  - [open] the sum `OVFEOR` (A8 74HCT30) is drawn as a NAND of all eight lines, but device 12 reads 0 while
    status reads `c0`. D6/D7 must then be strapped or excluded; check on the board.

**Still [inferred]:**
- relay sense, read from the contacts as drawn (but bits 14 and 12 agree with the firmware's use);
- `ADINV` → `LINV`/`MINV`;
- the MTR408 pin levels;
- what `SET_IMTR` does;
- the `ST*` codes;
- channels B–D relay refs, assumed to follow A.

**First relay writes [measured 2026-11-15]:** `fe all 5 gnd` (`0182`) then `fe all 5 dc` (`8182`), then a timed run
(scratchpad `relaytest.py`, 2 s per step):
- all input relays together, three times;
- on channel 1: RL1000 input, RL1003 DC/AC and RL1002 attenuator (5 V/div ↔ 0.1 V/div), three times each;
- channels 2–4 one by one.

Clicks were heard for the groups and for each channel. The bus trace shows `0182` then `8182` on device 4, 19.5 ms
apart (the 20 ms relay settle). The overload watch stayed at 0 throughout (9,390 polls). The final state is all
channels DC 1 MΩ, 5 V/div, no 50 Ω.

**Safe first write [proposal, done]:** every channel at ground, 5 V range (`0x0180 | 0x0002` = **0x0182**), then DC 1 MΩ
(**0x8182**), never bit 0. Per the sheets: bit 15 connects the BNC, bit 14 = 0 keeps the attenuator in, bit 1 = DC,
bits 8 and 7 = 100 mV gain cell and ADC sense, no 50 Ω. The trigger and device 10 stay at their reset value 0
(EXT ÷10, no EXT 50 Ω).

**Part 7, first acquisitions [measured 2026-11-15]** (scratchpad `acq1.py`..`acq3.py`, `acq.py`; the 6.7.0 forced-trigger
path `2be4a`, end-of-acquisition interrupt `2a65a` on level 6 = `_ITMB`):

1. `_SWREG` ← 0x61. **RMIE (bit 0) releases A431**, the flip-flop behind `_ITMB` (page 8-50). With RMIE = 0,
   `_ITMB` stays high.
2. MMC 0x0310_0000 ← 0x043E (class 0 shadow 0 \| 0x43E), +2 ← 0.
3. MTB +0x0E ← 0, +0x10 ← 0 (32-bit), **+0x01 ← 1 (arm)**. `_ITMB` goes high while acquiring; the MMC mode reads
   `041e` (bit 0x10 = acquiring).
4. Forced trigger: MTB +0x0C ← 0x0001 (two byte cycles).
5. **`_ITMB` goes low after 10–11 ms**, the same with the fine divider at 19 or at 99,999, so the end does not
   follow the sample clock yet [open].
6. **Stop: MTB +0x01 ← 0, +0x0E ← 0.** Until then the buffer is written continuously: reads change from one
   read to the next and CPU writes do not stick. After the stop the data is frozen and CPU writes land again.
   The MMC mode reads `040e`.
7. Read buffer memory. With the inputs open at DC 1 MΩ 5 V/div and the DACs at mid-scale, each channel holds a
   flat level as signed bytes in D15..8:

   | ch1 | ch2 | ch3 | ch4 |
   |---|---|---|---|
   | −2 (`fe`) | 0 / −1 | 0 / −1 | +9 / +10 |

   The written region is words 0..about 160 from each channel base.

- **A real voltage, 0.49 V DC on CH1** (scratchpad `acqd.py`): one acquisition at ground coupling and one at DC
  per range, signal = DC − ground.
  - The CAL DAC (0x0300_0014) has to be at 0x7FFF first, as 6.7.0's default (`3c3e2`). Otherwise the ground
    level (`VCAL_A`) is arbitrary and saturates the sensitive ranges.
  - Result in ADC counts per division:

    | Range | 1 V | 0.5 V | 0.2 V | 0.1 V (attenuator out) | 50 mV |
    |---|---|---|---|---|---|
    | signal (counts) | 2.2 | 4.4 | 10.6 | 18.1 | 41.3 |
    | counts/div | 4.4 | 4.5 | 4.3 | 3.7 | 4.2 |

  - The response is linear and positive, and the ranges scale correctly. The overall gain is low (about 4 counts/div
    where an 8-bit, 8-division screen implies about 25–32): the gain DACs are still at mid-scale, uncalibrated
    (autocal, §4 #21).
- **CH1 gain DAC sweep** (0x0300_0000, 50 mV/div, the same 0.49 V; scratchpad `gainsweep.py`):

  | gain DAC | 0000 | 2000 | 4000 | 6000 | 7fff | 9fff | bfff | dfff | ffff |
  |---|---|---|---|---|---|---|---|---|---|
  | counts/div | 1.84 | 1.59 | 2.09 | 2.74 | 3.50 | 4.80 | 5.95 | 6.78 | 7.62 |

  - The gain rises with the DAC from 0x2000 upwards.
  - 6.7.0's autocal works with 0.04 div/count (`ab7cc`), i.e. **25 counts/div**, which the DAC alone does not
    reach here. At 50 mV/div, 0.49 V is also 9.8 divisions, past the screen, so the amplifier may clip.
  - **Resolved by the square wave below:** the gain is right at mid-scale; the 0.49 V source did not hold its
    voltage into 1 MΩ.
- **A 3 V p-p, 1 kHz square from another scope's calibrator on CH1** (1 V/div DC, `acq`, first 160 samples):
  - **Fine divider 1999 → 20 µs/sample:** 25 samples high, 25 low, period 50 samples = **1.000 ms**. So the
    sample period is 10 ns × (FD + 1), and the time base works.
  - **Levels −4 and +68:** 72 counts for 3 divisions = **24 counts/div**, against the 25 of 6.7.0's autocal,
    with all DACs at mid-scale. The −4 is the uncalibrated zero. The edges show one intermediate sample.
  - **FD 19 (200 ns):** a flat +68, since the record covers 25.6 µs.
  - **FD 199 (2 µs):** two transitions 21 samples apart, which cannot be 1 kHz in time order. The buffer is
    circular and the readout starts at an arbitrary point; the record start (trigger position) lives in the
    MTB411, which still reads `ff` [open].
- **Looking for the record start without the MTB411** (scratchpad `seam.py`; the 1 kHz square at 20 µs/sample,
  where the seam shows as a break in the 25-sample edge spacing):
  - **The 0x0310_0000 window (MNX401, 6.7.0's "MMC413") holds no write pointer.** It repeats every 16 bytes: +0 mode/status (`041e` acquiring,
    `040e` stopped, still `041e` for a few ms after the MTB stop), +4 and +0xA count acquisitions (n, n+1), +0xC
    is a fast counter that wraps at about 0x0C.
  - **The seam moves:** around samples 1–9, 141–145, 1–28, 115–150, 143–160, 139–149, none, 131–160. With the
    post-trigger count at 0 (`2be4a` writes +0x10 ← 0) the seam is the trigger point, which only the MTB411 can
    report.
  - **The ring length is (MTB +0x04 + 1) × 16 words** (markers every 16 words before arming: the first surviving
    one sits at 80, 160 and 336 for +0x04 = 4, 9 and 20).
- **So the MTB411 works except for reads:** +0x04 (record length), +0x28 (sample period), +0x01 (arm/stop),
  +0x0C (forced trigger) and INT (`_ITMB`) all act as 6.7.0 expects. Only its read data never reaches the bus.
  **Solved:** PERSIL acknowledges from `_BWT1` before the MTB411's data is out; the firmware reads it late
  (docs/16 §3.3a, `mtb`).
- **The record position, from the MTB411 [measured 2026-11-15]** (scratchpad `seam3.py`, `seam4.py`,
  `stopdelay.py`, `acqcheck.py`; the 1 kHz square on CH1):
  - 6.7.0 reads the MTB after an acquisition in `2b028` ("TBData"): it waits for ST bit 0 = 0, then reads
    **EA** +0x0A (16-bit; the "Large EA" check compares it with the record length), IT +0x0C (16), RT +0x14 (32),
    TS +0x1A (16) / +0x1C (32).
  - **EA is the write pointer in 16-word blocks.** It counts 0..(+0x04) while armed, every 16 samples, and keeps
    counting after the forced trigger: with +0x10 = 0 the acquisition does not end by itself; our stop ends it.
    +0x08/09 reads (+0x04) − EA. IT and RT stay 0 with a forced trigger; TS (+0x1C) runs freely.
  - **The seam is in block EA:** the newest sample is at word EA × 16 + 0, 8 or 16 (44 acquisitions with random
    timing), and at 50–100 µs/sample up to about 8 words more. So the **128 words ending at EA × 16** (6.7.0's
    128-point record, ring − 32) never cross it; 144 sometimes do at slow rates. `m93xx_acq_read()`.
  - **ST (+0x01):** idle `0a`, armed `8a` then `ee`, after the force `ec` (bit 1 cleared), stopped `0a`.
  - **`_ITMB` goes low as soon as the MTB411 is armed** (RMIE on), so it does not mark the end of a forced
    acquisition. (The earlier "low after 10–11 ms" was probably the 10 ms arm-to-force wait [inferred].)
  - **Timing that matters:**
    - arm to force ≥ one ring pass (160 samples), or the older part of the ring holds the previous acquisition;
    - stop to readout ≥ about 4 sample periods: right after the stop the buffer reads in 4-word repeats
      (0–20 µs: 4/10 records good, ≥ 100 µs: 10/10, at 20 µs/sample). The firmware waits 8.
  - `acq` (adaptertest) now does this and reads the record in time order; `tb <fd>` sets the sample period.
    80/80 records in order at 20, 50, 100 µs and 10 µs/sample.
- The MMC word at +0x0C counts on its own (it reset to 1 after the stop).
- The earlier "CPU writes fill a 4-word group in both halves" was seen with the acquisition hardware idle and is
  probably its write path (4 samples per PSRAM cycle) [inferred].

**Edge trigger on a channel [measured 2026-11-15]** (CH1, the 3 V 1 kHz square at 1 V/div DC, 20 µs/sample;
`m93xx_trig_edge()`, `trig`, `acqt`):
- **Words, as 6.7.0 builds them (`3c7c4`, `3cb10`):**
  - FE bit 4 (pick-off to comparator 2 = path A) on the source channel only;
  - device 8 path A byte = 0x80 (CAL40) | coupling code << 3 | 0x04 (channel) | slope. The coupling code comes
    from ROM 0xEFE34 by `TRIG_COUPLING` (0 DC, 1 AC, 2 LFREJ, 3 HFREJ, 4 HF; strings at 0x0D7290):
    `01 03 05 04 03`, or `08 0a 0c 04 03` with the bandwidth limit. Slope: **0x02 = rising, 0x01 = falling**
    (measured: the record ends after a rising edge with `8E`), swapped when the channel's range has FE bit 6
    (`_ADINV`, `3c348`); HF sets both;
  - device 10 = **`00fb`** (ROM 0xF0070[edge] `eb` \| 0x10, no EXT relays). **Without it no trigger is seen**;
  - threshold A at 0x0300_0012.
- **Threshold scale:** CH1 1 V DC `8E00` triggers for codes 0x7100..0x8100, i.e. the signal's −6..67 counts.
  **A higher code is a lower level**, about 56 codes per count (moving the offset DAC by ±0x400 shifts the
  signal by ±30 counts and the window by ∓0x800), 0 V near 0x7FB0. 6.7.0 converts with autocal tables
  (`a99b0` → `a752a`). **Calibrated since 2026-11-16: about 70 codes per count** (below).
- **The MTB411 set-up that a real trigger needs:**
  - **PE (+0x02) small.** A trigger is accepted only once PE + 1 blocks are written (ST bit 4, `ee` → `fe`).
    The idle value 0xFFFF (65,536 blocks) blocks every trigger. PE = 9 = the whole ring, so the record is
    complete without a timed wait.
  - **RMIE off.** `_ITMB` is then the MTB411's INT: it goes low when the acquisition ends after the trigger.
    With RMIE on, the roll flip-flop A431 pulls it low as soon as the MTB is armed (9374 docs: `_ITMB` = MTB INT
    OR roll flip-flop).
  - ST after a real trigger: `92`; EA stops counting; IT (+0x0C) is non-zero.
- **The trigger position:** after a real trigger, **RT (+0x14) counts 10 ns ticks from the trigger to the
  end**, and **PO (+0x10) adds 16 samples per block**. In the 128 words ending at EA × 16, the trigger is at
  **128 − 5.25 − 16 × PO − RT / (FD + 1)** (the 5.25 measured at 10–100 µs/sample, PO 0–6). `acqt` against the
  edge in the record: 119.6/119.5, 63.6/63.5, 15.6/15.5 (PO 0, 3, 6), falling 64.5/64.5.
- **Record length:** `rec <points>` writes MTB +0x04 = points / 16 + 1 (ring = points + 32 words). At 1 µs/sample,
  1008 points, PO 31 (`tb 99`, `rec 1008`, `trig 1 pos 7900`, `acqt 31`): one full period of the 1 kHz square,
  rising edge at 499 µs where `acqt` reports the trigger (498.6), falling at 998 µs.
- **The forced trigger (+0x0C ← 1) does not end an acquisition**, with or without a trigger source, PO or
  RMIE: it only clears ST bit 1. So 6.7.0's force path relies on its stop, as `acq` does.

**Trigger threshold calibration [measured 2026-11-16]** (`m93xx_tcal_run()`, `tcal`; `trig <ch> pos|neg 12c` takes the
level in ADC counts):
- **6.7.0 [read]:** `b5d90` (in the power-on autocal) runs `a9de2` → `a8444` once per input (EXT, then the channels).
  - Per channel: the cal FE word | 0x18 (both pick-offs), the stimulus `a91d4` at ±3 div, then for each of 4 curves
    (`fd094` = coupling codes 1, 8, 4, 2: DC, DC+BWL, HFREJ, ?; settle `fd098` = 0, 0, 13, 32000) and each path (A,
    B) the search `a7022` → `a7222`.
  - `a7022` writes the path A/B byte (coupling, channel bit, slope 2 on class 0) and device 10 = ROM 0xFD058[path]
    (`00fb` A, `00fc` B).
  - `a7222` is a successive approximation on the threshold DAC (step halves, stop at ≤ 0x100), then 0x40 steps up
    and down. The comparator is read as **serial device 13** (0x0140_6000, `_MSTAT`), 3 reads per code. It returns
    two codes (switch up, switch down).
  - The tables (`DAT_0043c63e`, [input][path][curve][3 floats]) hold per curve the level at code 0 for each
    direction and div/code. Without calibration (`a8cdc`) they come from the DAC's nominal volts.
  - Per channel the DAC addresses on class 0 are 0x0300_0012 (A) and 0x0300_0010 (B) (`3adae`, `DAT_00418a4e`);
    `a93da` writes every DAC at **address + 0x40** during calibration.
- **Device 13 reads 0 on this 9304** for every threshold, with or without the MTB armed (`bit 1406000`). Not
  understood. **The trigger itself is the detector instead:**
  - threshold far on the quiet side (0 for a rising edge, 0xFFFF for a falling one), arm, threshold to the code
    under test, then `_ITMB` low within 20 ms = it crossed;
  - **the DACs need about 20 ms** (S&H): without the wait the result is random; with it, 4/4 clean at every code;
  - a binary search over 16 bits per edge; the offset DAC at ground coupling as the stimulus (5 levels about 30
    counts apart, the ADC mean of a forced acquisition at each); one least-squares slope for both edges.
- **Result, CH1 at 1 V/div:** a straight line, **about −70 codes per count**, rising switch point 0x81D0..0x8270 at
  0 counts, **hysteresis 9 counts** (about 620 codes). The line is the same at 1, 2 and 5 V/div within 0.5 count:
  the pick-off sits after the gain.
- **Inverting ranges (FE bit 6: 2, 5, 10, 200 mV/div):** the comparator sees the signal negated, as the slope swap
  of `3c348` implies. The mirrored line was 8 counts off at 200 mV/div, so `tcal` also calibrates at 200 mV/div:
  +69.5 codes per count, hysteresis 7 counts.
- **All four channels (`tcal all`, 46 s):** slopes −69.9 … −71.1 (normal) and +69.1 … +69.9 (inverting),
  hysteresis 9.0 and 6.8 counts, **zero points 30 counts apart** (CH3 rising at 31185, CH1 at 33252): a per-channel
  calibration is needed.
- **Checks:**
  - **The 1 kHz square (3 V) on CH1, DC:** the trigger fires for rising levels from 4.5 to 67.5 counts
    (expected low plateau + hysteresis = 4.2 to the high plateau 67.3) and falling from −4.5 to 58.5 (expected −4.9
    to 58.2). At 2 V/div within 1 count.
  - **At 200 mV/div the same square is 15 divisions, and the window is 7 counts low.** The moving-signal check
    below is right there, so this is the overdriven front end, not the line.
  - **Moving signal** (ground coupling; the threshold fixed at a calibrated level, the offset DAC moved through
    it): the trigger fires within ±1 count of the level on both lines (1 V/div: 0 … −0.8; 200 mV/div: −1.1 …
    +0.1).
- Not done: the curves for AC, LFREJ, HFREJ and the bandwidth limit (6.7.0 has 4), path B, EXT, and the dependence
  on the vertical offset and gain calibration (6.7.0 adds the channel's offset correction in `a99b0`).

**Part 8, vertical calibration [measured 2026-11-16]** (`m93xx_vcal_run()`, `m93xx_vert_set()`, `vcal`):
- **6.7.0 [read]:** the power-on autocal `a9e54` per channel and range: the cal FE word `a6444` = the range at ground
  coupling (`3d380(range, 2) & ~0x8000`, input relay off), then `a7f0a` (gain curve: the gain DAC at the 10 codes of
  ROM 0xFCF3C, FFDC…2198, with the stimulus `a91d4`), `a7b5c` and `a7ff6` (offsets). Every DAC write goes to the
  address + 0x40 (`a93da`).
- **The stimulus is VCAL:** the CAL DAC (0x0300_0014) reaches the amplifier input at ground coupling, through a 1/4
  tap, or 1/40 with CAL40 (trigger word bit 15). `a91d4` takes the 1/40 tap below 225 mV (and writes 10× the code
  offset). Its volts come from a per-model block that `b5fee` copies from ROM (class 0: 0xFF14C, 32 bytes, pointer
  `DAT_0044051a`; the I²C calibration EEPROM replaces it with option 0x2000):
  - +0..+0xB: three (code, mV) pairs for VCAL: **0xE666 = −2000 mV, 0x7FFF = 0, 0x1999 = +2000 mV** (13.107 codes/mV);
  - +0xC..+0x1B: two (code, mV) pairs each for the trigger's default lines (`a8cdc`: 0xA960 = −400, 0x58B0 = +400;
    0xA750 = −400, 0x56A0 = +400); +0x1C 10000, +0x1E 1900 (EXT scale [inferred]).
- **Survey (CH2, gain DAC at mid, VCAL ±1.5 div):** VCAL acts as the input voltage on every range, the two taps agree
  within 3 %. Counts/div at mid: 24.4–28 on most ranges, **33.8 at 500 mV**, and **5 V/div 64.8: its FE word is the
  2 V word (ROM 0xF00BE[19] = [20] = 0x0180)**, so the gain DAC makes the ÷2.5.
- **The procedure** (per channel and range, ground coupling, 200 ns/sample, each DAC write then 20 ms):
  1. zero with the gain at mid: offset DAC searched (secant) for an ADC mean of 0 at VCAL 0;
  2. gain: VCAL ±1.5 div (at most ±2.4 V), the gain DAC searched (secant, 0x2198…0xFFDC) for **25.0 counts/div**
     (6.7.0's 0.04 div/count, `ab7cc`), within 0.05 (else the best within 0.5 %);
  3. zero again, then the offset scale over ±2 div (a probe step of about 8 counts gave a scale 10 % off).
  - **2, 5, 10 and 20 mV/div: records of 100 ms (781 µs/sample).** The noise there is mostly mains hum: the mean
    of a 25.6 µs record wanders by ±1 count at 2 mV/div from one acquisition to the next, while the offset settles
    in under 5 ms. 100 ms is 5 periods at 50 Hz and 6 at 60 Hz. (Averaging 8 fast records did not help.)
  - **The other ranges: each gain point is the mean of 4 records at offsets a quarter count apart (dither).** At
    5 V/div the signal has no noise at all: every sample of a record is equal, a mean moves in whole counts, and the
    ±12-count stimulus then gives 4 % steps. The offset scale does not depend on the gain, so the step is known.
  - **5 V/div sits at the knee of the gain DAC** (CH1: 22.9 counts/div at 0x2000, 23.9 at 0x2400, 24.4 at 0x2800,
    28.0 at 0x3000, 35.4 at 0x4000, 63 at 0x7FFF). The search keeps the target bracketed and bisects when a secant
    step leaves the bracket; the lower limit is 0x2000 (6.7.0's table ends at 0x2198, which one channel needed to
    pass).
- **Result (`vcal all`, 4 channels × 11 ranges, 95 s):** all reach 25.0 ± 0.1 counts/div. **Two runs agree** within
  0.4 % in gain on most ranges, 0.6 % at 2 mV/div, 1 % in code at 5 V/div (on the flat part of the curve), and within
  a few offset codes in zero (12 at 5 V/div, 0.07 count). Gain DAC for 25 counts/div:
  0x6833…0x8563 on most ranges, 0x55DC…0x5AA1 at 500 mV, **0x22FB…0x286B at 5 V**. Zero at mid-scale: −11 … +15
  counts. Offset scale: about 165 codes/div at 10 and 200 mV, 335 at 2 and 20 mV, 830 at 5 and 50 mV, 820–890 at
  1 V, 1650–1780 at 100 mV and 2 V, 4000–4300 at 5 V (the offset ÷10 divider, FE bit 2, at 2 and 5 mV).
- **Checks with the 3 V 1 kHz square on CH1 (DC):** 1 V/div 0 / 74–75 counts (75 expected), 2 V/div 0 / 37 (37.5),
  5 V/div 0 / 15 (15); with offsets: 1 V/div +1.5 div 37 / 111 (37.5 / 112.5), −1 div −25 / 49, 500 mV/div −2 div
  −50 / 97 (−50 / 98 for 2.96 V), 2 V/div +2 div 51 / 88 (50 / 87.5).
- **The trigger levels in counts stay right at every gain:** the moving-signal check (part 5) at 5 V/div, gain DAC
  0x247F, fires within 1 count of the level, as at 1 V/div and 200 mV/div. So the comparator pick-off sits after the
  gain DAC, and one threshold line per channel (and sign) serves every range. `tcal` now runs on the calibrated
  1 V/div and 200 mV/div.
- **Saved on the µSD card:** `cal save` writes `/sd/cal93.bin` (668 bytes: "C93", version, both tables, a 32-bit sum;
  `m93xx_cal_pack()`), `init9304` loads it, `cal` shows it. Checked across a reboot: 1 V/div 0 / 74 counts, 5 V/div
  0 / 15–16, the trigger at +37 counts on both slopes.
- **Hysteresis against small signals:** at 5 V/div the 3 V square is 15 counts and the trigger never fires at +8 or
  +18 counts: a rising trigger re-arms only 9 counts below its level (0.36 div), and the low level is 0. Correct for
  the comparator; small signals need a more sensitive range (6.7.0's noise reject and HF modes [open]).
- **The digitizer interleave needs no correction [measured 2026-11-16]:** per-phase means by memory position mod 16
  (6 records of 1008 samples, all 4 channels, 10 ns and 200 ns/sample, ground and VCAL +1.5 div): every phase within
  0.05 count of the mean at ground and within 0.2 count (0.5 %) at 37.5 counts.
- Not done: VCAL's own accuracy (the ROM default table, no factory EEPROM on this 9304), the temperature re-check
  (6.7.0 every 600 s), the variable gain between ranges, and the 50 Ω and AC paths (the calibration runs at ground
  coupling only).

## 7. Open

- Hard option 0x2000 on this 9304: is the PCD8584 (A51) fitted? Its reads are silent while writes are
  acknowledged.
- The duration of one `FUN_3070` count.
- The autocal internals (§4 #21) and the FE/trigger frame bit maps.
- Why serial device 13 (`_MSTAT`) reads 0. The threshold curves for the other trigger couplings. Path B, EXT/EXT10,
  TV and the MST412 qualified modes; IT (+0x0C, the interpolator) for sub-sample trigger time.
