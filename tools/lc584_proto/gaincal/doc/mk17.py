"""Builds the text of docs/12 section 11.17 (gain calibration of the channel 1 input, front-end frame 0) from the
JSON files of the runs, with the other three inputs (frames 1 to 3) beside it.
usage: mk17.py  (run from the gaincal folder; prints the section)"""
import sys, json, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frag, mk12, mk15, mk16

K = 0
d4, cl4, d3, cl3, d2, cl2 = mk16.d, mk16.cl, mk16.d3, mk16.cl3, mk16.d2, mk16.cl2      # the channel 4, 3 and 2 inputs
ld = mk16.ld
d = ld(f'cal_frame{K}.json'); cl = ld(f'closure_frame{K}.json')
sq10 = ld(f'sqcheck_frame{K}.json'); sq1 = ld(f'sqcheck_frame{K}_0.02.json'); oc = ld(f'ocarry_frame{K}.json')
noise = ld(f'noise_frame{K}.json'); st1 = ld(f'adcstep_frame{K}.json'); st2 = ld(f'adcstep_frame{K}_0.1.json')
rep = ld(f'rep_frame{K}_0.002.json'); log = open(f'fecal{K}_v4.log').read()
assert d['version'] == 4 and d['ok'] and d['errors'] == 0 and d['record'] == 1 and d['trim160']
mk12.d, mk12.cl = d, cl                         # codes(), closure() and stats() of mk12 read these
body, M, zeros, offset_fit, kstep, pairs, sqrow = mk12.body, mk15.M, mk15.zeros, mk15.offset_fit, mk15.kstep, mk15.pairs, mk15.sqrow
PH, mean, sd, f2, rng, line, bysize = mk16.PH, mk16.mean, mk16.sd, mk16.f2, mk16.rng, mk16.line, mk16.bysize
OTHERS = ((4, d4), (3, d3), (2, d2))
p1 = lambda v: f'{v:+.1f}'.replace('+0.0', '0.0').replace('-0.0', '0.0')
spread = lambda v: max(v.values()) - min(v.values())


def curve():
    c = d['curves']; z = zeros(d)
    out = ['  | Gain code | ×1 | Against ch 4, % | ch 3, % | ch 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |',
           '  |---|---|---|---|---|---|---|---|---|']
    rel = {n: [] for n, _ in OTHERS}
    for i, (code, s, i1) in enumerate(c['1']):
        th = [(x or {}).get('att', 1) for x in (i1, c['2'][i][2], c['5'][i][2])]
        thru = f'÷{th[0]}' if len(set(th)) == 1 else '; '.join(f'×{n} ÷{t}' for n, t in zip((1, 2, 5), th))
        for n, x in OTHERS: rel[n].append(((s / x['curves']['1'][i][1] - 1) * 100, code))
        out.append(f'  | 0x{code:04X} | {s / 32:.2f} | ' + ' | '.join(p1(rel[n][-1][0]) for n, _ in OTHERS)
                   + f' | {c["2"][i][1] / 32:.2f} | {c["5"][i][1] / 32:.2f} | {thru} | {z[i]:.0f} |')
    return body('\n'.join(out)), rel


def adcdev():
    """each ADC against the mean of the four in the settings from 5 mV to 200 mV/div, in %"""
    out = {x: [] for x in PH}
    for t in d['table']:
        if 0.005 <= t['vdiv'] <= 0.2:
            for x, i in PH.items(): out[x].append((t['adc'][i] / mean(t['adc']) - 1) * 100)
    return out


def steptab():
    a, ga = bysize(st1); b, gb = bysize(st2); r4, _ = bysize(mk16.st1); sizes = sorted(a)
    assert sorted(b) == sizes == sorted(r4)
    out = ['  | Step, counts | ' + ' | '.join(str(n) for n in sizes) + ' |', '  |' + '---|' * (len(sizes) + 1)]
    for x in 'abcd':
        out.append(f'  | {"ADC " if x == "a" else ""}{x} | ' + ' | '.join(f'{a[n][x]:+.2f}' for n in sizes) + ' |')
    out.append('  | Spread | ' + ' | '.join(f'{spread(a[n]):.2f}' for n in sizes) + ' |')
    out.append('  | Spread at 100 mV/div | ' + ' | '.join(f'{spread(b[n]):.2f}' for n in sizes) + ' |')
    out.append('  | Spread on record 4 (§11.16) | ' + ' | '.join(f'{spread(r4[n]):.2f}' for n in sizes) + ' |')
    again = max(max(v[x] for v in vs) - min(v[x] for v in vs) for g in (ga, gb) for vs in g.values() for x in PH)
    both = max(abs(a[n][x] - b[n][x]) for n in sizes for x in PH)
    return body('\n'.join(out)), a, b, r4, again, both


def places():
    out = ['  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |', '  |' + '---|' * 9]
    for name, f in (('÷10 against ÷1', d['att10_f']), ('÷100 against ÷10', d['att100_f'])):
        out.append(f'  | {name} | ' + ' | '.join(f'{v:.4f}' for v in f) + ' |')
    return '\n'.join(out)


