# 01 — Hardware register access layer and acquisition-board register map

Scope: how the LC584 firmware (PPC603e, image at 0x40000) talks to the acquisition hardware at the
bus level: register classes, the bit-serial protocol, the complete register map of the serial window
0x3440_0000–0x3441_FFFF and the parallel window 0x2300_0000–0x234B_FFFF / 0x2800_0000, related
CPU-board addresses (0x3420, 0x3460, 0x3470, 0x3480), interrupts and bridge requirements.

Function addresses are main-image addresses (Ghidra `FUN_xxxxxxxx`). Helper scripts and raw notes:
`scratch/regs/` (`fn.sh`, `dis.py` capstone disassembler for code Ghidra did not disassemble,
`ctors.py`, `getters.py`, `lis_scan*.py`, `partA_notes.txt`, `partB_notes.txt`).
Confidence: **high** = read directly from code; **med** = inferred from names/strings plus code;
**low/guess** = hypothesis. Chip/strobe names come from docs/06_hardware_interface.md and the LC684
manual (Chapter 4).

## 1. Summary

* The acquisition board is reached in **two completely different ways**:
  1. **Bit-serial interface** (window 0x3440_0000–0x3441_FFFF, plus CPU-board serial devices at
     0x3440_C000–0x3440_F000). *Every* "Ser_*" / DAC / relay / gain / switchyard / ADC-config register
     is written or read **one bit per bus access** (bit = D7 of a byte access) by a single engine,
     `FUN_00192b50` (proposed name `ser_shift`). No register in this window is accessed as a parallel byte/word (the only non-clocked accesses are single `lbz` level samples of the read mux, class `faa48`).
  2. **Parallel 8/16-bit bus** (window 0x2300_0000–0x234B_FFFF, MTC428-decoded chip selects:
     MST429A, MTB411A, MCG426, MNX427, HMM436 acquisition memory, PCD8584 I2C, buffer-memory DRAM
     at 0x2800_0000). Accessed by plain `lbz/stb/lhz/sth` through register objects of the generic
     register library (classes `f9db4`, `f9ea4`, `fa07c`, `fa184`, `fa43c`, `fa520`, `fa604`, ...),
     whose addresses come from the address-table object built by `FUN_000bb55c` (`DAT_00305b24`).
* Registers are C++ objects of one generic library (0xF8404–0xFB0C8, string "MC_REG"), kept in a
  global name-sorted list (`DAT_0030ab80`), with a *request / manual / loaded* shadow-value scheme;
  hardware is only touched when the value to load differs from the last loaded value (write cache).
* `0x3480_0000` is **the CPU-board watchdog retrigger (TL7770)** — a dummy byte write that the serial
  engine issues before *every* serial bit (it doubles as a fixed bus-cycle delay). It is not an
  acquisition-board register.

## 2. The register class library (0x000F8404–0x000FB0C8)

Object layout (all classes, from `FUN_000f8e60` ctor and accessors 0xf9000–0xf9368):

| Offset | Meaning |
|---|---|
| +0x00 | `String*` name (e.g. "Ser_SDRAD", "4963HAD_int_offset_1") |
| +0x04 | vtable |
| +0x08 | width in bits (clamped to 32) |
| +0x0C | 32 − width (values are stored **left-justified**: value << (32−width)) |
| +0x10 | mask (−1 << (32−width)) |
| +0x14 | *request* value (`f92f4` set, `f8ff0/f8ff8` get/set raw) |
| +0x18 | *manual* (override) value (`f931c`/`f9334` set it and set +0x20=1) |
| +0x1C | *loaded* value = last value written to / read from hardware |
| +0x20 | manual-override active flag (`f94d0` clears it) |
| +0x24 | "has been loaded once" flag |
| +0x28/+0x2C | next/prev in global register list (head `DAT_0030ab80`, sorted by name, `f90c0`) |
| +0x30 | write regs: "always write" flag (printed as `*`); read regs: hardware address |
| +0x34.. | subclass data (hardware address for write regs, sub-address, etc.) |

Common vtable slots (byte offsets): +0x0C dtor, +0x10 get raw request, +0x14 set raw request,
+0x18 &request, +0x1C/+0x20 debug-print header/line ("Hardware register | request | manual |
loaded | address", `f9230`, `f9930`, `fa2f8`), +0x28 get address, +0x30 refresh (write: `f9774` ->
+0x38 -> +0x3C; read: `fa3d8` = loaded := hw_read()<<shift), +0x38 (read classes) **hardware read**,
+0x3C load(force) `f97e8`, +0x40 needs-update `f988c`, +0x44 (write classes) **hardware write**.

`f97e8` (load): value := manual if +0x20 else request; if value != loaded or force or first time:
call +0x2C (no-op `fb0c8`), loaded := value, call +0x44 (hw write). `f93e8`/`f94dc` iterate the whole
register list calling slot 0x30 on every register → "re-load all hardware registers" (used after
init/recall).

### 2.1 Write-register classes (base `f96c0`, vtable 0xfb1e4)

