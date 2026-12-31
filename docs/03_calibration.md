# 03 — Calibration (LC584 firmware, PPC main image @0x40000)

Status: reverse-engineered from the decompile; every claim cites a function / data address.
"(guess)" = inference not directly proven by code. Effect units are given as the firmware uses
them: **adc16** = ADC value scaled to 16 bit (8-bit code × 256); full screen = 65536 adc16 =
8 div, i.e. **8192 adc16 / div** (FUN_0007bc64 returns 0x2000; DAT_0007bf5c = 8192; DAT_00309ee4 = 65536).

Service-manual context (docs/00_overview.md, docs/06_hardware_interface.md): acquisition-board
adjustment needs LeCroy's tester + "LeCalsoft"; in the field the scope calibrates itself
("auto-calibration ensures DC and timing accuracy"). Front end: relays RL0..RL6 (RL5 = cal path),
HFE444 fine gain, one precision DAC + circular-memory-refreshed sample-and-hold array for all analog
controls (strobes 0x3441B000 _TRDAC_AB, 0x3441B400 _TRDAC_CD, 0x3441B800 _TRDAC_E, 0x3441BC00 _TRCAL).

---------------------------------------------------------------------------------------------------

## 1. Big picture

The calibration system is a generic C++ framework of **controls**, **curves**, **work points**,
**measurements** and **calibration objects**:

| Concept | Class / ctor | What it is |
|---|---|---|
| Curve | FUN_00083f1c / FUN_00084074 (vtbl 0x86660) | piecewise-linear table of N points {int code, float effect}; global linked list sorted by name (FUN_00089ea8, head DAT_00305b14) |
| Work point | inside curve at +0x28, ctor FUN_00083c64 | the code actually loaded into the DAC + the desired effect + servo state |
| Control | FUN_00085290 (1 curve) / FUN_0008539c (2 curves) (vtbl 0x866a8 / per-class vtbls 0x946f8, 0x94774, 0x947f0, 0x9aae0, 0x9ab58) | one hardware knob (a DAC code) with its curve(s); second curve = cross-effect (e.g. "gain->offset") |
| Provec | FUN_000bbe1c (vtbl 0xbccdc) | vector of ≤16 control elements (FUN_000bbd00 = {control, vtbl 0xbbe0c, register}) calibrated together |
| Measurement | base FUN_0007c188 (vtbl 0x7d588) | sets up a special acquisition ("setup"), applies stimuli, acquires, returns per-item effect |
| Cal object | base FUN_00086768 (vtbl 0x8946c) | owns a measurement + provec; virtual `update curves` (+0x1c) and `tune workpoints` (+0x20) |
| Cal manager | ctor FUN_00081a04, run FUN_00081d40 | owns all cal objects, decides when to run |

Hardware-side owners (built in FUN_0008b998, HW singleton DAT_00305b1c):
* DAT_00305b1c+0x40 = "digitizers" object FUN_000c84e0 (size 0x1a0, vtbl 0xcac4c) holding per
  channel: +0x18[ch] front-end object FUN_00097fac, +0x2c[ch] digitizer-group object FUN_00092ffc
  (4 ADCs "a..d" per channel) and the four provecs **"DI delay provec"(+0x48), "DI gain provec"(+0x9c),
  "DI offset provec"(+0xf0), "FE gain provec"(+0x144)**.
* DAT_00305b1c+0xa4 = number of channels (4).

### 1.1 Calibrated quantities (all are curves)

| Curve name pattern | Control ctor | DAC width | Points (nominal, from static init) | Effect unit | Per |
|---|---|---|---|---|---|
| `fe gain x1/x2/x5 <path> <ch>` + `fe gain >o …` | FUN_00099d84 (via FUN_0009a13c "50Ohm"/"1MOhm") | 14 bit (0..0x3FFF) | 17 pts FUN_0009a6d4 / 0x308fb0: table code 0x3FFF,0x3C00..0x400,0 → 8.4, 8.45, 8.55, 8.8, 10, 13.331, 18.449, 25.531, 35.33, 48.893, 67.664, 93.641, 110, 117, 117.5, 117.8, 118; **DAC code = 0x3FFF − table code**; effect × 1/2/5 for range x1/x2/x5 (0x9abcc) | sensitivity, div/V (guess from square-wave code: 12.5 div/V printed as 0.080 V/div) | channel × input path (50 Ω / 1 MΩ) × range |
| `Voff1/Voff2 l/h <ch>` | FUN_0009a218 via FUN_0009a574 | 14 bit | 5 pts 0x309090: code 0x3FFF,0x2FFF,0x2000,0x1000,0 → +1.3,+0.65,0,−0.65,−1.3 V, **code = 0x3FFF − table code**, × k (board type FUN_0008b18c: 9614 → −1 Voff2 / +1 Voff1, × 0.392857 "l" / 1.0 "h"; 9615/9616 (LC584 = 9615-3) → ×1.31, × 0.5 "l" / 1.0 "h"); **points then overwritten from factory data** FUN_0009b7a4 | volts at input (offset) | channel × {Voff2=50 Ω, Voff1=1 MΩ} × {low, high} |
| `di_gain <ch><adc>` + `di_gain >o …` | FUN_00092d24 | 10 bit | 2 pts 0x308e50: code 0x100 → 1.1111, 0x300 → 0.90909 (cross effect 0) | 1/gain (FUN_00092f38 stores 1/measured gain) | 16 ADCs (A..D × a..d) |
| `di_offset <ch><adc>` | FUN_00092b90 | 10 bit | 2 pts 0x308e40: 0x100 → +4096, 0x300 → −4096 | adc16 | 16 ADCs |
| `DI delay <mode> <ch><adc>` | FUN_000929f8 | 8 bit | 10 pts 0x308df0: codes 0,30,60,90,114,137,160,190,222,255 → −150,−100,−50,0,+41,+83.5,+125,+180,+240,+300 ps | seconds | 16 ADCs × 3 interleave modes "no","2c","4c" (0x308ea8) |
| trigger threshold / hysteresis / prop-delay curves | see §5 | | | | |