def reptab():
    out = ['  | Through | The 12 readings | Mean | sd |', '  |---|---|---|---|']; res = {}
    for m in (10, 100):
        rows = [r for r in rep if r[0] == m]; e = [r[7] for r in rows]; lev = rows[0][1]
        turns = ', '.join(' '.join(f2(r[7]) for r in rows if r[2] == k) for k in sorted({r[2] for r in rows}))
        out.append(f'  | ÷{m}, level 0x{lev:04X} | {turns} | {f2(mean(e))} | {sd(e):.2f} |')
        res[m] = (mean(e), sd(e), len(e), mean([r[5] for r in rows]), max(r[4] for r in rows))
    return '\n'.join(out), res


def noisetab():
    out = ['  | Gain of | Through | rms, counts | rms at the hybrid, mV | Peaks from the mean, counts | Largest lines, counts |',
           '  |---|---|---|---|---|---|']
    for r in noise:
        t = [x for x in d['table'] if x['vdiv'] == r['vdiv']][0]; assert t['code'] == r['gain'] and t['step'] == r['step']
        name = f'{frag.vd(r["vdiv"])}/div (×{r["step"]}, 0x{r["gain"]:04X})' if r['att'] == 1 else ''
        ln = [x for x in r['lines'] if x[1] >= 1.0][:4] or r['lines'][:2]
        lo = M(f'{r["lo"]:+.0f}')
        out.append(f'  | {name} | ÷{r["att"]} | {r["rms"]:.2f} | {r["rms"] / t["Sh_target"] * 1000:.2f} | '
                   f'{lo} to {r["hi"]:+.0f} | ' + ', '.join(line(*x) for x in ln) + ' |')
    return '\n'.join(out)


def allcodes():
    """the gain codes of the four inputs, two tables of six settings"""
    T = [(n, x['table']) for n, x in ((1, d), (2, d2), (3, d3), (4, d4))]; out = []
    for n, t in T: assert [(r['vdiv'], r['att'], r['step']) for r in t] == [(r['vdiv'], r['att'], r['step']) for r in d['table']]
    for lo in (0, 6):
        t0 = d['table'][lo:lo + 6]
        out += ['  | V/div | ' + ' | '.join(frag.vd(t['vdiv']) for t in t0) + ' |', '  |' + '---|' * 7,
                '  | Path | ' + ' | '.join(f'÷{t["att"]}' + (f' ×{t["step"]}' if t['step'] != 1 else '') for t in t0) + ' |']
        out += [f'  | Channel {n} | ' + ' | '.join(f'0x{r["code"]:04X}' for r in t[lo:lo + 6]) + ' |' for n, t in T]
        out.append('')
    return '\n'.join(out[:-1])


def cstat(c):
    e = [x[5] for x in c]
    return M(f'{min(e):+.2f} to {max(e):+.2f} %, rms {(sum(x * x for x in e) / len(e)) ** 0.5:.2f} %')


def adcspr(x):
    v = [t['adc_spread'] for t in x['table'] if t['vdiv'] <= 0.2 and 'adc_spread' in t]
    return f'{min(v):.2f} to {max(v):.2f}'