| Ctor | vtable | width | hw write (+0x44) | Access |
|---|---|---|---|---|
| `f9a58(obj, ser_base, width, name, always)` | fb22c | any | `f9b18`: `ser_shift(base,1,0x3A,&loaded,(width+7)&~7)` | **serial**, MSB first, left-justified, padded with 0 to a multiple of 8 bits |
| `f9b64(obj, ser_base, sub(0..7), name)` | fb274 | 8 | `f9c44`: 16 bits = [sub-address byte][value byte] | serial, 2 bytes |
| `f9c8c(obj, ser_base, sub(0..15), name)` | fb2bc | 8 | `f9d6c`: same 16-bit frame, sub 0..15 | serial |
| `f9db4(obj, addr, name)` | fb424 | 8 | `f9e90`: `stb (loaded>>24) -> addr` | parallel byte |
| `f9ea4(obj, addr, nbytes(1..4), name, always)` | fb304 | 8·n | `f9f78`: n × `stbu` to addr, addr+1, ... (MSB first) | parallel bytes |
| `f9fac(obj, addr, name)` | fb34c | 8 | `fa06c`: `stb` | parallel byte |
| `fa07c(obj, addr, nhalf(1..2), name, always)` | fb394 | 16·n | `fa150`: n × `sthu` to addr, addr+2 | parallel halfwords |
| `fa184(obj, addr, name)` | fb3dc | 16 | `fa244`: `sth` | parallel halfword |
| `fae6c(obj, bus, dev, width, name, always)` | fb6c4 | n | `faf3c`: `FUN_000e37e4(bus,dev,val)` = I2C write | I2C (PCD8584) |
| `ace28(obj, x, name, y)` | b1ce0 | 8 | (own) | used by MST429 owner `ad8e0` |

### 2.2 Read-register classes (base `fa254`, vtable 0xfb46c)

| Ctor | vtable | width | hw read (+0x38) | Access |
|---|---|---|---|---|
| `fa43c(obj, addr, name)` | fb4a8 | 8 | `fa514`: `lbz` | parallel byte |
| `fa520(obj, addr, name)` | fb4e4 | 16 | `fa5f8`: `lhz` | parallel halfword |
| `fa604(obj, addr, name)` | fb520 | 32 | `fa6d8`: `lwz` (bus sizer splits into 2×16) | parallel word |
| `fa6e4(obj, addr, name)` | fb55c | 32 | `fa7e8`: `lhz addr`<<16 + `lhz addr+2` | parallel 2×16 (no users) |
| `fa804` (abstract, addr at +0x30) | fb598 | – | – | serial-read base |
| `fa8c8(obj, ser_base, name)` | fb5d4 | 1 | `fa9fc`: `ser_shift(base,0,0x39,buf,8)`, returns bit 7 of first bit | **serial**, 8 clocks |
| `faa48(obj, addr, name)` | fb610 | 1 | `fab7c`: `lbz addr`, returns bit 7 | **single access** to the serial-read mux (no clock, no strobe) |
| `9ca84` (subclass of faa48) | 9daec | 1 | `fab7c` | as above (mst429_status_MSTTR) |
| `fab94(obj, ser_base, name)` | fb64c | 8 | `facc0`: `ser_shift(base,0,0x39,buf,8)` | **serial**, 8 bits MSB first ("Ser_*") |
| `fad00(obj, ser_base, name)` | fb688 | 16 | `fae2c`: `ser_shift(base,0,0x39,buf,16)` | serial, 16 bits |
| `faf7c(obj, bus, dev, name)` | fb70c | 8 | `fb044`: `FUN_000e386c(bus,dev)` = I2C read | I2C |

Note `faa48`/`fab7c` read the *byte at the device base address* (offset 0x000, not 0x100) and use
D7 — i.e. it samples the current level of the selected SDRA mux input without generating a clock.

## 3. The bit-serial engine `FUN_00192b50` (`ser_shift`)

Prototype (from code): `int ser_shift(u8 *dev_base, s8 dir, u32 flags, u8 *buf, int nbits)`.

Addresses touched (all **byte** accesses, `stb`/`lbz`; no `eieio`/`sync` — ordering relies on the
guarded/cache-inhibited mapping of the I/O space):

| Address | Access | Role (evidence: 0x192b50 listing) |
|---|---|---|
| `0x3480_0000` | `stb 0` | watchdog retrigger + delay, issued before **every** other access below |
| `dev_base + 0x100` | `stb data` (dir 1) / `lbz` (dir 0,2) | **one serial clock**: write = shift out D7, read = sample D7 (SDRA) |
| `dev_base + 0x000` | `stb data` (dir 2 only) | present data bit (D7) *without* clock, before the clocked read |
| `dev_base + 0x200` | `stb 0` | device strobe / select (`_STRA` with BA12..16 = device) |
| `0x3440_F000` | `stb 0` | "end of frame": strobe/select to the unused address 0xF (deselect all) |

`flags` bits: `0x01` strobe `dev+0x200` **before** the data; `0x02` strobe `dev+0x200` **after**
the data; `0x04` access `0x3440F000` before; `0x08` access `0x3440F000` after; `0x10` take the
serial-bus lock: mask interrupts with boot-monitor service `0x3A0(0x34)` (writes uPD71059 OCW1 at
0x3400_0001; returns −1 if the lock is already held, `DAT_0031c074`); `0x20` release the lock
(restore previous mask).

`dir`: 0 = read nbits, 1 = write nbits, 2 = exchange (write+read each bit), 3 = no data (strobes only).

