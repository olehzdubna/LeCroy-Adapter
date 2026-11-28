# 09 — LeCroy 9374/M/L/TM service manual (1996) as a reference for the LC584

Source: the LeCroy 9374M/L/TM service manual PDF, not in this repository (445 scanned pages, no text layer,
read visually from 110–300 dpi renders; scratch images in `scratch/l9374/`).
References are given as **manual page / PDF page**. Page-number mapping: Section 4: 4-N = PDF 66+N.
Section 7 (start): 7-N = PDF 212+N (valid at least up to 7-103). Near the front panel the offset changes:
7-173 = PDF 374, 7-184 = PDF 385.

Confidence markers: **[read]** = legible on the scan; **[scan?]** = partly illegible, best reading;
**[inferred]** = derived from the wiring or the GAL input/output lists. The GAL equations are *not* in the
manual. Only the GAL names and their pin connections are given.

Cross-check with the 9374 68k firmware (coordinator, `extracted/9374/app_decompiled.c`): the firmware
uses serial device addresses 0x0140_1000…0x0141_B000, 0x0140_C000 (RTC), 0x0140_D000, 0x0140_E000
(front panel) and 0x0140_F000 (deselect), with data/strobe offsets +0x100/+0x200. The precision DAC is at
0x0300_0000–0x0300_001E. This is **the same serial layout as the LC584 0x3440_xxxx/0x3441_xxxx window;
only the top byte differs.**

---------------------------------------------------------------------------------------------------

## 1. Overview of the 9374 architecture (4-1…4-3 / PDF 67–69)

* Processor board **F9302-1-x**: 68EC030 + 68882 at 32 MHz, 4/8/16 MB DRAM, 1 MB flash (28F008SA),
  NVRAM 32 KB, MDS410 graphics gate array (48 MHz pixel clock), BT475 RAMDAC, **MNX401 min/max/histogram on
  the CPU board** (enabled by A31), PCMCIA, RTC 68HC68T1, option GAL. **[read]**
* "F9374-31 main board interface: **data bus 16 bits**, 32-bit address bus." Flash, memory card,
  graphics, NVRAM, RAMDAC, status/command registers: 8-bit buses. (4-2/PDF 68) **[read]**
* "The processor controls the digital and analog section with a **dual serial controller**": DAC
  registers, front panel (68HC05C4), RTC (68HC68T1), probe detection, software options (GAL), front-end
  control, trigger control (MTR408). (4-3/PDF 69) **[read]** The schematic shows what "dual" means:
  one serial channel **A** (acquisition board: `_SCKA`, SDWA, SDRA, `_STRA`, `_SCBA`) and one serial
  channel **D** (CPU-board devices: `_SCKD`, SDWD, SDRD, plus selects SRTC, `_SFPR`, `_SLED`).
* Interrupt levels quoted in the manual: RTC **5** (4-3), RS-232 (2661A) **2**, GPIB µPD7210 **3**
  (4-19), Centronics **2**, floppy **4**, internal printer **2** (4-19/4-20), PCMCIA hard disk **5** (4-20).
  The time-base interrupt level is not stated.
* Small-peripheral addresses (4-19/4-20, PDF 85/86): GPIB/RS-232 "0180 000–0180 00FF" (12-bit
  address bus), Centronics 0x0130_0180–01A0, floppy 0x0130_01C0–01C7, printer 0x0130_0140–0160,
  printer controller 0x0130_0100, PCMCIA HDD 0x0130_0800–0BFF. The firmware does access 0x0130_0806.
  The "0180 000" value does not fit the decode in §2.2 (possibly a manual typo) **[scan?]**.
* 6-19/PDF 193: **the serial number is stored in the battery-backed RTC memory**. When the CPU board
  is swapped, the option GAL A49 must be moved to the new board. This supports LC584 docs 01/07
  (serial number in RTC RAM).

## 2. F9302-1 CPU board: bus, decode, serial interface

### 2.1 Bus interface to the main board (7-9 / PDF 221, 7-4 / PDF 216, 7-5 / PDF 217)

| Function | Part | Inputs → outputs (pin-level, **[read]**) |
|---|---|---|
| Bus interface (registered GAL, clock `_HBCK`) | A10 **BUTANE-A** (schematic print "BUFANE-A") | `_FAS`, BR_W, `_SDRAM`, `_CFPC`, `_DSACK0`, `_DSACK1` → **PECK**, (pin 15 n.c./internal), **BCK**, **`_BCK`**, `_FSACK0`, `_FSACK1` (DSACK synchronised to the CPU), **`_BAS`**, **`_BDS`** (22 Ω series) |
| CPU-space decode | A17 **COPAIN-A** | FC0, FC1, BA17, BA30, BA31, `_FAS`, `_BOOT`, `_RESET`, `_DSOPER`, `_SDRAM` → `_CYRST`, **`_CCPU`** (→ J1 C21), `_CFPC` (FPU), `_AVEC` (autovector), NVBOT, MASEL, `_CIIN`, CMNX |
| Interrupt + wait counter (registered) | A35 **INTIME-B** | `_ITST`, `_IRTC`, `_INT4`, `_ITMB`, `_INT3`, `_INT2`, `_INT1`, `_BAS` → **`_BWT1..4`** (registered, 22 Ω, → J1 C18..C15), **`_BERR`**, `_IPL2..0` (direct to the 68EC030) |
| Byte-lane sizer | A59 **TRICOT-A** | BA0, BA1, BA31, SIZ0, SIZ1, `_FAS`, BR_W, `_SDRAM`, SDCOL, `_CAS` → `_CBACK`, **`_FIN`** (→ J1 B30), DRAM `_CUUD/_CUMD/_CLMD/_CLLD`, **`_BUD`**, **`_BLD`** |
| Peripheral selector | A34 **MAXIME-A** | BA1, BA19, BA23, BA24, `_SMC1`, `_SMC2`, `_EXEP`, `_BDS`, BR_W, EEP1 → ELW, SDW, `_CPUPER`, `_SDRAM`, `_SFEP0`, `_SFEP1`, `_SMCD`, `_ENDSA` |
| Local decode + local DSACK | A33 **MINIME-A** | BA20..BA24, `_BAS`, `_PSACK`, `_CPUPER`, **`_BWT1`, `_BWT3`** → `_SNVR`, `_ENDSA`, **`_DSACK0`**, SWFNT, **`_SLCP`**, `_SDIS`, `_SMNX` |