TEXT = '''### 11.17 Gain calibration with the CAL signal: the channel 1 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 1 BNC: front end 0, record channel 1
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for the other three inputs (§11.14 to
    §11.16).
  - The instrument had been on for about 5 hours. One run (`fecal.py 0 --trim160`), 25 minutes, no errors and no
    stop.
  - **New: the ADC trims are found on a step of 160 counts** (`--trim160`), the size of the steps in the
    settings. By §11.16 the trims make the four ADCs equal only on the size of step that they are found on.
  - This is the last of the four inputs. All four have gain codes now (table below).
- **The result against the other three inputs [measured]:**

  | | Channel 1 input | Channel 4 (§11.16) | Channel 3 (§11.15) | Channel 2 (§11.14) |
  |---|---|---|---|---|
  | ÷10 | @A10@ | @B10@ | @C10@ | @E10@ |
  | ÷100 against ÷10 | @A1000@ | @B1000@ | @C1000@ | @E1000@ |
  | ÷100 | @A100@ | @B100@ | @C100@ | @E100@ |
  | Gain step ×2 | @X2@ | @Y2@ | @W2@ | @Q2@ |
  | Gain step ×5 | @X5@ | @Y5@ | @W5@ | @Q5@ |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | @G0@ to @G1@ | @H0@ to @H1@ | @I0@ to @I1@ | @J0@ to @J1@ |
  | Offset DAC, µV per step at the hybrid input | @K1@ | @L1@ | @N1@ | @R1@ |
  | Offset of the amplifier, mV | @OFF@ | @OFF4@ | @OFF3@ | @OFF2@ |
  | Offset code for 0 V on 0 counts, ×1 | @Z0@ to @Z1@ | @V0@ to @V1@ | @U0@ to @U1@ | @T0@ to @T1@ |
  | Offset DAC: the step into 0x2000, in plain steps | @CARRYR@ | @CARRY4@ | @CARRY3@ | – |
  | ADC trims found on a step of, counts | @TS1@ | @TS4@ | @TS3@ | @TS2@ |
  | The four ADCs in the settings to 200 mV/div, % apart | @AS1@ | @AS4@ | @AS3@ | @AS2@ |

  - The four ÷10 factors lie within @SPR10@ % and the four ÷100 factors within @SPR100@ %. This input has the
    largest of both.
  - Two hybrids differ by up to @HMAX@ % at one gain code (below), and the offsets of the four amplifiers span
    @OSPAN@ mV. So each input needs its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 1)**, ÷1, ×1, gain 0x1000, a step of 160 counts [measured]:

@ADCS@

  - The middle of the step: @MID0@ counts apart before, @MID1@ after. Three passes, as for the other records.
  - The amplitude code 0x@TAMP@ gives the step of 160 counts. The plain run would have used 0x@TAMP0@, a step
    of @TSTEP0@ counts: the gain of this hybrid at 0x1000 puts it there. So on this input the option changed
    little. On channels 2, 3 and 4 the plain step was @TS2@, @TS3@ and @TS4@ counts.
  - **In the settings from 5 mV to 200 mV/div the four are @SP0@ to @SP1@ % apart**, against 0.1 % on records
    2 and 4. No ADC is more than @DEVMAX@ % from the mean of the four there.
- **The four ADCs against the size of the step [measured]** (`adcstep.py 0`), as in §11.16: steps of 136 to
  184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the four,
  in %:

@STEPS@

  - **The four are closest at 160 counts, the step of the trims:** @S160@ % apart there, @S136@ % at 136 counts
    and @S184@ % at 184. Record 4, trimmed on 166 counts, has its least at 166 (last row). So the place of
    the least follows the step of the trims, as §11.16 inferred.
  - The row "at 100 mV/div" is the same test in that setting (÷10, gain 0x@G100@): all figures agree within
    @BOTH@ %. Steps read two or three times agree within @AGAIN@ %.
  - The curves of the single ADCs show here too: on a step of 184 counts (levels of ±92) ADC d reads @D184@
    counts less than the mean and b @B184@ counts more.
  - So the steps that the calibration reads, 155 to 165 counts, are the same on the four ADCs within
    0.03 %. A signal of another size still meets the curves: up to @SPC@ counts between two ADCs on the
    steps tried. A table for each ADC could take that out [open].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured once.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **@A10@** | @R10@ | @S10@ % |
  | ÷100 against ÷10 | **@A1000@** | @R100@ | @S100@ % |

  - ÷100 = **@A100@**.
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x@T10AG@ with
    level 0x@T10AL@ (@T10A@) and gain 0x@T10BG@ with 0x@T10BL@ (@T10B@) for ÷10; gain 0x@T100AG@ with 0x@T100AL@ at ×1
    (@T100A@) and gain 0x@T100BG@ with 0x@T100BL@ at ×5 (@T100B@) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

@PLACES@

  - By §11.16 the scatter of such runs is not all noise, so the factors are good to about 0.05 % (÷10) and
    0.1 % (÷100), as on the other inputs [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

@CURVE@

  - ×1 runs from @C0@ to @C1@ counts per volt, a factor of @CF@ (channel 2: 14.4, channel 3: 13.7, channel 4:
    13.5). The DAC acts between 0x0C00 and 0x3400 here too.
  - **×2 = @X2@** (@X2R@) and **×5 = @X5@** (@X5R@), the same at all 17 codes.
  - The @NTOP@ top points of ×1, taken through ÷1 as well, agree within @TOP@ %. The largest is at 0x@TOPC@,
    where the ÷1 reading is a step of @TOPSTEP@ counts under @TOPPP@ counts of noise peak to peak. The others
    agree within @TOP6@ %. The table has the ÷10 readings.
  - Against channel 4 the ×1 curve runs from @G4LO@ % (code 0x@G4LOC@) to @G4HI@ % (0x@G4HIC@), against channel 3
    from @G3LO@ % (0x@G3LOC@) to @G3HI@ % (0x@G3HIC@), against channel 2 from @G2LO@ % (0x@G2LOC@) to @G2HI@ %
    (0x@G2HIC@).
    - **So two hybrids differ by up to @HMAX@ % at one gain code.** §11.16 had 10 % from three inputs.
    - This hybrid is the highest of the four from 0x1000 to 0x1800 and the lowest from 0x2400 to 0x3400. The
      four agree within 2 % from 0x3800 up.
- **The offset DAC [measured]:** @K1@ µV per step at the input of the hybrid (@K1R@ over the gain codes;
  ×2 @K2@, ×5 @K5@). Channels 2, 3 and 4 have @R1@, @N1@ and @L1@.
  - With the offset DAC at 0x1FFF the level is @OA@ counts − @OFFA@ mV × the hybrid sensitivity (within @ORES@
    counts over the ×1 curve). So this amplifier has @OFF@ mV of its own offset.
  - The zero-offset code is @Z0@ to @Z1@ at ×1 and @Z50@ to @Z51@ at ×5: @ZDLO@ to @ZDHI@ steps under 0x1FFF.
  - **The step from 0x1FFF to 0x2000 is @CARRYR@ plain steps on this channel:** @CARRY@ counts, against @PLAIN@
    for the mean of the 14 other steps (sd @PLAINSD@).
    - Read at ÷10, ×5, gain 0x@OCG@ (@OCS@ counts per volt), ground level on the BNC, 16 codes round the
      carry, @PASSES@ passes up and down (`ocarry.py 0 @OCGL@ @PASSES@`). The levels lie at @OL0@ to @OL1@ counts
      there.
    - The gain of 2 mV/div cannot be used here either: the zero is about @ZD5@ steps away, and a step is 1
      count at that gain.
    - So three offset DACs have three weights of that bit: @CARRY3@ (channel 3), @CARRYR@ (channel 1) and
      @CARRY4@ (channel 4) plain steps. Here the excess is @CEX@ µV at the hybrid: @CEXC@ counts at the gain of
      2 mV/div. Channel 2 is not measured.
- **A gain code for each setting [measured]**, columns as in §11.14:

@CODES@

  - "Check in the setting": 5 mV to 200 mV/div within @CHK@ %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are @CHKC@ counts at most.
  - 2 mV/div got no check in the setting: a step of 160 counts and the noise peaks at that gain (below) do
    not fit the scale. The code was tuned through ÷100.
  - 5 mV/div got its check in this run (@E5D@ %). On channel 4 it got none.
  - The codes of this input minus those of channel 4: @X4HI@ at 2 mV/div to @X4LO@ at 10 V/div. Minus those of
    channel 3: @X3HI@ to @X3LO@. Minus those of channel 2: @X2HI@ to @X2LO@. The curves cross, so there is no
    single sign.
- **The gain codes of the four inputs [measured]**, for 32 counts per division at 100 MS/s on four channels
  (§11.14 to this section):

@ALL@

- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

@CLOSURE@

  - All @N@ readings: @LO@ to @HI@ %, mean @MEAN@ %, rms @RMS@ %.
    - Channel 4: @CS4@. Channel 3: @CS3@.
      Channel 2: @CS2@.
  - Mean by level: @LEV@.
  - Mean by attenuator: @ATT@.
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the four inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 1 | @P1M@ | @P1R@ | @A10@ | @A10P@ |
  | Channel 2 | @P2M@ | @P2R@ | @E10@ | @E10P@ |
  | Channel 3 | @P3M@ | @P3R@ | @C10@ | @C10P@ |
  | Channel 4 | @P4M@ | @P4R@ | @B10@ | @B10P@ |

  - This input has no gap, like channel 3.
  - The mean of the four inputs is @PMEAN@ %. So the CAL levels are not the cause of the gaps of channels 2
    and 4, as §11.16 said from three inputs.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 0`). The code 0x@C2MV@, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

@REP@

  - There is no trend over the @REPT@ s after a change of the path. One reading scatters by @REPSD@ % (sd) at
    this gain: @REPC@ counts on a step of 163.
  - **The two paths agree here:** @REPD@ % between the two means, where the scatter leaves @REPDS@ %. So this
    input does not have the 0.10 % of channel 4 between the ÷10 and the ÷100 reading.
  - The mean of the 24 readings is @REPALL@ %. The tuning ended on one reading of @TUNE@ % through ÷100. So the
    code is one or two steps of the gain DAC low (a step is 0.03 % there). It was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 0`), ground level on the BNC:

@NOISE@

  - Peaks and lines as in §11.16: the largest single samples in 8 records of 20,000 samples, the largest
    lines in the spectrum of one record of 65,536 samples.
  - Through ÷1 the rms is a little under that of channel 4 (@N4A@ counts at 2 mV/div, @N4B@ at 5 mV/div). The
    lines at 12 and 40 MHz are there as well.
  - Through ÷10 the lines and the rare peaks are gone. So they come in on the cable, as on the other inputs.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | @SQ10@ |
  | 20 mV/div: ÷1, level 0x2333 | @SQ1@ |

  - Mean over the plateau from 5 µs on: @SQ10M@ % and @SQ1M@ %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has a tail, as that of channel 2:** the step is @SQ10A@ % short from 5 to 20 µs after the
    edge and @SQ10B@ % short up to 50 µs, and right after that. Channel 2 has 0.48 and 0.10 % (§11.14).
  - Through ÷1 there is no tail, and no excess: @SQ1A@ % from 5 to 20 µs.
  - So the inputs go in pairs. Channels 1 and 2 have the tail through ÷10 and nothing through ÷1. Channels 3
    and 4 have an excess of 0.13 to 0.28 % in both positions and no tail.
    - A tail through ÷10 alone points at the compensation of that divider [inferred].
- **How exact [inferred]:** as on the other inputs. About 0.1 % against the CAL level of 1.000 V from 5 mV
  to 500 mV/div. About 0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 %
  in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    tail of the ÷10 path is not corrected: from 100 mV to 500 mV/div the first 20 µs after an edge read
    @SQ10A@ % short. The ÷100 path was not put through that test.
- **State left:** channel 1 at 200 mV/div: front end 0 = 0x107E00, gain 0x@LG@, offset 0x21B3 (0 V at −2.5
  divisions). Record 1 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 1 reads −83
  to 84.
  - Channels 2, 3 and 4 are as §11.14 to §11.16 left them, with their BNCs open.
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame0.json`, `closure_frame0.json`,
  `sqcheck_frame0*.json`, `ocarry_frame0.json`, `noise_frame0.json`, `adcstep_frame0*.json`,
  `rep_frame0_0.002.json` and the logs of the runs.
  - Changed: `fecal.py` has the option `--trim160` (stage 1 sets the amplitude DAC for a step of 160 counts
    before it finds the trims; the result file says `trim160`).
  - New: `pre.py` prints the front-end words and the range of two records of every channel. It changes no
    setting.
- **Open:**
  - Records 2, 3 and 4 with trims found on 160 counts, and `adcstep.py` on records 2 and 3. Each needs the
    cable on its BNC again.
  - The curve of each ADC for steps of other sizes: a table for each ADC.
  - The tail of the ÷10 path of this channel and of channel 2, and the ÷100 paths.
  - The carry of the offset DAC at 0x2000 on channel 2, and the other carries on all four.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against @A10S@ and
    @A100@), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.'''