Bit order: **MSB first** within each byte, bytes in buffer order (callers bit-reverse bytes where a device wants LSB first: the F9615 front-end frame `96604` reverses its last 3 bytes, and the AD9850 frame `ba070` is fully reversed). If nbits is not a multiple of 8
the last byte is partial: on write its **top** (nbits mod 8) bits are sent; on read the bits are
right-justified into the last byte. Per bit:

```
dir 1 (write):    stb 0,0x34800000 ; stb byte,dev+0x100 ; byte <<= 1
dir 0 (read):     stb 0,0x34800000 ; lbz r,dev+0x100 ; acc = acc<<1 | (r>>7)
dir 2 (exchange): stb 0,0x34800000 ; stb byte,dev+0x000 ; stb 0,0x34800000 ; lbz r,dev+0x100
```

Standard frames used by the register classes:

| flags | Used by | Sequence |
|---|---|---|
| `0x3A` = lock, post-strobe, post-end, unlock | all serial **write** registers (`f9b18`, `f9c44`, `f9d6c`, `94c5c`, `96604`, `9c078`, `accac`, `b689c`, LED `2ed47c`) | N × clocked data bits → strobe `dev+0x200` → `0x3440F000` |
| `0x39` = lock, pre-strobe, post-end, unlock | all serial **read** registers (`fa9fc`, `facc0`, `fae2c`, `d6b60`, `11eae0`, `10f1cc`) | strobe `dev+0x200` → N × clocked reads → `0x3440F000` |
| `0x13` then `0x29` | RTC 68HC68T1 at 0x3440C000 (`1dd1f0`, `1dd280`) | select, 8-bit command; then data bytes, end |
| `0x10`,`1`,...,`0x28` (dir 3 for strobes) | front-panel µC at 0x3440E000 (`12019c`, `120338`) | lock; select; per byte: wait handshake (0x3470_0000 bit 7), 8 bits; end+unlock |
| `0x11`, ..., `0x3440F000/0x29` | watchdog ADC (ADC0858) on 0x34417000, EOC on 0x34402000 (`11e918`, `11e9f8`, `11eae0`) | select, 4-bit mux command, (3 dummy bits), 32-bit data, end |
| `0x13`,`2`,`0x2A` | AD9850 NCO on 0x3441BC00 (`ba070`) | 1 bit with strobes before+after (enter serial mode), 8 bits, then 40-bit word LSB-first (bytes bit-reversed by `FUN_001f39c4`), strobe after = FQ_UD |

Interpretation (hypothesis, consistent with the schematic decode in docs/06 and with the RTC /
ADC0858 / front-panel transactions, which need a chip-select held for the whole frame): an access to
`dev+0x200` latches/asserts the device select (`_STRA` gated to the 74HCT138 output chosen by
BA12..BA16), and the access to `0x3440F000` (device 0xF = no output) terminates it. For a write
register the strobe therefore happens **after** all data bits have been clocked into the device's
shift register (latch-on-strobe, e.g. 74HC4094/595 or DAC LOAD), lasting from the `+0x200` access
to the `0x3440F000` access. For read devices (74HCT165 / MST429 status) the strobe precedes the
data (parallel load), and the data are clocked out through the 74HCT251 mux addressed by
BA12..BA15 of the `dev+0x100` read address. **Verify on hardware with a logic analyser on
_SCKA/SDWA/SDRA/_STRA/_SCBA.**

### 3.1 Cost per transaction (bus accesses on the 68k-style bus)

| Operation | Accesses |
|---|---|
| 8-bit serial write register | 2×8 + 2 + 2 = **20** byte accesses (half of them to 0x34800000) |
| 16-bit DAC frame (f9b64/f9c8c) | 2×16 + 4 = 36 |
| 24-bit DAC (accac, HAD_ext_*) | 52 |
| 80-bit word (9c078, b689c) | 164 |
| 8-bit serial read (Ser_*) | 2 + 2×8 + 2 = 20 |

Every access is a full asynchronous bus cycle (16 MHz bus clock, wait states / DSACK). At
~0.25–0.5 µs per cycle an 8-bit register costs ~5–10 µs and an 80-bit word ~40–80 µs. Interrupt
levels in mask 0x34 (bits 2,4,5) are blocked meanwhile; `FUN_0011e9f8` uses 0x36.

There are **no software delays inside a frame** other than the 0x34800000 dummy writes; the only
explicit waits are: ADC0858 EOC polling (`11eae0`: 400 × (delay `0x160(0x1e)` + 1-bit read of
0x34402000), "wa_watch_dog_adc_EOC: time out"), front-panel handshake polling (0x3470_0000 bit 7,
up to 160 / 1000 iterations), and the I2C PCD8584 status polling (`105cc0`, `105d30`).
Boot-monitor service `0x160(n)` busy-waits n×8 time-base ticks (`FUN_000026f4` in boot), which is used as microseconds (e.g. 10000 = 10 ms in `105f44`, 100000 = 100 ms in `b5394`).

## 4. Address map at the connector

The acquisition board sees the whole 32-bit address on BA0..BA31: BA0..16 on row B, BA17..25,
BA27, BA29..31 on row A, BA26 and BA28 on row C (docs/06). The firmware uses three acquisition-board
address families. In 68k numbering (BA0 = LSB) they differ in BA24..BA29:

| Firmware range | BA31..24 | Use | Access |
|---|---|---|---|
| 0x2300_0000–0x234B_FFFF | 0010 0011 | **parallel registers** (MTC428-decoded chip selects) | 8/16-bit `stb/sth/lbz/lhz`; `lwz` becomes 2×16-bit cycles via the MC68150 |
| 0x2800_0000–0x29FF_FFFF | 0010 1000 | **buffer memory** (SIMM DRAM), 0x2800_0000 + ch·0x80_0000, 4 MB per channel | 16-bit reads/writes |
| 0x3440_0000–0x3441_BFFF | 0011 0100 | **bit-serial devices**: each access = 1 bit. BA12..16 selects the device, BA8/BA9 the function (+0x000 / +0x100 / +0x200) | bytes only (D7 = data; on the 16-bit bus an even byte address is BD15) |

The CPU board itself also responds in 0x34xx_xxxx (UART/GPIB/floppy 0x3430, interrupt controller
0x3400/0x3410, Centronics 0x3450–0x3458, NVRAM 0x3460, control/status 0x3420/0x3470, watchdog 0x3480,
the CPU-board serial devices at 0x3440_C000–F000, and PCMCIA at 0x3800). **A replacement CPU must
implement all of these itself.** Only the 0x23/0x28 parallel windows and the serial lines
(_SCKA, SDWA, SDRA, _STRA, _SCBA together with BA12..16) go to the acquisition board.

## 5. Bit-serial register map (0x3440_0000–0x3441_FFFF)

The device base below is what the firmware passes to `ser_shift`. The chip/strobe names come from
the schematic decode in docs/06. "Frame" means the bits shifted per write, MSB first unless noted.
R = read through the 74HCT251 mux (SDRA); W = shifted on SDWA and latched by the strobe.

### 5.1 Read devices (status)

| Base | Firmware name(s) | Width / method | Owner (ctor) / users | Meaning (evidence) | Conf. |
|---|---|---|---|---|---|
| 0x3440_0000 | Ser_SDRAD, Ser_OVFEOR (8-bit serial, `fab94`); Ser_OVFEOR_fe9615<ch> (1-bit `lbz`, `faa48`); 1-bit serial "pending" read | 8 bits flags 0x39 / single `lbz` D7 / 1 bit | `8b998`, `9693c` (one object per channel, same address), `d6b60` | OVFEOR = OR of the front-end 50 Ω overload flags. `d6b60` (timer, every ~31 ms) reads 1 bit here and, if it is set, reads Ser_SDROV | high |
| 0x3440_1000 | Ser_OVHAMOR (8-bit); mst429_status_MSTVAL (1-bit serial, `fa8c8`) | 8 clocks, bit 7 | `8b998`, `ad8e0` | MST429A validation status (mux input 1) | high |
| 0x3440_2000 | Ser_WDOGINT | 8-bit (`fab94`) or 1 bit (`11eae0`) | `8b998`, `11eae0` | EOC/DO of the supervisor ADC (ADC0858): polled 401×, 30 µs apart; error "wa_watch_dog_adc_EOC: time out" | high |
| 0x3440_3000 | mst429_status_MSTTR | 1 bit, single `lbz` D7 (`9ca84`→`fab7c`) | `ad8e0` | MST429A trigger status (jumper S6500 picks MSTTR or MSTODDTR) | high |
| 0x3440_4000 | Ser_SDROV | 16 bits, flags 0x39 (`fad00`) | `d7074`, polled by `d6b60` | '165 overload word. Bit 15/13: probe events; bit 14: probe-I2C interrupt (error "TreatProbeWatchdogInterrupts: unexpected I2C interrupt", `d6c20`); bit 12: external-trigger overload; bits 8..11: channel A..D overload (`d6cdc`, table 0xd7222); bit 7: capability flag | high |
| 0x3440_5000 | Ser_SDRPS | 8 bits | `8c9bc` | board straps T1..T9. Bit 5: tester (4963) vs 9614-3; bit 6: 5 vs 10 | med |
| 0x3440_6000 | Ser_SDRPJ | 8 bits | `8c9bc`, `8b30c` | 10-position DIP switch: model/option code | med |

### 5.2 Write devices — acquisition board