Clocks (7-5/PDF 217) **[read]**: Y2 is a programmable 16 MHz oscillator (EXO-3). FO1 → MC88916 SYNC.
FO2 → **CK4M** (the front-panel 68HC05 clock, 16 MHz ÷ 4). The MC88916 outputs Q0..Q3 = HBCKA, HBCKB,
**HBCKC** (→ J1 B31) and `_HBCK` (16 MHz). `_MCRST` comes from RST_OUT. **BCK/`_BCK` are registered outputs of
BUTANE** (clocked by `_HBCK`). On the main board, BCK feeds a 74HCT4040 whose Q0 is labelled **CK8M**
(7-53/PDF 265), so **BCK = 16 MHz** **[inferred from label]**. The CPU's `_BAS`/`_BDS` and BCK come out
of the same registered GAL, so they have a fixed phase relation to BCK.

**CK32K (J1 C12) = CLKOUT of the RTC 68HC68T1** (7-5/PDF 217) **[read]**. The 68HC68T1 clock output is
software-programmable (clock-control register). It therefore depends on RTC initialisation.

**LINE (J1 C11)** goes *into* the CPU board (100 pF to GND, to the MDS410 LINE input, sheet 7-6/PDF 218).
It is mains sync for the CRT field deflection (4-21) **[read]**.

Reset/watchdog (7-5/PDF 217): TL7770-5 dual supervisor A60 (LED CR7). Section 1 drives `_RESET`.
Section 2 involves `_CYRST` (COPAIN output, i.e. an address-decoded cycle), `_HALT` (via Q3) and `_WDOF`.
**[scan?]** The retrigger path is not fully traceable. It is an address-decoded strobe like the LC584's
0x3480_0000 write.

Interrupts: **the 9374 has no interrupt controller chip.** INTIME encodes `_INT1.._INT4`, `_IRTC`,
`_ITMB`, `_ITST` directly into `_IPL2..0`. IACK is autovectored (`_AVEC` from COPAIN), so the main board
never sees an acknowledge cycle. `_INT1..4` also go to the small-peripheral connector J5 pins 36–39.
`_INT4` is the **same net (37)** on J5 and on main-board J1 B27, i.e. a shared wired-OR line. Likely
mapping: `_INTn` → level n (consistent with GPIB = 3, RS-232 = 2, floppy = 4), `_IRTC` → 5,
`_ITMB` → 6 **[inferred]**.

### 2.2 Address decode (7-9 / PDF 221)

* A24 74F138: A0..2 = BA25..27, /E1 = BA28, /E2 = BA29, E3 = MASEL **[read]**. Outputs:

| Range | Select | Use |
|---|---|---|
| 0x0000_0000–0x01FF_FFFF | `_CPUPER` | CPU-board peripherals (serial, NVRAM, display, control/status…) |
| **0x0200_0000–0x03FF_FFFF** | **`_DSOPER`** | **main board (acquisition)**. Buffer memory 0x0200_0000 + ch·0x40_0000 (firmware); precision DAC 0x0300_0000 (4-8); firmware literals 0x0310_0000, 0x0320_0000, 0x0330_0000, 0x0370_0000 |
| 0x0400_0000 | `_DSPER` | DSP option (J7) |
| 0x0600_0000 / 0x0E00_0000 | `_SPAR1` / `_SPAR2` | spare |
| 0x0800_0000 / 0x0A00_0000 | `_SMC1` / `_SMC2` | memory card |
| 0x0C00_0000 | `_STEST` | test |
| BA28 = 1 (0x1000_0000…) | 138 disabled | DRAM (the firmware image runs at 0x1000_0000) |

* Inside `_CPUPER`: MINIME (BA20..24) produces `_SLCP`. A21 74F139 (A0 = BA20, A1 = BA21, EN = `_SLCP`)
  produces **`_SSER` (BA21:20 = 00)**, `_SCON` (01), `_SVID` (10), `_SPER` (11) **[read]**. With the
  firmware addresses this gives **0x0140_0000 → `_SSER`** and 0x0130_xxxx → `_SPER`. BA22 is therefore
  not part of `_SLCP`, which looks like BA24 = 1, BA23 = 0 **[inferred]**.
* The second half of A21 74F139 (A0 = BA0, A1 = BR_W, EN = `_SCON`) gives `_SCONF` (write, even byte),
  `_SCONM` (write, odd byte), `_STATF` (read, even), `_STATM` (read, odd) **[read]**. These are the
  "status/command registers for the memory card and front panel". The front-panel handshake
  `_CPFP`/`_FPRT` is latched from DD15/DD14 on `_SCONF` (SOLDAT, below), and `_FPCP` is read through
  `_STATF`. This corresponds to the LC584 0x3470_0000 control latch / status (bit 7 = FP handshake).
* **`_CCPU` (J1 C21)** comes from COPAIN (FC0/FC1, BA17, BA30/31, `_FAS`, `_DSOPER`, `_SDRAM`, `_BOOT`,
  `_RESET`). On the main board it is the **only qualifier of the main address decoder AVENUE-A** (with
  BA3, BA18..BA25) (7-52/PDF 264) **[read]**. It is therefore the "main-board window select" for
  0x0200_0000–0x03FF_FFFF data/program-space cycles (not CPU space) **[inferred]**. **Serial accesses do
  not assert `_CCPU`**: they are `_CPUPER` cycles, acknowledged on the CPU board by MINIME `_DSACK0`.

### 2.3 The serial interface ("dual serial controller") — gate level (7-9 / PDF 221)

There are three GALs and no discrete logic. Pins **[read]** (22 Ω series resistors on `_SCKA`, `_STRA`,
SCBA and `_SCKD`):

**A1 SERAIL-B** (BOM 7-21: "SERAIL-C"); 20-pin, combinational (pin 1 is an input, so not registered):

| Pin | In | Pin | Out |
|---|---|---|---|
| 1 | BA8 | 12 | **`_SCKA`** (→ J1 C7) |
| 2 | BA9 | 13 | `_SPS` (function unknown; BP net 12) |
| 3 | BA12 | 14 | **`_STRA`** (→ J1 C6) |
| 4 | BA13 | 15 | **SRTC** (RTC 68HC68T1 CE, *active high*) |
| 5 | `_FAS` (CPU address strobe) | 16 | **`_SLED`** (J4-16) |
| 6 | `_RESET` | 17 | **`_SFPR`** (J4-15, = 68HC05 /SS) |
| 7 | **`_BWT1`** (wait-state timing from INTIME) | 18 | **SCBA** (→ J1 C10) |
| 8 | `_SPER` | 19 | **`_SCKD`** (J4-10, RTC SCK) |
| 9 | `_SSER` | | |
| 11 | `_SANA` (from SOLDAT) | | |

**A7 SOLDAT-A**, 20-pin:

| Pin | In | Pin | Out |
|---|---|---|---|
| 1 | BA14 | 12 | **`_SANA`** ("serial address not acquisition", see below) |
| 2 | BA15 | 13 | **DD15** (bidirectional data bit) |
| 3 | BR_W | 14 | to R1 10 kΩ / C3 1 nF to GND (RC timing node, use unknown) |
| 4 | `_RESET` | 15 | BW_R (22 Ω) |
| 5 | `_SCONF` | 16 | **SDWD** |
| 6 | `_SSER` | 17 | **SDWA** (→ J1 C8) |
| 7 | **SDRA** (← J1 C9, 10 kΩ pull-up R125) | 18 | **`_CPFP`** (J4-3) |
| 8 | **SDRD** (← RTC MISO, FP MISO, option GAL) | 19 | **`_FPRT`** (J4-5, 10 kΩ pull-up) |
| 9 | `_BDS` | | |
| 11 | DD14 | | |

**A49 "CLEFFF" C16R6L** (PAL16R6, socketed option GAL, "SOFT ACCESS"): clock = `_SCKD`. Inputs `_SSER`,
BA13, BA12, BA7, BA6, BA5, BA4, BR_W. Output Y0 (19) = **SDRD** (15 kΩ pull-up), Y1 (12) tied to Y0.
/OE (pin 11) tied to VCC (registered outputs unused). This is the software-option key. The address bits
**BA4..BA7** match the LC584 option reads at 0x3440_D000 + {0x20…0xE0}.

**Checked 2026-11-27 against LeCroy's SERAIL-C/SOLDAT-A listings (docs/chips/93xx/cpu_card_pals.md §4).**
Items 1, 2, 3 (clock and strobe), 5 and 6 below are right. The corrections:
- the C/D/E selects are set by any access to their address, not by BA9;
- `_SCBA` also pulses at the start of every +0x200 strobe, not only on device F;
- the serial window is acknowledged at `_BWT3`, so a pulse lasts about 4 BCK;
- SOLDAT pin 14 times the `_FPRT` panel-reset pulse (0x0110_0000 bit 6).

What this wiring implies **[inferred]** (the equations are not printed, but SOLDAT has no BA8/BA9 inputs
and SERAIL has them):

1. **Device class.** `_SANA` = BA15·BA14 within `_SSER`. Device nibbles 0xC..0xF are CPU-board devices
   (channel D). Nibbles 0x0..0xB go to the acquisition board (channel A). BA16 is not used here, so
   0x0141_Cxxx..Fxxx alias the local devices.
2. **Data path (SOLDAT, offset-independent).** On every *write* to `_SSER` (BR_W = 0, during `_BDS`),
   **DD15 = D7 of the even byte** is latched onto SDWA (channel A) or SDWD (channel D). On every *read*,
   SOLDAT drives DD15 from SDRA or SDRD. SOLDAT does not look at BA8/BA9, so this happens at
   **+0x000, +0x100 and +0x200 alike**. This explains the firmware's exchange mode: write at +0x000
   presents the bit without a clock, and the following read at +0x100 clocks it. It also explains why a
   plain read at +0x000 returns the current SDRA level without a clock (LC584 doc 01 §10 Q2).
3. **Clock and strobe (SERAIL).** **+0x100 (BA8)** generates one `_SCKA` pulse (channel A) or `_SCKD`
   (channel D). **+0x200 (BA9)** generates `_STRA` (channel A). On the acquisition board `_STRA` is gated
   with BA12..BA16 by 74HCT138s into the device strobes. For channel D, BA9 sets the latched selects
   SRTC / `_SLED` / `_SFPR` (BA12, BA13 pick C/D/E), which a GAL can hold by feedback.
4. **End of frame.** An access to device **F** (BA12..15 = 1111 → 0x0140_F000) generates **SCBA**,
   and SERAIL drops the latched local selects. On the main board, `_SCBA` is the **reset input of an SR
   latch** whose set input is `_TRPRG` (device 7 strobe, 0x0141_7000) and whose output is the ADC0858
   watchdog-ADC /CS (7-51/PDF 263, 74HCT00 A13, cross-coupled NANDs) **[read]**. So **SCBA = "serial
   chip-deselect, bus A"**: a pulse on the 0x…F000 access that ends frames needing a chip select held for
   the whole frame. This matches the firmware's ADC0858 sequence (strobe 0x…7000 first, data, then
   0x…F000).
5. **Timing.** SERAIL is combinational on `_FAS` (the raw 68030 AS) and **`_BWT1`**. `_BWT1..4` are
   registered INTIME outputs clocked by a 16 MHz bus clock **[scan?]** while `_BAS` is asserted, i.e. a
   wait-state counter (or delayed-AS taps). The serial pulse is therefore a fixed number of 62.5 ns
   clocks inside the bus cycle. The cycle is ended by MINIME's `_DSACK0` (8-bit port), whose inputs
   include `_BWT1` and `_BWT3`, so the cycle lasts about 3–6 BCK periods (≈0.2–0.4 µs) **[inferred]**.
   Exact edge positions must still be measured. What the receivers need **[read from the receivers]**:
   all acquisition shift registers (74HC594, DAC8800, front end, trigger) **shift on the rising (trailing)
   edge of `_SCKA`**. The status 74HCT165 also shifts on the `_SCKA` rising edge, so a read samples the
   bit present *before* this access's clock edge, and the first read after the strobe returns D7. The
   output latches (594 RCK, DAC8800 LD) load on the trailing (rising) edge of their decoded `_STRA`
   strobe. **SDWA must be stable before `_SCKA` rises**, and SOLDAT latches it from the data bus.
6. **`_SCKA` is not gated per device on the main board.** Every serial shift register sees every clock
   of every frame. Only the strobe selects the target. The 74HCT165 status register has SH/LD wired to
   raw `_STRA`, so **any** strobe reloads it (7-51/PDF 263) **[read]**.

Design consequence for the LC584 bus engine: reproduce "one clock per access on +0x100, one strobe per
access on +0x200, SDWA latched from D7 on every write, SDRA returned on D7 of every read, SCBA pulse on
device F". This is what doc 07 §5.5 already assumes, now with the SCBA meaning added.

### 2.4 CPU ↔ main-board connector (CPU J1 = 3×32 DIN 41612 male right-angle, 96 pins, 7-10 / PDF 222)

CPU-side signal names **[read]**. Where the 9374 main-board drawing (7-49/PDF 261, J1 female) disagrees,
it is noted. The LC584 J6500 pin name (doc 06) is in brackets where it differs.