Nominal curves are only start values: on the first calibration every point is re-measured.

### 1.2 Curve / work-point mechanics (generic, reusable for the new SoC)

Curve fields (FUN_00083f1c): `[0]` n points, `[1]` iterator index, `[2]` name, `[6]` points
(16 B each: code, effect, code2, effect2), `[7]` temperature at last curve update (init −273 = never),
`[8]` recal temperature threshold (DAT_00305b04 = 10; FE gain x1/x2/x5 override 10/5/2 from 0x9abf0),
`[9]` max code, `[10..]` work point, `[0x16]` log channel.

* code→effect: FUN_00084b00, binary search + linear interpolation.
* effect→code: FUN_00084678, binary search on effect (monotonic either direction), linear
  interpolation, result clamped to [0, maxcode]; out-of-range effect logs
  "Effect %.3g out of range for curve" and bumps the HW error counter (FUN_001e271c(...,0xf)).
  Also returns the local slope (codes per effect unit).
* Curve **recalibration needed** (FUN_00085058): |T_now − T_curve| ≥ threshold, T from FUN_000c52f8.
* **Full curve measurement** (FUN_00086d64 for DI gain/offset, FUN_00087c5c for FE gain, FUN_0008776c
  for DI delay): iterate over the curve points (iterator FUN_000898e4); for each point load that
  point's code into every control of the provec (element +0xc → FUN_00085c2c), run the measurement
  on all channels/ADCs at once, write the measured effect back into the point (FUN_00084dec;
  2-curve controls also store the cross effect). Then stamp temperature (FUN_000bc41c / bc380).
* **Commit** (control +0x28 = FUN_00085784): work-point code = effect→code(desired effect); for 2-curve
  controls the cross effect at that code is computed too (e.g. FE gain→offset shift).
* **Work-point servo / tune** (FUN_00083d20): `code += (desired − measured) · slope · damping`,
  clamp to [min,max]; converged when |step| ≤ tolerance. Defaults FUN_00083c64: damping 0.4
  (DAT_00086730), tolerance 1 code, recal-temperature threshold 1 (DAT_00305b00). FE gain x1/x2/x5
  use damping 0.7/0.5/0.4 and tolerance 2/5/10 codes (0x9abd8, 0x9abe4).
* **Single-point curve refresh** (FUN_00085cdc): after tuning, the nearest *inner* curve point is
  replaced by (work-point code, measured effect) so the curve tracks drift without a full re-scan.
* Non-linearity figure "rnl" (FUN_00089c28) = RMS deviation of inner points from chords / range;
  printed by `$$CC_CURVE` (FUN_0008994c: "%s, rnl, %10.3e / code / effect").

---------------------------------------------------------------------------------------------------

## 2. When calibration runs (cal manager FUN_00081d40)

(details: scratch/cal/notes_probe_user.md)