| Base (strobe) | Firmware register(s) | Frame | Owner / hw write | Meaning | Conf. |
|---|---|---|---|---|---|
| 0x3441_0000 + ch·0x1000, ch 0..3 (_TRFE_A..D) | F9615 front end: TFE_overload<ch> (20 b), FE_ctrl<ch> (16 b), FE_output<ch> (4 b) | 40 bits: A15..A0, A16..A19, B0..B11, C0..C3, B12..B15 (the last 3 bytes are bit-reversed by `1f39c4`) | `9648c` (from `9693c`), ctors `95c04`/`95fac`/`96354`; frame `96604` | HFE444 channel controls (relays, gain, BWL — exact bits not decoded), dual 8-bit overload-threshold DAC (bits A8/A9 select, A17 = load pulse, `95afc`, `95cfc`), output select | high (frame) / med (meaning) |
| same | older front end (board type ≠ 2): FE_ctrl<ch> (20 b) + TFE_output<ch> (4 b) | 24 bits [out4][ctrl20] | `94b34`/`94e70`/`94cd8`, frame `94c5c` | as above | high |
| 0x3441_4000 (_TRFE_E) | TC_ctrl A..E (5 × 16 bit) | 80 bits | `b67dc`/`b61d4`, frame `b689c` | trigger (MTR/HTR420) control per source. Bit 10 LINON, 9 O2ON, 8 O1ON, 7:6 WINDHF, 5 O2NEG, 4 O1NEG, 3:0 coupling (dump `b630c`) | high |
| 0x3441_5000 (_TRTV_E) | trig_TV_Ext | 8 | `c8240` (`f9a58`) | TV / external trigger control (init sets bit 5, clears bit 4) | med |
| 0x3441_6000 (_TRSY) | HSY425 | 32 | `9b2a8` (`f9a58`) | switchyard routing; 11 path words, e.g. 0xFFFFE6E6 (table in `9b2a8`) | high |
| 0x3441_7000 (_TRPRG → _SCBA) | Ser_TRPRG (8-bit read obj); supervisor ADC commands | read/exchange (dir 2) and command frames | `8b998`, `10f1cc`, `11e918`, `11e9f8`, `11ec20`, `11f028` | ADC0858 supervisor ADC (probe power sense PRG_A..E/P, temperature): command 0xA0\|ch<<1, 0xE0, 0xD0; EOC on 0x3440_2000. Error "ProBus Probe Power Overload" (`11f12c`) | med |
| 0x3440_8000 + ch·0x1000 (_TRAD_A..D) | DI gain<ch> a/d/b/c, DI offset<ch> a/d/b/c (8 × 10 bit) | 80 bits (2 × 40, 10-bit fields MSB-first) | `9bea4` (`9bd70`), frame `9c078` | HAM435 per-sub-ADC gain/offset trims | high (frame) |
| 0x3441_8000 (_TRAD) | digitizerInSel | 8 | `c017c`/`c0624`, set by `c0258` | ADC input select: 0x66 = 4-channel; 0xAA/0x55/0x5A = 1/2-channel modes (matches manual Fig 4-9/4-10) | high |
| 0x3441_9000 (ch 0,1) / 0x3441_A000 (ch 2,3) (_TRAD_AB/_CD) | DI delay<ch> a..d | 16 bits [sub-address byte][value byte] | `9af28` (`f9b64`/`f9c44`); sub-address table 0x9b214 (ch0: 0..3, ch1: 4..7) | sub-ADC clock delays; two octal 8-bit DACs | high |
| 0x3441_B000 (_TRDAC_AB) | sub 1/5 FE gain A/B, 2/6 FE offset A/B, 3/7 TC trig level A/B, 4/8 TC vali level A/B | 24 bits [6 don't-care][4-bit sub][14-bit value] | DAC class `acbf4`/`acb30`→`ba504`, write `accac`; descriptors `9230c`/`92388`/`92404`/`92480` (table 0x308b50) | precision DAC + S&H array (manual "one precision DAC + circular memory"). Ranges ±4 (offset ±8) | high |
| 0x3441_B400 (_TRDAC_CD) | same for channels C/D | 24 | same | | high |
| 0x3441_B800 (_TRDAC_E) | 1 CAL out ampl, 2 DI cal signal, 3/4 TC trig/vali level E, 5..8 mst429 delay 0..3 | 24 | `8fc58`/`8fbcc`, `92824`/`92798`, `924fc`, `925e0`, `92564` (used by `ad8e0`) | CAL BNC amplitude, digitizer cal, ext-trigger levels, MST429 delays | high |
| 0x3441_BC00 (_TRCAL) | NCO_freq (AD9850 DDS; string "AD9850 NCO") | 1 bit (flags 0x13), 8 bits (flags 0x02), then 40 bits **LSB first** (flags 0x2A); the strobe acts as FQ_UD | `b9ec0`, `ba070`, word computed by `b9ddc` (2^32·f/fclk) | calibration-frequency synthesiser | high |
| 0x3440_8000 / 8800 / 8C00 / 9000 / 9400 / 9C00 / A000 | "4963 HAD/HAM …" tester registers (8-bit DACs with 4-bit sub-address, 14-bit DACs, DVM selection, HAM misc ctrls, delay CKDIV/MCK) | 16 / 24 / 8 | `8a144` (only when the 4963-32 tester is present, `8b998`) | production test fixture, not in a normal scope | high |

Write-register updates go through the shadow scheme: they are written only when the value changes.
DAC and front-end writes also add to a settle time (50 or 200 units, `cad64`) that is waited for
later (Part A notes).

### 5.3 CPU-board serial devices (same engine, not on the acquisition board)

| Base | Device | Functions | Notes |
|---|---|---|---|
| 0x3440_C000 | RTC 68HC68T1 (SRTC) | `1dd1f0` read, `1dd280` write: command byte (flags 0x13) + data (0x29 / 0x2B) | 128 Hz periodic IRQ (level 2, `1dd3e0`) reads status register 0x30 |
| 0x3440_D000 (+ key offsets 0x20..0xE0) | option GAL CLExxx (read) / front-panel LED (write, 1 bit) | `1d3754`/`1d37f0` (8 × 8-bit reads at 0x3440D000 + {90,30,A0,50,80,C0,20,E0}), `2ed47c` LED | software-option key |
| 0x3440_E000 | front-panel 68HC05 (_SFPR) | `12019c` read, `120338` write; byte handshake on 0x3470_0000 bit 7, timeouts 160 / 1000 polls | |
| 0x3440_F000 | "end of frame" pseudo-device | accessed by `ser_shift` flags 0x04/0x08 | device 0xF: no decoder output |

## 6. Parallel register map (0x2300_0000–0x234B_FFFF, 0x2800_0000)

Base addresses come from the address-table object `DAT_00305b24`, filled by `FUN_000bb55c`
(called from `8ae50`), and its getters `bb5dc`…`bb894`. There are no literal xrefs, so Ghidra's
I/O blocks miss them. Chip assignment is from register names and dump strings; MTC428 chip-select
names are from docs/06.

| Base | Chip / CS (guess where marked) | Registers (offset: name, width, R/W) | Owner / key functions | Conf. |
|---|---|---|---|---|
| 0x2300_0000 \| (0x8000>>ch) \| (0x800>>hmm) \| (mam<<5) | HMM436 / MAM424 acquisition-memory chips (64 MAMs) | +0 SA W16/R16, +2 MD W16/R16, +4 CS W / EA R16, +6 ED R16, +8 SR W / ST R8, +9 OA W / OA_IA R8, +C SG R16, +F TC W8/R8 | getter `bb76c`; `9f1b4`, `9de88`, `9e814`, `9fe7c` | addresses high, meanings low |
| 0x2301_F000 \| {0x300,0x200,0x100} \| (j<<5) | MAM broadcast ("mam wa a..d", probably write-all) | same layout | getter `bb818`; `9fb58`, `9ff48`; read by name in StopAcquisition (`b88e8`) | med |
| 0x2340_0000 (+ch·4, +0/+2/+0x10/+0x12) | ? (maybe _SWRG / _GDE) | getters `bb608`/`bb61c`/`bb634`/`bb64c`, no callers found | – | low |
| 0x2341_0000 + n·0x100 (S0 at +0, S1 at +2) | PCD8584 I2C controller (_SIIC); n selects the 74HC4351 channel (BA8..10): probes A..D, E, P, I, S | init `105f44`: S1=0x80, S0=0x55, S1=0xA0, S0=0x18; control 0xC5/C4/C3/C1/C0 (`105ef8`); polling `105cc0`/`105d30`; transactions `106008`/`106158`; EEPROMs read in `e3abc`, written in `e3c60` | `106704` (base from `bb89c` when board type `DAT_003a9f22`==0x0B; otherwise the initialised default in `DAT_0030b620` = 0x2308_0000) | med |
| 0x2342_0000 + 0x00..0x1F | MST429A smart trigger (_SMST) | byte registers. Board revision 'B' layout: qualifier N {pat_h, pat_l, lat, time, cond} at qbase+{0,0x10,8,0x18,4} (qbase 0,2,1,3); valcasc 0x1C, sync 0x1D, trigcasc 0x1E, MCLR 0x1F. Other layout: valcasc 07, trigcasc 0F, sync 17, MCLR 1F. All W8 | `ad8e0` (via `c1dd0`, getter `bb66c`), `ad040`, `ad174` (direct `stb` or deferred queue), preset `b0a14` | high |
| 0x2343_0000 | MTB411A time base / TDC (_SMTB) | 00 CD W8; 01 SS W8 (bit0 = start, `b3ca4`) / ST R8 (bit2 spun on in `c18a4`, bit3 `c1728`, bit4 = acquisition done → event 0x44 `c174c`, bit5 `b3ab4`); 02 PE, 04 MD, 06 MA W16 (two byte stores)/R16; 08 EDEACL strobe; 0A R16; 0C IT R16 / ITTEP strobe; 0E CLR strobe; 10 PO W32/R32; 14 RT R32 / RMIclr strobe; 18 CTS, 19 LTS strobes; 1A TShi R16; 1C TSlo R32; 20/24/30/34 T1..T4 W32/R32; 28 FD W32/R32; 2C DV W8 | `b27a4` (offset table 0xb4284, names 0x3098cc); `b3bc0`, `b3d60` | high (addresses) |
| 0x2344_0000 | MCG426 clock generator (_SMCG) | 00 SS W (1 = start, `a2848`) / ST R8 [7:5 signature, 4 S2EDGE, 3 ACQ, 2 RAMPSP, 1 TRIGD, 0 BUSY]; 01 CS W8/R8 [6 ENPDCK, 5:4 ENPP interleave, 3 ENMTB, 2 ENPHDET, 1 SEXTCK, 0 SEXTREF]; 02 FD W8/R8 sample-clock divider; 03 MC W (0 = clear, `a29cc`) / RT R8 | `a1f5c` (via `c0c90`), `a2a44`, `a2b08`, `a2b5c`, dump `a1414` | high |
| 0x2345_0000 | ? | getter `bb684`, no callers | – | low |
| 0x2346_0000 | CALOSC/BEEP control latch (maybe _SWRG) | W8 "cc_beep": [7:5 CAL BNC source (0 square, 1 25 ns pulse, 2 trig out, 3 gnd, 4 vcc, 5 test trig sync TB, 6 trig enable)] [4 CALOSC enable] [2 buzzer] [1 pulse (`90188`)] [0 POWERSD] | `8ffb8` (from `8b998`), `90188`..`90380`, dump `903c8` | high |
| 0x2348_0000 \| (0x8000>>ch); broadcast 0x2348_F000 | MNX427 min/max/histogram | 00 Mode, 02 Compute, 04 Format, 06 MnMx W8/R8; 08 Min, 0A Max, 0C First, 0E Last W16/R16; 14 Trans W8/R8; 16 MemAdr W8; 18 MemReg, 1C MemMem W32 (2× sth) | `aa648`, `ab85c`, `ac4f0` | high |
| 0x2349_0000 | MTC428 transfer controller (internal registers) | 00 mode W8/R8 (bits 5:4 transfer mode; R bit3 = ready); 01 hmm_addr; 02 fifo_stat; 03 RST_cmd (0x0F then 0x00); 04 scan_cntr W16 (14-bit count, a write starts the transfer) / R16 (bit15 busy); 06 rev_no R8 (major.minor); **07 signature 0x96**; 08 DRAM_add_inc; 09 MAM_status; 0C BUFF_add W32 (4 byte stores)/R32 | `b4b84`, `b5428`, `b5530`, `b52d8` (unbounded spin on `lwz 0x23490004`), `b51cc`, `b5614`, `b5394`; board detect `8b198` | high |
| 0x234A_0000 \| (0x8000>>ch); broadcast 0x234A_F000 | MDA430 (persistence map / min-max hybrid) | 00 Ctrl W16; 02 Status R16; 04 Mode W16; 06 Cmd W16; 08 AcqPoints W32/R32; 0E MapColSize W16; 10 PmapMaxPop R32; 14 PmapDataMSB R/W32; 18 PmapCol, 1A PmapRow W16; 1C ReadOutWindow R16; 1E MinMax W16/R16; 20 Identity R16 | `a6c98`, `a70d8`, `a7bf4`, `a6b14`/`a6be0`/`a6c3c` (sth) | high (addresses) |
| 0x234B_0000 | ? | getter `bb600`, no callers | – | low |
| 0x2800_0000 + ch·0x80_0000 | buffer memory (SIMM DRAM, 4 MB/ch from `bb5f8`) | 16-bit samples. Probed with boot service 0x180 (bus-error check) and a pattern test (`8f840`); top 128 KB used as scratch | `8f6d0`, `8f840`, `8fa40`, `a9284`, `a97fc` | high |

### 6.1 Acquisition data path (from Part B)

* **No DMA.** The CPU reads waveforms from buffer memory one 16-bit halfword at a time (`a97fc`,
  `a9284`).
* Acquisition memory → buffer memory transfers are done by the MTC428 (`a9170`):
  1. Program the HMM/MNX.
  2. Write `hmm_addr`.
  3. Set mode = 1.
  4. Write `scan_cntr` = N in chunks of up to 0x3FFF; each write starts a transfer.
  5. Busy-wait on bit 15 (`b52d8`, no software timeout).
  6. Set mode = 3.
  This runs with interrupts masked (0x3A0(0x36)).
* Start of acquisition (`c15f0`): 0x2343000E←0 (MTB CLR), 0x23440003←0 (MCG MC), 0x23430001 |= 1
  (MTB start), 0x23440000←1 (MCG start).
* Sequence / multi-segment mode reloads MST429 registers between segments as a burst of queued byte
  stores (`b0894`→`ae34c`→`b0824`→`9d404`). This is the most latency-critical path.

## 7. Other fixed addresses touched by the firmware (CPU board)

| Address | Access | Function(s) | Meaning |
|---|---|---|---|
| 0x3400_0000/01 | stb (boot monitor only) | boot `FUN_00000418`, `FUN_0000189c` | uPD71059 interrupt controller: OCW1 mask at +1; EOI = 0x60\|level at +0 |
| 0x3410_0000 | lbz (boot) | boot `FUN_00001918` | interrupt acknowledge / level (low 3 bits) |
| 0x3420_0000 | lbz | `7061c`, `1d92fc`, `2f7e40` | CPU-board status: bit3 + bits 7:4 display type, bit1 checked at boot (`2f7e40`) |
| 0x3470_0000 / 01 | stb / lbz | `2f7e40` (writes 0x40), `12019c`/`120338` (bit 7 = front-panel handshake), `12ad8c`, `276364` | CPU-board control latch (A16: Vpp, mapping, card type, FP handshake) / status (bit 5 = PCMCIA) |
| 0x3480_0000 | stb 0 | `192b50`, `18ea24`, `120890`/`121a04` (delay loops), `1e0124`/`baf4c`/`1d6054` (busy-wait loops), `fca2c` | TL7770 watchdog retrigger; also used as a fixed bus-cycle delay |
| 0x3460_0000/5000/7000 | various | `2f7cd4`, `2f7d18`, `27a57c`..`27a7f4`, `188ea0` | NVRAM (32 KB) split into partitions of 0x5000/0x2000/0x1000; checked with 0xAAAA/0x5555 patterns |

## 8. Interrupts

* External interrupt (vector 0x500, boot monitor): reads the level from 0x3410_0000 & 7, calls
  handler table 0x1B0A8[level] (boot RAM), then sends EOI (`0x34000000 = 0x60|level`).
  The main program installs handlers through boot service **0x1A0(level, handler)**
  (`FUN_000018d4` in boot):

| Level | Handler(s) | Installed by | Source |
|---|---|---|---|
| 1 | `b8448` → `b8bf0` (acquisition-done dispatch by mode; posts event 0x42 via `192e64`); alternate `b8478` for sequence mode | `b84c0` (acquisition arm) | **acquisition board** (end of acquisition) |
| 2 | `1dd3e0` | `1dd1bc` | RTC 128 Hz (reads RTC status over the serial bus) |
| 4 | `1214b0`, `122620` | `1213a4`, `122520` | GPIB (0x3430_00C0) |
| 5 / 0 | `122d94`/`122dc0`, `12447c`/`1244a8`, `1252e0` | `12312c`.., `12461c`.., `125230` | serial ports (0x3430_0080) |

  No handler is installed for level 6 (manual: "time base"). The MTB411 ST bit 4 "acquisition
  done" is **polled** (`c174c`). The LC684 manual assigns level 0 to the acquisition board; this
  firmware uses level 1 for it, so the CPU-board wiring differs — **verify**.
* Interrupt masking: boot service **0x3A0(mask)** writes the uPD71059 OCW1 (bit n = level n
  masked) and returns the previous mask. `ser_shift` masks 0x34 (levels 2, 4, 5), because the RTC
  ISR uses the serial bus. MTC transfers and the ADC0858 command path mask 0x36. 0xFE masks
  everything except level 0.
* `ser_shift` also keeps a software lock (`DAT_0031c074`). A nested call with flag 0x10 returns −1
  instead of corrupting a frame in progress.

## 9. Requirements for a USB3 ↔ bus bridge

1. **Two bus personalities.**
   * a) A 68030-style asynchronous 8/16-bit bus for 0x23xx_xxxx / 0x28xx_xxxx: _BAS/_BDS,
     _BUD/_BLD, BR_W, wait for _DSACK1/0, with a bus-error timeout (~153 wait states at 16 MHz,
     about 10 µs).
   * b) The bit-serial lines _SCKA/SDWA/SDRA/_STRA/_SCBA, driven together with BA12..BA16 (device
     select), which the CPU-board GALs SEVERE/SAVEUR used to generate.
   It is cheaper and faster to generate the serial waveforms **in the FPGA** (one command =
   "shift N bits to device D, strobe before/after"), instead of tunnelling one USB transaction per
   bit.