def values():
    X = (d, d4, d3, d2); A = [x['att'] for x in X]; f10, f100 = d['att10_f'], d['att100_f']
    c = d['curves']
    def steps(x):
        cc = x['curves']
        return [p[1] / q[1] for p, q in zip(cc['2'], cc['1'])], [p[1] / q[1] for p, q in zip(cc['5'], cc['1'])]
    G2, G5 = zip(*[steps(x) for x in X]); r2, r5 = G2[0], G5[0]
    ctab, rel = curve(); S = [[x[1] for x in y['curves']['1']] for y in X]; CODE = [x[0] for x in c['1']]
    k1, k2, k5 = kstep(d, '1d'), kstep(d, '2'), kstep(d, '5'); KS = [kstep(x, '1d')[0] for x in X]
    oa, ob, ores = offset_fit(d); OB = [offset_fit(x)[1] for x in X]
    Z = [[v for v in zeros(x) if v] for x in X]
    z5 = [x[2]['zero'] for x in c['5'] if x[2] and x[2].get('zero')]
    di = d['di']; msp = lambda r: max(r['mid'].values()) - min(r['mid'].values())
    sp = [t['adc_spread'] for t in d['table'] if 0.005 <= t['vdiv'] <= 0.2]; dev = adcdev()
    stab, sa, sb, s4, again, both = steptab()
    tops = [((p[1] / q[1] - 1) * 100, p[0], q[2]) for p, q in zip(c['1'], c['1d']) if p[1] and q[1] and (p[2] or {}).get('att') == 10]
    top = max(tops, key=lambda t: abs(t[0])); top6 = max(abs(t[0]) for t in tops if t is not top)
    psd = lambda v: sd(v) / mean(v) * 100
    cfg = {}
    for key in ('10', '100'):
        for r in d['att_tiles'][key]: cfg.setdefault((key, r['step'], r['gain'], r['amp']), []).extend(r['f'])
    (c10a, c10b), (c100a, c100b) = [[k for k in cfg if k[0] == key] for key in ('10', '100')]
    T = d['table']; diff = {n: [(p['code'] - q['code'], p['vdiv']) for p, q in zip(T, x['table'])] for n, x in OTHERS}
    chk = [abs(t['direct_err']) for t in T if 0.005 <= t['vdiv'] <= 0.2]
    chkc = [abs(t['direct_err']) * t['direct_step'] / 100 for t in T if t['vdiv'] >= 0.5]
    st = mk12.stats(); P = [pairs(x) for x in (cl, cl4, cl3, cl2)]
    rtab, rr = reptab(); repd = rr[100][0] - rr[10][0]; repds = (rr[10][1] ** 2 / rr[10][2] + rr[100][1] ** 2 / rr[100][2]) ** 0.5
    repall = mean([r[7] for r in rep])
    w10, m10 = sqrow(sq10); w1, m1 = sqrow(sq1)
    carry, plain = oc['carry'], oc['plain']; ocs = [x[1] for x in c['5'] if x[0] == oc['gain']][0]
    car = lambda o: o['carry'] / o['plain']
    lev = [mean(v) for v in oc['levels'].values()]
    zd = [0x1fff - v for v in Z[0] + z5]
    t2mv = T[0]; zd5 = 0x1fff - [x[2]['zero'] for x in c['5'] if x[0] == 0x3000][0]
    cex = (carry / plain - 1) * abs(k5[0])
    hmax = max(max(S[i][n] / S[j][n] for i in range(4) for j in range(4)) - 1 for n in range(17)) * 100
    trim = re.search(r'trim step of 160 counts: amplitude code (\w+) \(code (\w+) gave ([\d.]+) counts\)', log)
    tsz = [round(mean(list(x['di'][-1]['steps'].values()))) for x in X]
    n4 = {(r['vdiv'], r['att']): r['rms'] for r in mk16.noise}
    d184 = sa[184]['d'] * 184 / 100; b184 = sa[184]['b'] * 184 / 100
    # what the fixed text says
    assert all(len(p) == 7 for p in P) and abs(mean(P[0])) < 0.02 and abs(mean(P[2])) < 0.02, P
    assert len(di) == 4 and len(sp) == 6 and max(sp) < 0.035 and tsz == [160, 166, 152, 157], (sp, tsz)
    assert A[0]['10'] == max(a['10'] for a in A) and A[0]['100'] == max(a['100'] for a in A)
    assert min(sa, key=lambda n: spread(sa[n])) == 160 and min(sb, key=lambda n: spread(sb[n])) == 160
    assert min(s4, key=lambda n: spread(s4[n])) == 166 and spread(sa[160]) < 0.04
    assert 0.4 < -d184 < 0.55 and 0.25 < b184 < 0.35 and max(spread(sa[n]) * n / 100 for n in sa) < 0.8, (d184, b184)
    assert len(tops) == 7 and top[1] == 0x3000 and len(c10a) == 4 and c10a[1] == 1 and c100a[1] == 1 and c100b[1] == 5
    assert oc['gain'] == 0x1800 and oc['passes'] == 32 and len(oc['levels']) == 16 and 1.3 < car(oc) < 1.7
    assert abs(car(mk15.oc) - 1.9) < 0.06 and abs(car(mk16.oc) - 0.93) < 0.01
    assert 'direct_step' not in T[0] and 'direct_step' in T[1] and 'direct_step' not in d4['table'][1] and t2mv['through'] == 100
    for n in (4, 3, 2): assert max(diff[n])[1] == 0.002 and min(diff[n])[1] == 10, diff[n]
    assert abs(repd) < 1.5 * repds and rr[10][2] == rr[100][2] == 12 and -0.08 < repall < -0.03 and -0.08 < t2mv['err'] < -0.03
    assert max(abs(S[i][n] / S[j][n] - 1) for i in range(4) for j in range(4) for n in range(14, 17)) < 0.02
    for n in range(17):
        hi = CODE[n] in (0x1000, 0x1400, 0x1800); lo = 0x2400 <= CODE[n] <= 0x3400
        assert not hi or S[0][n] == max(s[n] for s in S), hex(CODE[n])
        assert not lo or S[0][n] == min(s[n] for s in S), hex(CODE[n])
    assert -0.8 < w10[0] < -0.6 and -0.2 < w10[1] < -0.1 and max(abs(x) for x in w10[2:] + w1) < 0.09, (w10, w1)
    assert abs(mean(f10) - A[0]['10']) < 2e-4 and abs(mean(f100) * A[0]['10'] - A[0]['100']) < 2e-3
    assert cstat(cl4) == '−0.14 to +0.07 %, rms 0.04 %' and cstat(cl2) == '−0.10 to +0.03 %, rms 0.04 %', (cstat(cl4), cstat(cl2))
    assert n4[(0.002, 1)] > noise[0]['rms'] and n4[(0.005, 1)] > [r for r in noise if r['vdiv'] == 0.005 and r['att'] == 1][0]['rms']
    assert all(any(abs(x[0] - f) < 2e5 for x in noise[0]['lines'][:4]) for f in (12e6, 40e6))
    assert d['left']['vdiv'] == 0.2 and d['left']['word'] == 0x107e00
    a = A[0]; fa = lambda x, key: f'{x[key]:.4f}'; cm = lambda k: f'{mean(cfg[k]):.4f}'
    ext = lambda n, f: M(f'{f(diff[n])[0]:+d}')
    rp = {'@A10@': fa(a, '10'), '@B10@': fa(A[1], '10'), '@C10@': fa(A[2], '10'), '@E10@': fa(A[3], '10'),
          '@A1000@': f'{a["100"] / a["10"]:.4f}', '@B1000@': f'{A[1]["100"] / A[1]["10"]:.4f}',
          '@C1000@': f'{A[2]["100"] / A[2]["10"]:.4f}', '@E1000@': f'{A[3]["100"] / A[3]["10"]:.4f}',
          '@A100@': f'{a["100"]:.2f}', '@B100@': f'{A[1]["100"]:.2f}', '@C100@': f'{A[2]["100"]:.2f}', '@E100@': f'{A[3]["100"]:.2f}',
          '@A10S@': f'{a["10"]:.3f}',
          '@SPR10@': f'{(max(x["10"] for x in A) / min(x["10"] for x in A) - 1) * 100:.2f}',
          '@SPR100@': f'{(max(x["100"] for x in A) / min(x["100"] for x in A) - 1) * 100:.2f}',
          '@X2@': f'{mean(r2):.3f}', '@Y2@': f'{mean(G2[1]):.3f}', '@W2@': f'{mean(G2[2]):.3f}', '@Q2@': f'{mean(G2[3]):.3f}',
          '@X5@': f'{mean(r5):.3f}', '@Y5@': f'{mean(G5[1]):.3f}', '@W5@': f'{mean(G5[2]):.3f}', '@Q5@': f'{mean(G5[3]):.3f}',
          '@X2R@': f'{min(r2):.3f} to {max(r2):.3f}', '@X5R@': f'{min(r5):.3f} to {max(r5):.3f}',
          '@G0@': f'{S[0][0] / 32:.2f}', '@G1@': f'{S[0][-1] / 32:.2f}', '@H0@': f'{S[1][0] / 32:.2f}', '@H1@': f'{S[1][-1] / 32:.2f}',
          '@I0@': f'{S[2][0] / 32:.2f}', '@I1@': f'{S[2][-1] / 32:.2f}', '@J0@': f'{S[3][0] / 32:.2f}', '@J1@': f'{S[3][-1] / 32:.2f}',
          '@K1@': M(f'{KS[0]:.1f}'), '@L1@': M(f'{KS[1]:.1f}'), '@N1@': M(f'{KS[2]:.1f}'), '@R1@': M(f'{KS[3]:.1f}'),
          '@K1R@': M(f'{k1[1]:.1f} to {k1[2]:.1f}'), '@K2@': M(f'{k2[0]:.1f}'), '@K5@': M(f'{k5[0]:.1f}'),
          '@OFF@': M(f'{ob:.1f}'), '@OFFA@': f'{abs(ob):.1f}', '@OFF4@': M(f'{OB[1]:+.1f}'), '@OFF3@': M(f'{OB[2]:+.1f}'),
          '@OFF2@': M(f'{OB[3]:+.1f}'), '@OSPAN@': f'{max(OB) - min(OB):.0f}', '@OA@': f'{oa:.1f}', '@ORES@': f'{ores:.1f}',
          '@Z0@': f'{min(Z[0]):.0f}', '@Z1@': f'{max(Z[0]):.0f}', '@V0@': f'{min(Z[1]):.0f}', '@V1@': f'{max(Z[1]):.0f}',
          '@U0@': f'{min(Z[2]):.0f}', '@U1@': f'{max(Z[2]):.0f}', '@T0@': f'{min(Z[3]):.0f}', '@T1@': f'{max(Z[3]):.0f}',
          '@Z50@': f'{min(z5):.0f}', '@Z51@': f'{max(z5):.0f}', '@ZDLO@': f'{min(zd):.0f}', '@ZDHI@': f'{max(zd):.0f}', '@ZD5@': f'{zd5:.0f}',
          '@CARRYR@': f'{car(oc):.2f}', '@CARRY4@': f'{car(mk16.oc):.2f}', '@CARRY3@': f'{car(mk15.oc):.1f}',
          '@TS1@': str(tsz[0]), '@TS4@': str(tsz[1]), '@TS3@': str(tsz[2]), '@TS2@': str(tsz[3]),
          '@AS1@': adcspr(d), '@AS4@': adcspr(d4), '@AS3@': adcspr(d3), '@AS2@': adcspr(d2),
          '@HMAX@': f'{hmax:.0f}',
          '@ADCS@': body(frag.adcs(d)), '@MID0@': f'{msp(di[0]):.2f}', '@MID1@': f'{msp(di[-1]):.2f}',
          '@TAMP@': trim.group(1).upper(), '@TAMP0@': trim.group(2).upper(), '@TSTEP0@': trim.group(3),
          '@SP0@': f'{min(sp):.2f}', '@SP1@': f'{max(sp):.2f}', '@DEVMAX@': f'{max(abs(v) for x in dev.values() for v in x):.2f}',
          '@STEPS@': stab, '@S160@': f'{spread(sa[160]):.2f}', '@S136@': f'{spread(sa[136]):.2f}', '@S184@': f'{spread(sa[184]):.2f}',
          '@BOTH@': f'{both:.2f}', '@AGAIN@': f'{again:.2f}', '@G100@': f'{st2["gain"]:04X}',
          '@D184@': f'{-d184:.2f}', '@B184@': f'{b184:.2f}', '@SPC@': f'{max(spread(sa[n]) * n / 100 for n in sa):.1f}',
          '@R10@': f'{min(f10):.4f} to {max(f10):.4f}', '@R100@': f'{min(f100):.4f} to {max(f100):.4f}',
          '@S10@': f'{psd(f10):.3f}', '@S100@': f'{psd(f100):.3f}',
          '@T10AG@': f'{c10a[2]:04X}', '@T10AL@': f'{c10a[3]:04X}', '@T10A@': cm(c10a),
          '@T10BG@': f'{c10b[2]:04X}', '@T10BL@': f'{c10b[3]:04X}', '@T10B@': cm(c10b),
          '@T100AG@': f'{c100a[2]:04X}', '@T100AL@': f'{c100a[3]:04X}', '@T100A@': cm(c100a),
          '@T100BG@': f'{c100b[2]:04X}', '@T100BL@': f'{c100b[3]:04X}', '@T100B@': cm(c100b),
          '@PLACES@': places(),
          '@CURVE@': ctab, '@C0@': f'{min(S[0]):.0f}', '@C1@': f'{max(S[0]):.0f}', '@CF@': f'{max(S[0]) / min(S[0]):.1f}',
          '@NTOP@': 'seven', '@TOP@': f'{abs(top[0]):.2f}', '@TOPC@': f'{top[1]:04X}', '@TOPSTEP@': f'{top[2]["step"]:.0f}',
          '@TOPPP@': f'{top[2]["pp"]:.0f}', '@TOP6@': f'{top6:.2f}',
          '@CARRY@': M(f'{carry:.3f}'), '@PLAIN@': M(f'{plain:.3f}'), '@PLAINSD@': f'{oc["plain_sd"]:.3f}',
          '@PASSES@': str(oc['passes']), '@OCS@': f'{ocs:,.0f}', '@OCG@': f'{oc["gain"]:04X}', '@OCGL@': f'{oc["gain"]:x}',
          '@OL0@': M(f'{max(lev):.1f}'), '@OL1@': M(f'{min(lev):.1f}'), '@CEX@': f'{cex:.0f}',
          '@CEXC@': f'{cex * 1e-6 * t2mv["Sh_target"]:.1f}',
          '@CODES@': mk12.codes(), '@CHK@': f'{max(chk):.2f}', '@CHKC@': f'{max(chkc):.2f}', '@E5D@': f2(T[1]['direct_err']),
          '@X4HI@': ext(4, max), '@X4LO@': ext(4, min), '@X3HI@': ext(3, max), '@X3LO@': ext(3, min),
          '@X2HI@': ext(2, max), '@X2LO@': ext(2, min), '@ALL@': allcodes(),
          '@CLOSURE@': mk12.closure(), '@N@': str(st['n']), '@LO@': st['lo'], '@HI@': st['hi'], '@MEAN@': st['mean'],
          '@RMS@': st['rms'], '@LEV@': st['lev'], '@ATT@': st['att'],
          '@CS4@': cstat(cl4), '@CS3@': cstat(cl3), '@CS2@': cstat(cl2),
          '@P1M@': M(f'{mean(P[0]):+.3f}'), '@P4M@': M(f'{mean(P[1]):+.3f}'), '@P3M@': M(f'{mean(P[2]):+.3f}'),
          '@P2M@': M(f'{mean(P[3]):+.3f}'), '@P1R@': rng(P[0]), '@P4R@': rng(P[1]), '@P3R@': rng(P[2]), '@P2R@': rng(P[3]),
          '@PMEAN@': f2(mean([mean(p) for p in P])),
          '@A10P@': f'{a["10"] * (1 + mean(P[0]) / 100):.4f}', '@B10P@': f'{A[1]["10"] * (1 + mean(P[1]) / 100):.4f}',
          '@C10P@': f'{A[2]["10"] * (1 + mean(P[2]) / 100):.4f}', '@E10P@': f'{A[3]["10"] * (1 + mean(P[3]) / 100):.4f}',
          '@C2MV@': f'{t2mv["code"]:04X}', '@REP@': rtab, '@REPT@': f'{max(rr[10][4], rr[100][4]):.0f}',
          '@REPSD@': f'{max(rr[10][1], rr[100][1]):.2f}', '@REPC@': f'{max(rr[10][1], rr[100][1]) * 163 / 100:.2f}',
          '@REPD@': f'{abs(repd):.2f}', '@REPDS@': f'{repds:.2f}', '@REPALL@': f2(repall), '@TUNE@': f2(t2mv['err']),
          '@NOISE@': noisetab(), '@N4A@': f'{n4[(0.002, 1)]:.2f}', '@N4B@': f'{n4[(0.005, 1)]:.2f}',
          '@SQ10@': ' | '.join(f2(v) for v in w10), '@SQ1@': ' | '.join(f2(v) for v in w1), '@SQ10M@': f2(m10), '@SQ1M@': f2(m1),
          '@SQ10A@': f'{-w10[0]:.2f}', '@SQ10B@': f'{-w10[1]:.2f}', '@SQ1A@': f2(w1[0]),
          '@LG@': f'{d["left"]["gain"]:04X}'}
    for n in (4, 3, 2):
        lo, hi = min(rel[n]), max(rel[n])
        rp.update({f'@G{n}LO@': M(f'{lo[0]:+.1f}'), f'@G{n}LOC@': f'{lo[1]:04X}', f'@G{n}HI@': M(f'{hi[0]:+.1f}'), f'@G{n}HIC@': f'{hi[1]:04X}'})
    return rp


def build():
    rp = values()
    t = TEXT
    for k, v in sorted(rp.items(), key=lambda kv: -len(kv[0])):
        assert k in t, k
        t = t.replace(k, v)
    assert '@' not in t, [x for x in t.split('\n') if '@' in x]
    return t


if __name__ == '__main__':
    t = build(); print(t)
    bad = [(i, len(x)) for i, x in enumerate(t.split('\n'), 1) if len(x) > 120]
    if bad: print('** over 120 columns:', bad, file=sys.stderr)