| Pin | Row C | Row B | Row A |
|---|---|---|---|
| 32 | `_CPU` (main side: `_CPU`) | GND | GND |
| 31 | BD15 | **HBCKC** (main drawing: "VCT") | BD14 |
| 30 | BD13 | **`_FIN`** (CPU output from TRICOT sizer; main drawing: "`_POF`") | BD12 |
| 29 | BD11 | **`_ITST`** (interrupt input to INTIME, 10 kΩ pull-up) [LC584: `_FAST`] | BD10 |
| 28 | BD9 | **`_ITMB`** (interrupt input) | BD8 |
| 27 | BD7 | **`_INT4`** (interrupt, shared with J5) | BD6 |
| 26 | BD5 | BA0 | BD4 |
| 25 | BD3 | `_DSACK0` | BD2 |
| 24 | BD1 | `_DSACK1` | BD0 |
| 23 | `_BAS` | `_BUD` | BR_W |
| 22 | `_BDS` | `_BLD` | `_RESET` |
| 21 | **`_CCPU`** [LC584: PP1] | BA1 | BA30 (main drawing: `_HALT`) |
| 20 | BA28 (main drawing: `_EXEP`) | BA2 | BA29 (main drawing: `_BOOT`) |
| 19 | BA26 (main drawing: `_BERR`) | BA3 | BA27 (main drawing: `_WDOF`) |
| 18 | `_BWT1` | BA4 | **`_BR`** [LC584: `_TA`] |
| 17 | `_BWT2` | BA5 | **`_BG`** [LC584: `_DBB`] |
| 16 | `_BWT3` | BA6 | **`_BGACK`** [LC584: PP2] |
| 15 | `_BWT4` | BA7 | BA31 |
| 14 | BCK | BA8 | BA17 |
| 13 | `_BCK` | BA9 | BA18 |
| 12 | CK32K (RTC CLKOUT) | BA10 | BA19 |
| 11 | LINE (into the CPU) | BA11 | BA20 |
| 10 | SCBA | BA12 | BA21 |
| 9 | **SDRA** (10 kΩ pull-up on the CPU side) | BA13 | BA22 |
| 8 | SDWA | BA14 | BA23 |
| 7 | `_SCKA` | BA15 | BA24 |
| 6 | `_STRA` | BA16 | BA25 |
| 5 | VCC | VCC | VCC |
| 4 | VEE (−5.2 V) | VEE | VEE |
| 3 | +15 V | +15 V | +15 V |
| 2 | −15 V | −15 V | −15 V |
| 1 | GND | GND | GND |

* **Apart from C21 and A16..A18, this is pin-for-pin the LC584 J6500 pinout.** The LC584 replaced
  `_CCPU` by PP1 and the 68k arbitration pins `_BR/_BG/_BGACK` by `_TA`/`_DBB`/PP2.
* The rows C19/C20/A19..A21/B30/B31 disagree between the two 9374 drawings. The CPU drawing agrees with
  the LC584 pinout (BA26/BA28/BA27/BA29/BA30), so the main-board labels are probably stale **[scan?]**.
* The CPU board also has J2 (same 3×32 pinout, female: bus continuation) and J7 (3×16, DSP option:
  BE0..15, FC0/1, `_EXEP`, `_HALT`, `_BERR`, `_STERM`, SIZ0/1, `_CBREQ/_CBACK`, `_CIIN`, `_DSPER`,
  `_FSACK0/1`, `_STEST`, `_SPAR1/2`).
* Main-board buffering (7-49/PDF 261): BD0..15 ↔ DD0..15 via 2×74ABT245 (DIR = BR_W, OE = `_DAS`).
  A 74ABT244 enabled by `_EBA` makes DA0 = BA0, `_DAS` = `_BAS`, DR_W = BR_W, and **MNXE = BA31**.
  A 74ABT244 buffers the serial lines in: `_RESET`, `_SCKA`, SDWA, BCK (22 Ω).

## 3. F9374-31 main board: serial devices (7-51 / PDF 263, 4-8…4-18 / PDF 74–84)

The "z" in the manual's addresses "0141 0z00–0141 0zff" is the BA8..BA11 nibble, i.e. the
+0x000/+0x100/+0x200 function offset of §2.3.

### 3.1 Serial READ mux (A9 74HCT251: S0..S2 = BA12..BA14, /OE = BA15, Y → SDRA) **[read]**

| 9374 address | Input | Meaning | LC584 (doc 06) same address |
|---|---|---|---|
| 0x0140_0000 | I0 = GND | constant 0 | OVFEOR |
| 0x0140_1000 | I1 = GND | constant 0 (firmware board-type test) | MSTVAL |
| 0x0140_2000 | I2 = watchdog ADC0858 (EOC/DO **[scan?]**) | polled by the firmware with 1-bit reads (EOC wait) | WDOG ADC |
| 0x0140_3000 | I3 = VCC | constant 1 (firmware: bit7 0/1 → board type 8/9) | MSTTR |
| 0x0140_4000 | I4 = SDROV | 8-bit status 74HCT165, /Q7 output | SDROV |
| 0x0140_5000 | I5 = OVFEOR | 74HCT30 NAND of the 8 status inputs ("overload sum") | SDRPS |
| 0x0140_6000 | I6 = `_MSTAT` | MST412 status (NLDOUT) | SDRPJ |
| 0x0140_7000 | I7 = (ADC0858 DO **[scan?]**) | | — |

Status register 0x0140_4z00 (4-9/PDF 75 and 7-51) **[read]**, 8 bits, MSB first, "low = event":
`7 _INTWD (watchdog-ADC INT) | 6 _INTIIC (PCD8584 INT) | 5 _OVL_T (ext trigger) | 4 _PPOFF (probe power
overload) | 3 _OVL_D | 2 _OVL_C | 1 _OVL_B | 0 _OVL_A`. SH/LD = raw `_STRA`, CLK = `_SCKA`.
The output is taken from /Q7, so the polarity at SDRA is inverted relative to the input pins **[read]**.
The manual's "low = overload" may describe the pin level, not the bit read. 0x0140_5z00 bit 7 = OVLSUM
(1 = something happened).

### 3.2 Serial WRITE strobes **[read]**

A4 74HCT138: A0..2 = BA12..14, /E1 = `_STRA`, /E2 = BA15, E3 = BA16. A10 74HCT138: A0 = BA12, A1 = BA13,
A2 = BA16, /E1 = `_STRA`, /E2 = BA14, E3 = BA15. **Both are wired exactly like the LC584's A6503/A6524.**