2. **Serial transaction primitives** to implement (from §3): write N bits then strobe (0x3A);
   strobe then read N bits (0x39); exchange; strobe-only; 40-bit LSB-first DDS load; 1-bit level
   sample without clock (`fab7c`). Typical frame sizes are 8, 16, 24, 32, 40 and 80 bits. A full
   front-panel change (gain/offset/trigger) is roughly 5–20 frames, hundreds of bus cycles, and
   several ms of settle time — not latency critical.
3. **Parallel accesses** are mostly single byte or halfword register writes. Bursts: MST429
   segment reload (≤32 byte stores), MAM/MNX/MDA setup per channel, and the MTC428 scan start plus
   busy-poll loop. The bridge needs (a) a write queue with ordered execution and (b)
   "poll until bit = x" primitives executed locally (for MTC busy bit 15 at 0x2349_0004, MTB ST bits
   at 0x2343_0001, MCG ST, I2C S1 PIN/BB), so that USB round-trips do not end up inside polling loops.
4. **Bulk data**: waveform readout is 16-bit reads from 0x2800_0000 + ch·8 MB (up to 4 MB per
   channel). The bridge must support **sequential 16-bit block reads with address
   auto-increment** at bus speed. This is the only high-bandwidth path; MTC428 fills buffer memory
   from the HMM436 on its own.