* Called **unforced at the start of every acquisition** from the acquisition FSM (FUN_000cd734, "fsm
  start") and **forced** from FUN_000cde20 (stop acquisition first) which serves `*CAL?`
  (FUN_000f7614) and `$$CC_CALIBRATE` (FUN_0007e7f0).
* Run condition: `$$ACAL` master flag (*DAT_003059a4, default On) AND
  ( setup changed since last cal [64-bit event stamps, FUN_00280150]
  OR (ACAL user flag DAT_003a9f20 AND temperature reading changed [FUN_000c5340(&DAT_00309dc4,1)])
  OR variable-gain-knob timer armed [manager+0x70, 0.5 s] ) OR forced.
  Each cal object then decides itself whether a re-measure is needed (temperature drift vs. its
  curves, changed hardware mode, forced).
* **Power-up**: no explicit call — last-cal stamp starts at 0 so the first acquisition calibrates
  everything (manual: "after switch-on auto-calibration is performed", ~10 s together with tests).
* **Warm-up**: at boot a +100 offset is added to the temperature reading and removed by a one-shot
  timer after 1.2e9 units (≈20 min, guess) → one full recalibration after warm-up.
* Temperature: object 0x309dc4 {cur, prev}; FUN_000c52f8 = monitor channel 2 (FUN_0010ec60(2), the
  ADC0858 thermistor THAM per schematic) + warm-up offset; integer. On the LC58x the unit is one **count of the ADC**, not a degree
  [read: the conversion of this family returns its argument]: some 2.5 counts per °C at 25 °C with our NTC data, so a step is 0.4 °C.
  A sample every 10 s, the mean of the last 6 (a minute), taken over when it has moved by more than half a count [read].
* **How often** (the scope recalibrates about every minute, says the user [seen with the original CPU card]): one step of this reading starts a run at the
  next acquisition, and the work points and the trigger delay (threshold 1) are measured again; the curves wait for 10 counts (FE
  gain x2, x5: 5, 2). No rule by the clock was found, and no shortest interval. With the board temperatures of 2026-12-30 (12 °C
  at the start, 19 after 3 minutes, 25 after 17) that makes 12 runs in the first 3 minutes and one in 50 s up to minute 17; warm and steady
  a few an hour, but one in 1 to 2 minutes when moving air changes the reading by ±0.4 to 0.7 °C [simulated]. So it is designed, with a
  step too fine for it, not a fault of its own.
* Order inside one run: CalFEGO.update → CalDiD.update → CalDiO.update → CalDiG.update (if DiG
  changed, CalDiO again with force) → CalFEGO.tune (only when the knob timer has expired) →
  CalTrT.update (forced if any vertical cal changed) → CalTPD (FUN_00088c28).
  Summary letters (CalTraces flag): FEGU, DIDEU, DIOU, DIGU, TRTHU, FEGT, TRPDT.
* `*CAL?` returns the HW error count (DAT_00305b1c+0x88; cleared before, read after); 0 = pass.
* AutoSetup / probe zeroing call FUN_00082188 = CalFEGO.update only ("Calibration for AutoSetup").
* `ACAL`/`AUTO_CALIBRATE` (and menu "Automatic Recalibration") only toggles the
  temperature-triggered part. `$$CC_CURVE` lists/prints curves or `UPDATE` forces all updates;
  `$$CC_CAL_MEASURE` runs a single measurement ("man cal" methods 0x7a218, 0x7c57c, 0x7facc).

---------------------------------------------------------------------------------------------------

## 3. Vertical calibration procedures

All traced vertical procedures use the **front-end offset DAC as the stimulus** (no separate DC
reference was found in these code paths; the "DI cal signal" DAC role is still open, §9): the measurement object passes a vector of
stimulus levels in adc16 units to the digitizers object (vtbl +0x18 = FUN_000c94d4 → FE object
+0x14 = FUN_000986e0), which converts adc16 → volts (`stim / (gain(code)·8192)`, FUN_00098664) and
loads Voff code = Voff.effect→code(volts + gain→offset correction). The resulting ADC means are
measured per ADC (FUN_000d28cc: per-item mean + sigma from the acquired record, infinities for
rejected items). Because the Voff curves come from factory data (§6), the offset DAC acts as the
calibrated DC reference.

Common measurement setup (FUN_0007ac08 digitizer / FUN_0007b374 front-end): FE mode 3 (digitizer)
or 2 (front end) on all 4 channels (FUN_00075a20), sample interval 2 ns (DAT_0007b120), trigger
delay −50 µs (DAT_0007b128), auto-trigger. Stimulus levels (FUN_0007c644):
`level[i] = A·i/(n−1) − A/2` with `A = 65536 · k`, k = 0.7 (DI G+O, DAT_0007b114), 0.5 (FE G+O
update, DAT_000895a8), 0.8 (FE tune, DAT_000895ac) — i.e. symmetric levels within ±35/25/40 % FS.

### 3.0 Zero-offset pre-servo (inside every G+O measurement, FUN_0007c96c)
Before the level scan, the channel offset is servoed until every ADC mean is ≈ 0:
tolerance |mean| < 65536 · 20 · 0.001 = 1311 adc16 (DAT_00305978=20, DAT_0007d5e0=0.001) and the
spread of the ADC means < tolerance/20; max DAT_0030597c = 10 iterations; else
"Channel %d: Item %d (%.4g %.4g) cannot adjust Zero Offset" + error count.

### 3.1 CalDiG / CalDiO — digitizer (ADC) gain & offset matching ("Digitizer measure G+O")
* Objects: measurement FUN_0007aaa8 (n levels = 2, items = 4 × channels = 16), CalDiG ctor
  FUN_0008700c (vtbl 0x894bc), CalDiO ctor FUN_000873bc (vtbl 0x894e8).
* Needs-update test FUN_00086b1c / FUN_00087268: any DI curve temperature-stale, interleave mode
  changed (digitizers vtbl +0x80), measurement timebase changed, digitizer "work point" vector
  changed (FUN_00086b9c), or a channel with mode 3 reports change (+0x5c).
* Algorithm (FUN_00087184 / FUN_00087520 → FUN_00086d64): build provec of all DI gain (or offset)
  controls (FUN_000c9820 / FUN_000c9944); for each of the 2 curve points (codes 0x100, 0x300):
  load code into all 16 ADCs, run the 2-level G+O measurement; a least-squares fit per ADC
  (FUN_0007c7c8 / FUN_0007cf20: "_stimuliMatrix / _resultsMatrix / _sigmasMatrix", levels
  rejected individually "Measured GO level %d at %.3g rejected", needs ≥2 levels) gives
  gain and input offset ("gain / inOffset / stdErr", FUN_0007d210). Gain → stored as 1/gain
  (FUN_00092f38), offset in adc16. Then commit work points (digitizers vtbl +0x6c FUN_000ca214,
  +0x64 FUN_000c8a78; desired values set per ADC via FUN_00093eb8 — desired 1/gain and offset
  presumably 1.0 / 0, i.e. all 4 interleaved ADCs equalised (guess)).
* Tune step: none (vtbl +0x20 returns 0, 0x890b4/0x890c4).
* Hardware: per channel block **0x34408000 + ch·0x1000** (getter FUN_000bffd0), register objects
  "DI gain <ch>.<a..d>" / "DI offset <ch>.<a..d>" (FUN_0009bea4, 10-bit, FUN_0009bd70). Write
  FUN_0009c078: the 8 values in order [gain a, offset a, gain b, offset b, gain c, offset c,
  gain d, offset d] are packed MSB-first as 8 × 10 bit = 80 bits (two 40-bit groups) and shifted
  out bit-serially by FUN_00192b50(base, write, flags 0x3a, buf, 80): one bit per write to
  base+0x100 (bit 7), then latch strobe base+0x200 and 0x3440F000, interrupts locked
  (flags 0x10/0x20); 0x34800000 is written before every bit.

### 3.2 CalDiD — digitizer delay (interleave timing) calibration
* Objects: measurement FUN_000787ec ("digitizer measure delay", parameters FUN_0007a420:
  DiMeDeBWL, DiMeDeUpperMargin/LowerMargin (10..40, def 25), DiMeDePoints (1000..100000, def 10000),
  MDiDelayFit), CalDiD ctor FUN_00087604 (vtbl 0x89514), update FUN_0008776c, tune FUN_000890cc
  ("Tune Digitizer Delay workpoints").
* Stimulus: the **internal square wave** routed through the front end (FE mode 1, FUN_00099288),
  whose amplitude/offset is first auto-adjusted to ±3 div (FUN_00080ea0 "Square wave not adjusted:
  lower peak %d, upper peak %d"). Period follows BWL setting (`fffSqWavePeriodFollowsBWL`, ×4 when
  BWL on, FUN_0007bc74).
* For each of the 10 delay-curve points: all DI delay codes set to that code, acquire, for each ADC
  locate transitions and fit "delay time v ampl" (FUN_00079308: "No transitions are found",
  "Number of fit points = %d < 20", NCO time correction), giving each ADC's delay relative to the
  others; rejected points are reported ("Delay curve point #%d is rejected for DI: %s").
  `C3C2SqwDelay` (FUN_00087604, DAT at obj+0x70) = square-wave propagation delay between ch 3 and
  ch 2 (needed when ch 2/3 ADCs are combined in 2-ch/1-ch modes; also printed in 0x8e674).
* Interleave mode index ("no"/"2c"/"4c", obj+0x68 = 2, or 0 on a tester board) selects the curve set.
* Hardware: 8-bit "DI delay" registers at **0x34419000 (ch 0/1) / 0x3441A000 (ch 2/3)**
  (FUN_000c0024), sub-index 0..3 / 4..7 from table 0x9b214, register class FUN_000f9b64.
* Measured on the instrument (2026-12-13, docs/12 §11.12): one DI delay DAC moves the sampling time of one
  ADC and of no other. From code 0 to 255 the curve runs from −112 to +305 ps against code 90, with 2.2 to
  2.4 ps per code in the middle (nominal −150 to +300 ps, §1.1). A set of 16 codes, found by hand with the
  internal square wave, puts the four digitizers 125 ps apart for 8 GS/s within 3 ps. The 4 GS/s mode needs
  another set. One set serves all inputs within about 10 ps.

### 3.3 CalFEGO — front-end gain (and gain→offset) calibration
* Objects: measurement FUN_0007b170 ("Front End measure G+O", items = channels), CalFEGO ctor
  FUN_00087b40 (vtbl 0x89538), update FUN_00087e04 → FUN_00087c5c, tune FUN_0008801c.
* Update condition: forced, digitizers vtbl +0x4c reports change, any active channel's FE-gain
  curve temperature-stale (FUN_000bc49c), or external-adapter state DAT_0030a3d0 (FUN_000e5108,
  1/2 — PP096 1-ch adapter? guess) changed.
* Update: FE mode 2 (fixed V/div from the request, offset 0, FUN_0009913c); for each of the 17
  points of the *currently selected* FE gain curve (path × range) of every channel: load code,
  measure gain and offset with the 2-level stimulus (A = 0.5·FS), store gain (effect) and offset
  (cross effect "fe gain >o"); stamp temperature.
* Tune (FEGT): stimulus 0.8·FS, up to 12 iterations (obj+0x10): measure, servo every work point
  (FUN_000bc728 → control +0x4c FUN_00085a40 → FUN_00083d20) until all converged; then refresh the
  nearest curve point (FUN_00085cdc). Runs when the variable-gain knob has been idle 0.5 s or a
  work point is temperature-stale (FUN_000bc87c) or the selected curve changed (FUN_00088384).

### 3.4 Square-wave gain/offset adjust (FE mode 1, FUN_00099288)
Used to obtain a well-defined square wave on screen for delay/trigger measurements:
target lower/upper level −3/+3 div (DAT_0007bf68/64, × 8192), tolerance 0.3 div (DAT_0007bf6c).
If the measured levels (from the previous acquisition) differ by more than the tolerance, the FE
sensitivity is scaled by expected/measured amplitude and the offset corrected
("Ch %s Square Wave adjust: gain %6.3f V/div, offset %6.3f V"). Limits: sensitivity 10..100 div/V
(else "bad gain", reset to 12.5 div/V), |offset| ≤ 0.3 V (else "bad offset", reset to ∓0.14 V).
Defaults FUN_0009904c: 12.5 div/V, offset −0.14 V (board type 0/1) or +0.14 V.

### 3.5 How vertical calibration is applied during normal acquisition
FE request → FE object FUN_00097fac (vtbl 0x99908):
1. Range table (FUN_00094920 data 0x95964, 9615 board; FUN_0009682c for the other board):
   first entry with V/div < threshold: <5 mV → range x5, Voff low; <10 mV → x2; <100 mV → x1;
   <1 V → attenuator 1; <10 V → attenuator 2 (50 Ω path stops at 1 V/div). Entry bytes
   [4]=FE gain range, [5]=Voff high/low, [6]=attenuator (decoded from FUN_00098b60 usage; guess on
   exact semantic of [6]).
2. FUN_00098f1c: select path & range curves; FE gain work point desired effect =
   required sensitivity (div/V, obj+0x20 = range factor / V/div, FUN_00098e24); code =
   effect→code(FE gain curve); cross curve gives the offset shift at that code.
3. FUN_000984c8: offset code = Voff.effect→code(user offset + gain→offset shift); both codes
   written via the FE register object (+0x1c, +0x18) into the precision-DAC/S&H system
   (FUN_0009693c: DAC channel objects FUN_000acb30 on _TRDAC_AB/_TRDAC_CD getters FUN_0009230c/
   FUN_00092388). Overload-detector DAC A/B per channel from factory data (+0xc,+0x10, default 0x60).
4. DI gain/offset/delay work-point codes are loaded into the per-ADC registers (§3.1/3.2);
   DI curves stay valid across V/div changes (they characterise the ADCs, not the front end).
5. Remaining residual: trigger thresholds use the trigger cal (§5).

---------------------------------------------------------------------------------------------------

## 4. Precision DAC (S&H array) — the analog control path used by all calibrations

(details: scratch/cal/notes_hw.md §2)

* Every analog control (FE gain, FE offset, trigger/validate thresholds, CAL output amplitude,
  DI cal signal, MST429 delays) is a **14-bit** channel of the precision-DAC/S&H system.
  Write = FUN_000accac (vtbl 0xacdd4 +0x44): 24-bit frame shifted MSB-first by
  FUN_00192b50(base, write, flags 0x3a, &w, 24): `frame = (chan & 0xF) << 14 | (code & 0x3FFF)`
  (top 6 bits don't care), base = strobe group below; afterwards a settle time is registered
  (obj+0x50, max-accumulated, FUN_000acd38 → FUN_000cad64) and the acquisition waits.
* Nominal volts: `V = Vtop + code·(Vbot−Vtop)/16383` (FUN_000ba604; inverse FUN_000ba6c4).
  These volt values are only nominal; calibration always goes through the curves of §1.

| DAC (descriptor table 0x308b50, 0x1c B each) | strobe base (FUN_000c0078) | S&H chan | nominal code 0 → 0x3FFF |
|---|---|---|---|
| FE gain A,B / C,D | 0x3441B000 / 0x3441B400 | A,C = 1; B,D = 5 | +4 V → −4 V |
| FE offset A,B / C,D | same | A,C = 2; B,D = 6 | +8 V → −8 V |
| TC trig level A,B / C,D / E(EXT) | B000 / B400 / B800 | A,C,E = 3; B,D = 7 | +4 → −4 |
| TC vali level A,B / C,D / E | B000 / B400 / B800 | A,C,E = 4; B,D = 8 | +4 → −4 |
| CAL out ampl | 0x3441B800 | 1 | +4 → −4 |
| DI cal signal | 0x3441B800 | 2 | +4 → −4 |
| mst429 delay 0..3 | 0x3441B800 | 5..8 | +4 → −4 |

Other cal-relevant hardware:
* DI gain/offset 10-bit ×8 per channel at 0x34408000+ch·0x1000 (80-bit frame, §3.1); DI delay
  8-bit at 0x34419000/0x3441A000 (§3.2).
* Overload-detector DACs A/B (8 bit) inside the front-end serial register at 0x34410000+ch·0x1000
  (FUN_000bff80), bits [19:12] with select bits 0x10/0x20 in byte 1 (FUN_00095afc); values from
  EEPROM record "9615-3 Ovl<ch>" (+0x0c/+0x10), default 0x60.
* `_TRCAL` 0x3441BC00 = AD9850 DDS ("NCO") — 40-bit word (32-bit tuning word + control byte,
  each byte bit-reversed) via FUN_000ba070; FUN_000ba128 dump. It is the source of the internal
  calibration square wave (measured 2026-12-13, docs/chips/lc584/ad9850.md).

## 5. Internal calibration signal generator (CAL BNC / CAL oscillator)

* Register **CALOSC_BEEP** (8-bit direct store, 0x23460000, ctor FUN_0008ffb8 "cc beep", dump
  FUN_000903c8): bits 7..5 `_CALBNC` = 0 square wave, 1 25 ns pulse, 2 trigger out, 3 ground level,
  4 vcc (DC) level, 5 test trigger sync with timebase, 6 trigger enable, 7 illegal; bit 4 `_CALOSC`
  square-wave oscillator enable; bit 2 buzzer; bit 0 power shutdown.
* CAL BNC object FUN_0008fc58 (vtbl 0x8ff38): mode → `_CALBNC` (FUN_0008fd38); frequency select
  0..11 → MTB411 divider field, codes {62,58,56,46,42,40,30,26,24,14,10,8} (FUN_0008fd74 →
  FUN_000b4010, table 0xb42d8); amplitude (volts) → code through the auto-cal curve
  "CAL BNC (volt)" (FUN_0008fe28: nominal 0→−1 V, 0x2000→0, 0x3FFF→+1 V) → "CAL out ampl" DAC.
  User modes (FUN_000fd668): square/pulse, DC level, trigger out, ground, …; `wa_cal_pulse`
  FUN_000fcc58.
* The square wave for the front ends comes from the AD9850 DDS (§4), gated by `_CALOSC` (bit 4). It is
  the stimulus for CalDiD (§3.2), the square-wave adjust (§3.4) and CalTPD (§6.3).
  Measured 2026-12-13 on the 9614-3 board (docs/12 §11.4): it reaches the ADCs in every state of the
  input relays, so it does not pass relay RL5 of the 9615-3 sheets there; the MTB411 divider and the
  "CAL out ampl" DAC don't change it, so those two serve the CAL BNC only.
* Measured 2026-12-13 at the CAL BNC, through a cable to the channel 2 BNC (docs/12 §11.6): the square wave
  comes from the MTB411 divider, 500 Hz to 2 MHz for the 12 codes and 8 MHz for 0, and is locked to the
  sample clock; `_CALBNC` 1 gives a pulse of about 30 ns, 3 the low level (0 V), 4 the high level; the
  "CAL out ampl" DAC sets the high level only: none up to 0x2000, 1.00 V at 0x3FFF (the user's second scope), no negative level.
* "DI cal signal" DAC (0x3441B800 ch 2) — DC level for digitizer calibration (role not traced, guess).

## 6. Trigger calibration

(details: scratch/cal/notes_trigger.md)

### 6.1 Data model
* TriggerSystem object FUN_000c1dd0 (HW singleton +0x3c, vtbl 0xc2eac); five TriggerSource objects
  FUN_000b6958 (CH1..4 + EXT), each with DAC "TC trig level X", DAC "TC vali level X", MTR418
  control register ("TC ctrl", 16 bit per source, 80-bit frame at 0x34414000, FUN_000b689c) and a
  ThresholdCurveSet FUN_000b5e38 = 16 curves: {trig, vali} × {DC, HL(HF-rej), AC, LFR} × {+,−}
  (name "tc trig DC + A" …). '+' = switching code for rising input, '−' falling; difference =
  hysteresis.
* Default (uncalibrated) DC/HL curve: {11192 → +3 div, 5192 → −3 div} → nominal
  `code = 8192 + 1000·level_div` (0xb7468); AC/LFR curves only define the zero point (8192).
* EXT trigger is never self-calibrated: its curves come from the factory EEPROM record
  "9614-3 E"/"9616-3 FU_E" (FUN_0009bb18 "TC ext factory cal trig pos/neg", 2-point curves),
  scaled by 0.3125 (guess: EXT attenuation).

### 6.2 CalTrT — threshold curve measurement (FUN_000886e0, ctor FUN_00088514)
1. For each source/comparator used by the current trigger setup and its coupling (AC/LFR first via
   DC curve): skip unless forced or a curve is temperature-stale (|ΔT| ≥ 10).
2. Special setup: optional 25 MHz BWL (tunable `TcThrCalUseBWL`), acquisition mode 4,
   MST429 put into **CAL_TRIG** or **CAL_VALI** mode (TriggerSystem vtbl+0x40; MST429 register
   writes CAL_TRIG (0x2f,0x16)(0x2d,0x97)(0x2d,0x87), CAL_VALI (0x2d,0x16)(0x2d,0x87), CAL_TRUE
   (0x2f,0x1e)), MTR outputs enabled, coupling (AC cal may use LFREJ: `TcThrCalUseLfrForAc`),
   coupling-filter settle (`TcFilterHlrTime` 26, `TcFilterAcTime` 255000).
3. For each curve point (level in div, ±3 div): stimulus = channel **offset DAC** set to
   level·8192 adc16 (same path as §3, FUN_0007f27c → digitizers vtbl+0x18); polarity check (code 0 /
   max); binary search of the threshold code (≤ 20 iterations, window ≤ 25 steps) reading the
   comparator through `mst429_status_MSTVAL` (serial status bit at 0x34401000, FUN_000fa9fc); then
   0.01-div steps (±1 div max) to find the exact rising and falling switching codes → '+' and '−'
   curves. Failure: "Trigger Threshold curve measurement failed".
4. Hysteresis consistency (FUN_000885dc): |hyst_trig − hyst_vali| ≤ 0.04 div (DAT_000895b0) for
   each channel, else repeat (max 3), then "Trig hysteresis diff stays out of limit".
5. Stamp temperature; results RAM-only.
* Diagnostic "man cal" variant (FUN_0007facc, obj FUN_0007f8b4): 9-point curves −4…+4 div,
  regression offset/slope/linearity, report "Trigger Threshold Control Curve for Diagnostics",
  "Overall hysteresis".

### 6.3 CalTPD — trigger propagation delay (ctor FUN_00088a38, run FUN_00088c28)
* Re-measured when forced, temperature changed by ≥ 1, channel mode / trigger source / MST429-sync
  state changed.
* Corrections zeroed, square-wave cal signal, edge trigger, 50 ns/div then 16.7 ns/div, 10
  acquisitions (×3 with MST429 option); delay of the edge relative to the trigger accumulated
  separately for "even" and "odd" path (two TDC/interpolator phases, guess). Limits: |mean| < 5 ns,
  sigma < 50 ps, sigma ≠ 0 ("Trigger propagation delay measure rejected").
* Results: TriggerSystem+0xc0 = mean(even) [s]; DAT_00309a28 = (odd − even) in ps.
* Applied in FUN_000c21e4: trigger delay = DAT_00309aa0·1e-12 + setup delay +
  factoryTrigDelay[src] (+0x50, EEPROM, default 12.4 ns) − measuredTPD; time-stamp code
  FUN_000bf248/0xbf3ac subtracts DAT_00309a28 for the odd path.

### 6.4 Applying a trigger level (FUN_000b6a40 → FUN_000b6d34)
* DC / HF-REJ: `code = curve⁻¹(level_div)` of the curve selected by comparator, slope and coupling.
* AC / LF-REJ: `code = curveCPL⁻¹(0) + curveDC⁻¹(level) − curveDC⁻¹(0)`.
* unused comparator: code 0x3FFF (parked). EXT levels are divided by EXT attenuation (+0xb8).
* MTR418 control bits (dump FUN_000b630c): b10 _LINON, b9 _O2ON, b8 _O1ON, b7..6 _WINDHF
  (0 normal, 1 HF, 2 window), b5 _O2NEG, b4 _O1NEG, b3..0 coupling (0 LFREJ, 1 AC, 2 DC, +4 = 25 MHz
  BWL, 8 HFREJ, 9 VLFR).


## 7. Storage of calibration data

| Data | Where | Written by firmware? |
|---|---|---|
| Factory constants (Voff curves, attenuator factors, prop delays, EXT trigger curves, overload DACs, MST429 delay curves, C3→C2 square-wave delay, board ID/WO/test date) | acquisition-board **24C16 I2C EEPROM** (2 KB), PCD8584 bus 6, slaves 0xA0..0xAE; read once by FUN_0008ea20 into singleton FUN_0008ce04 (accessor FUN_0008cd28) | **No** — only through the raw `$$I2C` remote command (factory) |
| Auto-cal curves & work points (FE gain, DI gain/offset/delay, trigger thresholds, TPD, CAL BNC volt) | heap objects in DRAM | rebuilt at every power-up and on temperature/setup change |
| User/probe offsets, deskew | panel setup / probe objects | not calibration constants |

No code was found that stores calibration results in the CPU-board 32 kB NVRAM or flash.

### 7.1 PCD8584 / EEPROM access
Base pointer DAT_0030b620 = 0x23080000 (0x23410000 on model 0x0b) + 0x100·bus; S0 at +0, S1 at
+2. Init FUN_00105f44 (S1=0x80, own addr 0x55, S1=0xA0, clock 0x18, idle 0xC1); control codes
0xC5 start, 0xC4 rep-start, 0xC3 stop, 0xC1 idle (FUN_00105ef8). `i2c_read(bus, addrmode, dev,
buf, n)` FUN_00106008 (writes word address, rep-start read); `i2c_write` FUN_00106158.
EEPROM read = 8 × i2c_read(bus 6, mode 0, dev = blk<<1, buf+256·blk, 256). No checksum; valid if all
blocks read and board type ASCII "9614"/"9615"/"9616" is recognised.

### 7.2 EEPROM layout (all multi-byte fields little-endian; parser FUN_0008d8f8)
Header (FUN_0008d670): +0 board type (4 ASCII); +4 u16 test-SW version; +7 revision letter;
+8 u16 ECO; +0xA u16 WO year/no; +0xC u16 WO item; +0xE minute; +0xF hour; +0x10 day; +0x11 month;
+0x12 u16 year. Records from +0x14: 12-char tag + payload, tag table 0x8ecc0 {tag, index, size};
parsing stops at the first unknown tag (max 21).

| Tag | Size | Content (offsets from record start) | Consumer |
|---|---|---|---|
| "9614-3 A".."D" | 192 | 0x0C f32 trigger prop-delay corr [s]; 0x10 f32 validate prop-delay; 0x14 f32 atten 50Ω/10; 0x18 f32 1MΩ/10; 0x1C f32 1MΩ/100; 0x20 5×{u32 code, f32 V} VOFF2 (50Ω) high; 0x48 VOFF2 low; 0x70 VOFF1 (1MΩ) high; 0x98 VOFF1 low | FUN_0009b7a4 (Voff curves, V negated), FUN_0009b6cc (attenuation), FUN_0009ba04 / FUN_000c2a60 (prop delays) |
| "9614-3 E" | 88 | EXT: 0x0C/0x10 prop delays; 0x14 attenuation; 2×{code,V} at 0x18 trig+, 0x28 trig−, 0x38 vali+, 0x48 vali− | FUN_0009bb18 (EXT threshold curves) |
| "9614-3 STd1".."4" | 204 | MST429 delay: 6×{u32 code, f32 delay} at 0x0C pulse 10 ns, 0x3C pulse 100 ns, 0x6C interval 10 ns, 0x9C interval 100 ns | FUN_000c7b88 |
| "9615-3 OvlA".."E" | 20 | 0x0C overload DAC A, 0x10 DAC B | FUN_0009693c |
| "9615-3 S23D" | 16 | 0x0C f32 square-wave delay ch3→ch2 [s] | FUN_00077830 (C3C2SqwDelay default) |
| "9616-3 FU_A".."D" | 204 | as 9614-3 A plus 0x20 Reference Digitizer Gain DAC, 0x24 Hysteresis DAC, 0x28 Hysteresis DAC for 2 mV/div, Voff tables at 0x2C/0x54/0x7C/0xA4 | dump only (FUN_0008dcb4) |
| "9616-3 FU_E" | 96 | EXT for 9616: hysteresis DACs + 2-pt curves | dump only |
| "9616-3 F_EX" | 36 | "Fusion Extra": switch settings, TDC Gain DAC, DC generator Gain/Offset DAC, modified date/time | dump only (FUN_0008e770) |

(The LC584 acquisition board is a 9615-3 per 00_overview; records 9616-3 belong to a different
board variant and are not consumed by this firmware.)

---------------------------------------------------------------------------------------------------

## 8. What a replacement SoC must reproduce (summary)

1. Read the acquisition-board 24C16 (I2C, bus 6) and parse the tagged records (§7.2); build the
   Voff curves (5 points × {50Ω, 1MΩ} × {low, high} per channel), attenuation factors, prop delays,
   overload DACs, EXT trigger curves, MST429 delay curves, C3C2 square-wave delay.
2. Implement the curve / work-point machinery (§1.2): piecewise-linear code↔effect, inverse with
   clamp, servo `code += Δ·slope·damping`.
3. At power-up (and after ~20 min warm-up, on temperature change of the THAM reading, and on any
   setup change) run, in this order: FE gain curves (FEGO, 17 points, Voff steps as stimulus),
   DI delay (10 points, internal square wave), DI offset and DI gain (2 points each, 2 Voff
   levels, LSQ fit per ADC), FE gain work-point tune, trigger thresholds (binary search with
   MST429 CAL_TRIG/CAL_VALI comparator readback), trigger propagation delay (square wave, 10
   acquisitions, |mean|<5 ns, σ<50 ps).
4. In normal acquisition: FE gain code = FEgain⁻¹(range_factor / Vdiv), offset code =
   Voff⁻¹(user offset + gain→offset shift), DI codes = committed work points, trigger code from
   threshold curves, trigger delay corrected by factory + measured TPD.

## 9. Open questions

* Exact desired values for DI gain/offset work points (FUN_00093eb8 callers, FUN_000ca214 →
  digitizer vtbl+0x40 FUN_0009361c) — assumed 1/gain = 1, offset 0 (equalisation).
* Meaning of FE range-table byte [6] (attenuator index) and the "range factor" returned by the
  range object vtbl+0xc used in FUN_00098e24 (presumably EEPROM attenuation 50Ω/10, 1MΩ/10, 1MΩ/100).
* FE gain effect unit: inferred div/V at the HFE input (consistent with 12.5 div/V ↔ 80 mV/div
  in the square-wave messages), not proven.
* DI cal signal DAC (0x3441B800 ch 2): where it is used.
* MST429 CAL_TRIG/CAL_VALI/CAL_TRUE register semantics; "even/odd path" of TPD.
* Temperature unit (°C assumed) and scheduler unit (1.2e9 → 20 min assumed).
* Front-end FE modes 3/4 (fixed sensitivities 20 / 101.01 / 204.08 div/V, FUN_000991d8): which
  procedure uses mode 4; mode 3 is the digitizer G+O mode (FUN_0007ac08 → FUN_00075a20(…,3)).
* The 32 kB NVRAM location/usage was not found in the calibration code.
* 9616-3 hysteresis / reference-digitizer-gain DAC records: no consumer in this firmware.