| Address | Strobe | 9374 target (frame) | LC584 strobe at the same address |
|---|---|---|---|
| 0x0141_0000/1000/2000/3000 | `_TRFE_A.._D` | front end ch 1..4, 24-bit (§3.3) | `_TRFE_A.._D` (40-bit HFE444 frame) |
| 0x0141_4000 | `_TRFE_T` | trigger, 40-bit (5×8, MTR408 via HC594) | `_TRFE_E` (80-bit, 5×16 HTR420) |
| 0x0141_5000 | `_TRTV_T` | TV trigger + MST412 oscillator, 16-bit | `_TRTV_E` |
| 0x0141_6000 | `_TRCAL` | calibration | `_TRSY` |
| 0x0141_7000 | `_TRPRG` | sets the ADC0858 /CS latch (reset by `_SCBA`) | `_TRPRG` (→ A6518 gates → `_SCBA`, same latch) |
| 0x0140_8000..B000 | A10 Y0..Y3 | not connected on 9374-31 (the firmware does write 0x0140_B000) | `_TRAD_A.._D` |
| 0x0141_8000 | `_TRIB` | time-base divider, 16-bit (§3.5) | `_TRAD` (digitizerInSel) |
| 0x0141_9000 | `_TRAD_AB` | ADC ch A/B trims, 2×74HC594 + DAC8800 = 27 bits (§3.6) | `_TRAD_AB` (DI delay) |
| 0x0141_A000 | `_TRAD_CD` | same for ch C/D | `_TRAD_CD` |
| 0x0141_B000 | `_TRIB_T` | trigger selection, 16-bit (§3.4) | → 74HCT139: DAC/CAL group |

CPU-board channel-D devices (same window): 0x0140_C000 RTC (SRTC), 0x0140_D000 `_SLED` + option GAL,
0x0140_E000 front-panel 68HC05 (`_SFPR`), 0x0140_F000 deselect (`_SCBA`). These are identical to the
LC584's 0x3440_C000…F000.

### 3.3 Front end (4-4…4-9 / PDF 70–75) **[read]**

Front-end control 0x0141_0z00 (ch 1) … 0x0141_3z00 (ch 4), 24 bits:

| Bits | 23 | 22 | 21 | 20 | 19 | 18 | 17 | 16 |
|---|---|---|---|---|---|---|---|---|
| byte 1 (HFE419) | — | ENC | ENB | ENA | G1 | G0 | BWL1 | BWL0 |
| **Bits** | **15** | **14** | **13** | **12** | **11** | **10** | **9** | **8** |
| byte 2 (relays) | RSH | :1LZ | :10LZ | :100HZ | :10HZ | DC | HZ | LZ |
| **Bits** | **7..2** | | | | | | **1** | **0** |
| byte 3 | — | | | | | | VOFF3 | :1VOFF |

ENA/B/C = HFE419 outputs A (S/H 1) / B (comparator) / C (S/H 2) on. G1G0: 00 gain 2.5, 01 gain 5,
1x gain 12.5. BWL1BWL0: 00 direct, 01 200 MHz, 1x 25 MHz (the text on 4-4 says 30/100 MHz). RSH:
0 = direct to one ADC, 1 = multiplexed to two ADCs. (:1LZ,:10LZ): 00 cal 50 Ω, 01 ÷10 50 Ω, 10 ÷1 50 Ω,
11 1 MΩ. :100HZ 0 = ÷100 path / 1 = ÷10. :10HZ 0 = ÷1 / 1 = ÷10. DC 0 = AC / 1 = DC (1 MΩ). HZ 1 = 1 MΩ.
LZ 1 = 50 Ω. VOFF3 0 = DC calibration (BNC disconnected) / 1 = input coupling. :1VOFF 0 = offset
attenuation on. A bit name gives the relay state when the bit is high. Relays RL1 `_50Ω`, RL2 `_:10HZA`,
RL3 `_:10HZB`, RL4 `_DC`, RL5 `_HZ`, RL6 `_:10HFA`, RL7 `_:10HFB`, SW2 `_:1OFF`. A thermal sensor on the
50 Ω termination forces `_OVL` low and the hardware drops the 50 Ω path. The 4-9 table gives the relay
bits for each coupling/attenuation state.

Precision DAC (parallel, 4-8 and 4-12) **[read]**: one DAC with a circular memory refreshes a bank of
S/H outputs (MCL404 controller + MIMOSA-A GAL + SMDAC703 16-bit DAC + 74HCT138 demux → SSH0..15,
7-53/PDF 265). Write 16 bits:

| Address | Function |
|---|---|
| 0x0300_0000 / 0004 / 0008 / 000C | ch 1 / 2 / 3 / 4 gain |
| 0x0300_0002 / 0006 / 000A / 000E | ch 1 / 2 / 3 / 4 offset & CAL |
| 0x0300_0010 | EXT trigger threshold |
| 0x0300_0018 / 001A / 001C / 001E | ch 1 / 2 / 3 / 4 trigger threshold |

The LC584 does this through the serial MP7610 DAC frames instead (doc 05 §2.3). The concept is the same:
two analog controls per channel plus trigger levels.

### 3.4 Trigger (4-11…4-12, 4-18 / PDF 77–78, 84; 7-101 / PDF 313) **[read]**

* 0x0141_4z00, 40 bits: 8 bits per source, MSB byte = ch A … LSB byte = EXT:
  `[7 — | 6 TBWL | 5 HFR | 4 AC | 3 DC | 2 — | 1 SNEG | 0 SPOS]`. In byte B, bit 7 = **TEXT50**
  (0 = 1 MΩ, 1 = 50 Ω ext input). In the EXT byte, bit 7 = **_EXT/10** (0 = attenuator on).
  Couplings: DC, AC (~10 Hz), LF REJ (50 kHz HP), HF REJ (50 kHz LP), TBWL (30 MHz LP).
  MTR408 input 320 mV FS. Compare LC584 HTR420 word bits LINON, O2ON, O1ON, WINDHF, O2NEG, O1NEG,
  coupling (doc 05 §3.2): same idea, wider word.
* 0x0141_5z00, 16 bits (TV + MST412 oscillator):
  `15 _TVINV | 14 TVS2 | 13 TVS1 | 12 TVS0 | 11 HDTV | 10 875 | 9 MB | 8 MA | 7 _STI | 6 _STW | 5 _SVS |
  4 _STS | 3..0 —`. TVS2..0: 001 A, 010 B, 011 C, 100 D, 101 EXT. (HDTV,875): 00 525/625, 01 875,
  10 1225, 11 2500 lines. _SVS / _STS = enable TV1 / TV2, _STI / _STW = MST412 interval / width mode.
  The LC584 firmware sets bit 5 and clears bit 4 of `trig_TV_Ext` at 0x3441_5000 (doc 01 §5.2). In the
  9374 layout, byte-relative bits 5/4 would be `_SVS`/`_STS` **[inferred]**.