5. **Interrupts**: forward the acquisition-board interrupt line(s) (_ITMB, _INT4, possibly _FIN)
   as USB interrupt/event packets.
6. **Things the bridge or new CPU must provide itself** (CPU-board functions): RTC, NVRAM, front
   panel serial link (0x3440_E000 + handshake), option GAL/LED, watchdog, interrupt controller.
   The 0x3480_0000 accesses are not needed on the acquisition side, but the per-bit spacing they
   created (one extra bus cycle, about 0.3–0.5 µs) should be kept as a minimum _SCKA period
   until real device timing is measured.

## 10. Open questions

1. The exact electrical meaning of the `+0x000` / `+0x100` / `+0x200` offsets and of
   `0x3440F000` on _SCKA/_STRA/_SCBA. Is the select latched from `+0x200` until the F000 access,
   or is it a single pulse? Measure with a logic analyser on J6500 C6..C10 during e.g. a
   digitizerInSel write.
2. Why do the read-mux objects `faa48` (Ser_OVFEOR_fe9615, MSTTR) read at offset 0 while the
   others read at +0x100? Does a read at +0 sample SDRA without a clock?
3. The supervisor-ADC frames read data at 0x3441_7100 (mux select 7 per docs/06), not at the
   0x3440_2000 input. Confirm which mux input carries the ADC0858 DO.
4. I2C controller base: 0x2341_0000 (`bb89c`, used when board type 0x0B) vs the initialised
   default 0x2308_0000 (`DAT_0030b620`). Which one does the LC584 use?
5. Owners/meanings of 0x2340_0000, 0x2345_0000, 0x234B_0000 (getters without callers) and the
   chip-select names _SWRG/_GDE.
6. Interrupt source wiring: the acquisition IRQ is level 1 in this firmware, and there is no
   level-6 handler. How is the acquisition interrupt acknowledged/cleared (`b8bf0` path not
   traced)?
7. HFE444 FE_ctrl bit assignments (relays RL0..RL6, BWL, gain) are not decoded here (see the
   front-end analysis).