* 0x0141_Bz00 `_TRIB_T`, 16-bit "trigger selection" (two 74HC594 on −5.2 V logic; SDWA → A707 SER,
  A707 QH' → A700 SER). If shifted MSB first, the bit order is:
  `15 STRCKL | 14 INVCH | 13 SCH2 | 12 SCH1 | 11 SCH0 | 10 SVAL1 | 9 SVAL0 | 8 SPAT | 7 INVPAT | 6 ST1 |
  5 ST0 | 4 STCT | 3 STCD | 2 STCC | 1 STCB | 0 STCA` **[read pins; order inferred from the chain]**.
  Function per 4-18: SCHn selects TCx → TRCKL, INVCH inverts it, SVAL selects VALCKL, STCx are the
  pattern AND terms, STn selects TV1/TV2/TRT/_VALOUT, SPAT selects pattern vs. single source, INVPAT
  inverts, STRCKL selects the TRCKL source.
* MST412 smart trigger (7-102/PDF 314): data D0..7 = DD8..15, **three write strobes CK0..CK2 = SMST0..2**
  (from RUELLE-A), no address pins. PHTC ← **MTB411 T1END**, PLTC ← **MTB411 T2END**,
  NLDOUT → MTB411 `_T1LD` (also read back as `_MSTAT`, serial 0x0140_6000), PCKOUT → MTB411 T1CK,
  TRIG/`_TRIG` → MTB411 TRIGD, ENABLE ← MTB411 TRIGEN (re-timed by a 74HCT74 on BCK).
  So the **MTB411 timers T1/T2 implement the smart-trigger width/interval limits**, counting the
  MST412's 400 MHz start/stop oscillator.

### 3.5 Time base (4-16…4-18 / PDF 82–84; 7-96…7-102 / PDF 308–314)

* 0x0141_8z00 `_TRIB`, 16-bit divider register (2×74HC594 on −5.2 V logic, bits confirmed against the
  schematic) **[read]**:
  `15..11 — | 10 SECK500 | 9 EN_1G | 8 SEXTREF | 7 DISFD | 6 _SF200 | 5 SF500 | 4 SF400 | 3..0 DIV3..DIV0`.
  This confirms **MSB-first shifting, with the first-shifted bit ending in the far register**.
  SF500/SF400/_SF200 select the PLL (500/400 MHz, 200 = 400 ÷ 2). DIVn = 4-bit pre-divider; DISFD gates
  the MTB411 FD clock; SEXTREF = external 10 MHz reference; SECK500 = external 100–500 MHz clock;
  EN_1G = 1 GS/s mode.
* **MTB411 pinout** (A749, 7-96/PDF 308) **[read]**: CS = `_STMB`, R/W = DR_W, RESET = `_RESET`,
  **A0..A5 = DA0..DA5 (64 byte registers)**, **D0..D7 = DD8..DD15** (upper byte lane). Also ENADD, TBCK,
  PDCK (GND), TSCK, MEMST, EACK, TRIGD, MACQ, ACQ, `INT` (→ `_ITMB`), TRIGEN, MEMADD0..15 → MA6..MA21
  (acquisition-memory address), T1CK/`_T1LD`/T1END, T2CK/`_T2LD`/T2END, RTCK, ITCK, ITBUSY,
  FDCK/FDEND, **DVCKI = BCK** / DVCKO, ITTE. The manual names the blocks around it: ICK = PLL ÷ 8
  (62.5/50 MHz) is the TDC reference, RAMPSP/ITBUSY (interpolator ramp), CK8/CK16 (memory write
  control), CKM (trigger sync).
* `_ITMB` = wired-OR (HSMS2822 diodes) of MTB411 `INT` and a 74HCT74 "roll-mode interrupt" flip-flop
  whose reset input is **RMIE** (7-96/PDF 308) **[read]**.
* Time-base mode register (parallel, 74HCT273 A708 clocked by **`_SWREG`**, data DD8..15; read-back
  of a 4-bit TDC counter DRT0..3 through a 74HC367 on DD8..11, 7-102/PDF 314) **[read pins]**:
  `D0 RMIE | D1 SEXTCK | D2 BUZZER | D3 EXTCTH1 | D4 EXTCTH2 | D7..D5 = CAL-output mux select (PCS2..0)`.
  The mux is a 74HCT251 → CKPCAL (CAL BNC). Its inputs are: I0 a square wave, I1 a short pulse
  derived from it (NOR + 56 pF), I2 from MA6 **[scan?]**, **I3 = GND, I4 = VCC**, I5/I6 other signals,
  I7 = GND. The D3/D4 assignment to EXTCTH1/2 is **[scan?]**.
* RUELLE-A (main-board decoder & timing, 7-51) **[read]**: inputs BA0..BA2, PS22, PS23, `_EBA`, SPER0,
  SPER1, `_BAS`, BR_W, plus **`_BWT1` from the CPU** → SMST0..2, `_SWREG`, `_SPERF`, **`_DSACK0`,
  `_DSACK1`**. A36 74F139 (PS22/PS23, EN = `_SPERF`) → `_SDAC`, `_SIIC`, `_SVCON`, `_STMB`.
  AVENUE-A (BA3, BA18..25, `_CCPU`) → `_EBA`, SPER0/1, PS21..23. The numeric main-board addresses of
  these selects need the GAL equations or the firmware (literals 0x0310_0000, 0x0320_0000, 0x0330_0000,
  0x0370_0000 are candidates).
* Other main-board parallel devices: PCD8584 I2C (`_SIIC`) + 74HC4351 channel selector (DA8..10) and
  24LC16 EEPROM (7-51); ADC0858 watchdog ADC on the serial bus (PRG_A..E/P probe sense, CALMON,
  thermistor); 74HCT273 "view control" on `_SVCON` (TYP0..2, EN_AC, EN_BD, EN_PP, 7-52); buffer memory
  0x0200_0000+ (128 KB, 4-13) with MTB411/MDX416 write control.

### 3.6 ADC (4-13…4-15 / PDF 79–81; 7-79 / PDF 291)

HSH423 S/H (1 GHz BW) → TDA8718 8-bit folding flash ADC (500 MS/s) → **MDX416** demultiplexer
(glitch/min-max capture) → 16 SRAMs per channel; buffer memory 128 KB. `_TRAD_AB` (0x0141_9000) frame
**[read]**: SDWA → 74HC594 A503 → A502 → DAC8800 (octal 8-bit DAC, 3-bit address + 8-bit data), with
LD/RCK = `_TRAD_AB`. That is 27 bits per full update. A503/A502 drive DLY0..6 + HOLD for the two ADCs
(sample-clock delay and hold). The DAC8800 outputs drive OFS (S/H offset current mirror) and GAIN (ADC
ladder) per channel. Which 594 drives which channel is **[scan?]**.

## 4. Front panel F9354-5 / 9300-5 (4-19 / PDF 85; 7-173 / PDF 374) and display connector

The CPU J4 (2×10, 7-7/PDF 219) is **identical to the LC584 J2** (doc 07 §7.1): 1/20 VCC, 2 `_FPCP`,
3 `_CPFP`, 5 `_FPRT`, 6 `_RESET`, 7 `_BOOT`, 9 CK4M, 10 `_SCKD`, 12 SDRD, 13 SDWD, 15 `_SFPR`,
16 `_SLED`, 18/19 10 kΩ pull-ups, other pins GND **[read]**.

Panel side (68HC05C4 A1) **[read]**:

| J1 pin | Signal | 68HC05C4 pin |
|---|---|---|
| 9 | CK4M | OSC1 (fop = 2 MHz) |
| 5 | `_FPRT` | /RESET |
| 6 | `_RESET` | PD7 (input) |
| 2 | `_FPCP` | PA7 (panel → CPU handshake) |
| 3 | `_CPFP` | PA5 (CPU → panel handshake) |
| 7 | `_BOOT` | PA6 |
| 10 | `_SCKD` | **PD4/SCK** |
| 13 | SDWD | **PD3/MOSI** |
| 12 | SDRD | **PD2/MISO** |
| 15 | `_SFPR` | **PD5//SS** |
| 18 / 19 | TDO / RDI | PD1/TDO, PD0/RDI (SCI UART; pulled up on the CPU side, apparently unused) |
| 16 | `_SLED` | **not connected on this panel** |

The keyboard matrix is on PB0..7/PC0..7 and PA0..4. There are 13 two-bit encoders (34 diodes BAW62).

So the CPU-to-panel link is the **68HC05 SPI peripheral in slave mode**. `_SCKD` idles high and the data
are sampled on the rising edge, which makes **SPI mode 3 (CPOL = 1, CPHA = 1)** likely **[inferred]**.
The slave SCK limit is fop = 2 MHz. `_BOOT` reaches COPAIN on the CPU (boot mapping) and PA6 on the
panel, so it is probably panel → CPU (a key held at power-on) **[inferred]**.

Display J6 (2×7, to the 9300-2 analog display, 7-9/PDF 221): 13 INTENS (analog intensity from the
BT475), 11 HSYNC_1, 9 VSYNC_1, 6 −15 V, 1 +15 V, 14/12/10/8/7 GND **[read]**. The pixel clock is 48 MHz;
the active area is 810 × 696 at 50/60 Hz, field deflection is synchronised to LINE (4-20…4-22 /
PDF 86–88, with full sync timing tables).

---------------------------------------------------------------------------------------------------

## 5. Impact on the LC584 replacement

Legend: **R** = resolved (strong evidence), **S** = supported or informed (analogous evidence from
the predecessor; still verify on the LC584), **C** = contradicted / needs correction.

| # | Doc / item | Verdict | Evidence (this doc) |
|---|---|---|---|
| 1 | 01 §10 Q1, 07 §5.5, README Q2: meaning of +0x000/+0x100/+0x200 | **S (strong)** | §2.3: data latch / read-back is independent of offset (SOLDAT has no BA8/9); BA8 → clock pulse, BA9 → strobe (SERAIL). Firmware layout identical. |
| 2 | 01 §10 Q2: read at +0 samples SDRA without a clock? | **S (strong)** | Same: SOLDAT drives DD15 from SDRA on any `_SSER` read; only BA8 creates `_SCKA`. |
| 3 | 07 §5.5 "`_SCBA` function unknown" | **R (for the 9374 design; LC584 acq board has the same `_TRPRG`→gates→`_SCBA` structure)** | `_SCBA` resets the SR latch set by `_TRPRG` that drives the ADC0858 /CS (7-51). Generated by SERAIL on the device-F (0x…F000) access **[inferred from inputs]**. Bus engine: pulse `_SCBA` on every 0x3440F000 access. |
| 4 | 01 §3: is the select latched from +0x200 until F000? | **S** | Acq-board strobes are single `_STRA` pulses per +0x200 access (latch on the trailing edge). Only the ADC0858 /CS (`_TRPRG` latch) and the CPU-local selects (SRTC/`_SFPR`/`_SLED`) are held until the F000 access. |
| 5 | 01 §10 Q3: which mux input carries ADC0858 DO | **S** | 9374: EOC/INT polled at sel 2 (0x0140_2000), DO likely sel 7. The LC584 firmware reads data at 0x3441_7100 (BA16 = 1 is ignored by the read mux) = sel 7, which agrees. |
| 6 | 07 §5.3 / 06 §2: `_BWT1..4` "drive inactive initially" | **C (risk)** | `_BWT1..4` are wait-state timing outputs of the CPU's INTIME GAL, and **the 9374 main board uses `_BWT1` to generate `_DSACK0/1`** (RUELLE-A). If the LC584 acq board (MTC428) also uses them, a bus engine that holds them inactive may never get DSACK. Bus engine should generate them as a counter/taps of BCK cycles after `_BAS`; check the 9615 MTC428 pin list. |
| 7 | README Q1 / 07 §5.2: PP1/PP2 decode | **S (partial)** | C21 was `_CCPU` = main-board window qualifier (COPAIN: data/program space, `_DSOPER` window 0x0200_0000–0x03FF_FFFF, not CPU space), the only enable of the main decoder. Serial accesses do not assert it. PP1 is probably the PowerPC-era equivalent: asserted for 0x23xx/0x28xx cycles, not for 0x34xx serial. A16 (PP2) was `_BGACK`: no 9374 precedent. **2026-10-25:** LC584 schematics confirm the idea. PP1/PP2 come from GAL GRANDS-B (BA23, BA25–29) and go only to MTC428-1. They select the register window 0x23xx and the buffer-memory window 0x28xx; serial cycles use neither (docs/06 §3.1). Still open: which PP is which, and the active level. |
| 8 | 06/07 direction of `_FAST` (B29) | **S** | 9374 B29 = `_ITST`, an **interrupt input** to the CPU (10 kΩ pull-up). Treat as acq → CPU (input group T6 is right). |
| 9 | 06/07/README: `_FIN` (B30) treated as an interrupt input | **C (verify)** | On the 9374 CPU, `_FIN` is an **output** of the sizer GAL TRICOT-A (byte-lane/size logic). The main-board drawing calls the pin `_POF`. Do not assume `_FIN` is an interrupt; measure. If it is a CPU output, the bus engine must drive it. |
| 10 | 07 §4: LINE direction | **S** | 9374: LINE goes main board → CPU (mains sync for the CRT field). It is not needed by a flat-panel design; keep it as an input. |
| 11 | 07 §5.6: CK32K | **R (origin) / S** | On the 9374, CK32K is the 68HC68T1 CLKOUT (software-enabled). Generating 32.768 kHz from the STM32 LSCO or the bus engine is appropriate. It is not an ordinary crystal output, so its frequency depends on RTC programming. Confirm the LC584 setting (RTC clock-control register write in the firmware). |
| 12 | 07 §5.6: BCK/HBCKC phase | **S** | BCK/`_BCK` and `_BAS`/`_BDS` come from the same registered GAL clocked by the 16 MHz HBCK, and HBCKC is a 88916 sibling output. So strobes change synchronously to BCK; BCK = 16 MHz (CK8M = BCK/2 on the main board). |
| 13 | 06 §1: C9 = SDRA? | **R** | 9374 CPU J1: C10 SCBA, C9 SDRA (10 kΩ pull-up), C8 SDWA, C7 `_SCKA`, C6 `_STRA`, identical to the LC584 table. |
| 14 | 06 §1: `_TA`/`_DBB` on A18/A17 | **S** | On the 9374 these pins were `_BR`/`_BG` (68k arbitration, unused by the main board logic seen). The LC584 reuse is likely CPU-side only; keep them as inputs or high-Z. |
| 15 | 01 §8 / 01 §10 Q6 / 04 §7: interrupt source, acknowledge | **S** | 9374: no IACK reaches the main board (autovector). `_ITMB` = MTB411 INT OR roll-mode flip-flop (cleared by RMIE = 0). The LC584 MTB411A "RMIclr" strobe (+0x14) is the integrated version of the 9374 RMI flip-flop ("roll-mode interrupt"). Acknowledge = access to the source chip; the bus engine only needs to forward the levels. Level numbering differs (9374 encodes IPL directly; the LC584 uses a µPD71059). |
| 16 | 04 §7: MTB411 unknown registers | **S (hints)** | MTB411 has 6 address bits (64 byte regs) and data on DD8..15. Pins MEMADD0..15 make **MA = memory-address counter** plausible. T1/T2 (and T3/T4 in the A version) = **smart-trigger timers** loaded/clocked by the MST412 (`_T1LD`, T1CK, T1END/T2END → MST412), which confirms doc 04's guess. **DV divides BCK** (DVCKI = BCK) for the calibrator output, also confirming doc 04's guess. FD = FDCK/FDEND divider; RT = RTCK; IT/ITTEP ↔ ITCK/ITTE/ITBUSY (interpolator). ST bit2 could be ITBUSY (speculative). |
| 17 | 01 §6 / 01 §10 Q5: 0x2346 "CALOSC/BEEP latch (maybe `_SWRG`)" | **S (strong)** | 9374 `_SWREG` clocks the time-base mode register: D2 = **buzzer**, D7..D5 = **CAL-output source mux with input 3 = GND, 4 = VCC** (same as LC584 0x2346 bits 7:5 "3 gnd, 4 vcc", bit 2 buzzer). So the LC584 `_SWRG` chip select is very probably 0x2346. |
| 18 | 01 §5.2 / 05 §3.5: `trig_TV_Ext` (0x3441_5000) init sets bit 5, clears bit 4 | **S** | In the 9374 layout, byte-relative bits 5/4 = `_SVS`/`_STS` (TV1/TV2 source enables, active low). Init then disables TV1 and enables TV2. Meaning on the LC584 board is unverified. |
| 19 | 05 §3.2 HTR420 word, 05 §2.2 FE frame | **S (context only)** | The 9374 MTR408 byte layout (TBWL/HFR/AC/DC/SNEG/SPOS) and the 24-bit HFE419 FE register (relay naming `:1LZ`, `:10LZ`, `:100HZ`, `:10HZ`, DC, HZ, LZ, VOFF) are the ancestors. The relay truth table (4-9) can guide decoding of the HFE444 FE_ctrl bits (05 Q2). Do not reuse the bit positions directly. |
| 20 | 07 §7.1: FP connector, protocol levels, `_BOOT` direction | **R (pinout) / S** | J4 = LC584 J2 pin for pin. Panel uses 68HC05 SPI (SCK = `_SCKD`, MOSI = SDWD, MISO = SDRD, /SS = `_SFPR`), likely SPI mode 3, ≤ 2 MHz (fop). `_BOOT` probably panel → CPU. `_SLED` is not used by this panel. The STM32 can use a hardware SPI master (mode 3) plus two GPIOs for `_FPCP`/`_CPFP`. |
| 21 | 07 §3 / 02: watchdog | **S** | 9374: TL7770-5 with an address-decoded retrigger (`_CYRST` from COPAIN). Not needed on the acquisition side. |
| 22 | 01 §3 timing "≥0.3–0.5 µs per bit" | **S** | 9374 serial cycles are fixed-length, DSACK'd by CPU-board GAL logic after a few 62.5 ns wait states. One clock per bus access with SDWA set up before the trailing `_SCKA` edge is sufficient. Receivers are 74HC594/165/DAC8800-class (≥10 MHz capable), so the timing margin is generous. Keep a conservative default. |
| 23 | 01 §5.1 Ser_SDRPS/SDRPJ / board ID by mux inputs | **S** | The 9374 firmware identifies the board by reading hard-wired mux inputs (0x0140_1000 = GND, 0x0140_3000 = VCC). The LC584 uses the '165 strap/DIP registers in the same spirit. |

### What changes in docs 07/08 (suggested, not applied)

* Bus engine §5.5: define `_SCBA` = active-low pulse on any access to device F (0x3440F000/0x3441F000).
  Latch SDWA from D7 on every serial-window write, independent of BA8/BA9. Return SDRA on D7 of every
  serial-window read; generate `_SCKA` only for BA8 = 1 and `_STRA` only for BA9 = 1.
* Bus engine §5.3: generate `_BWT1..4` as BCK-synchronous wait-state outputs after `_BAS` (counter or
  delayed taps; exact coding to be captured) instead of holding them inactive.
* Phase-0 capture list (08): add `_FIN` direction and activity, and the `_BWT1..4` waveform relative to
  `_BAS`/`_DSACK`.

## 6. Pages examined

4-1…4-24 (PDF 67–90); 6-19 (PDF 193); 7-3…7-10 CPU schematic (PDF 215–222); 7-17, 7-21, 7-22 CPU
parts lists (PDF 229, 233, 234); 7-47 main board top (PDF 259); 7-49…7-53 µP control (PDF 261–265);
7-79 ADC control (PDF 291); 7-96…7-103 time base (PDF 308–315); 7-173 front panel (PDF 374).
Not examined in detail: front-end schematics (7-54…, PDF 266–284), trigger schematics (PDF 285–288),
remaining ADC sheets, deflection/video (7-200…), section 6.5 flowcharts (PDF 196–206; troubleshooting
trees only, no self-test codes seen in the thumbnails).
