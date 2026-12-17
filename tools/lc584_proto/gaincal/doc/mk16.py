"""Builds the text of docs/12 section 11.16 (gain calibration of the channel 4 input, front-end frame 3) from the
JSON files of the runs, with the channel 2 and channel 3 inputs (frames 1 and 2) beside it.
usage: mk16.py  (run from the gaincal folder; prints the section)"""
import sys, json, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frag, mk12, mk15

K = 3
d2, cl2 = mk15.d1, mk15.cl1                     # the channel 2 input
d3, cl3 = mk15.d, mk15.cl                       # the channel 3 input
ld = lambda name: json.load(open(name))
d = ld(f'cal_frame{K}.json'); r1 = ld(f'cal_frame{K}_run1.json'); cl = ld(f'closure_frame{K}.json')
sq10 = ld(f'sqcheck_frame{K}.json'); sq1 = ld(f'sqcheck_frame{K}_0.02.json'); oc = ld(f'ocarry_frame{K}.json')
noise = ld(f'noise_frame{K}.json'); st1 = ld(f'adcstep_frame{K}.json'); st2 = ld(f'adcstep_frame{K}_0.1.json')
rep = ld(f'rep_frame{K}_0.002.json')
assert d['version'] == 4 and d['ok'] and d['errors'] == 0 and d['record'] == 4
mk12.d, mk12.cl = d, cl                         # codes(), closure() and stats() of mk12 read these
body, M, zeros, offset_fit, kstep, pairs, sqrow = mk12.body, mk15.M, mk15.zeros, mk15.offset_fit, mk15.kstep, mk15.pairs, mk15.sqrow
PH = {'a': 3, 'b': 0, 'c': 1, 'd': 2}           # ADC field -> sample of every four in a record
mean = lambda v: sum(v) / len(v)
sd = lambda v: (sum((x - mean(v)) ** 2 for x in v) / (len(v) - 1)) ** 0.5
f2 = lambda v: M(f'{v:+.2f}').replace('+0.00', '0.00').replace('−0.00', '0.00')
rng = lambda v: f'{f2(min(v))} to {f2(max(v))}'


def curve():
    c = d['curves']; z = zeros(d)
    out = ['  | Gain code | ×1 | Against channel 2, % | Against channel 3, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |',
           '  |---|---|---|---|---|---|---|---|']
    rel = {2: [], 3: []}
    for i, (code, s, i1) in enumerate(c['1']):
        th = [(x or {}).get('att', 1) for x in (i1, c['2'][i][2], c['5'][i][2])]
        thru = f'÷{th[0]}' if len(set(th)) == 1 else '; '.join(f'×{n} ÷{t}' for n, t in zip((1, 2, 5), th))
        r = {n: (s / x['curves']['1'][i][1] - 1) * 100 for n, x in ((2, d2), (3, d3))}
        for n in rel: rel[n].append((r[n], code))
        out.append(f'  | 0x{code:04X} | {s / 32:.2f} | {r[2]:+.1f} | {r[3]:+.1f} | '.replace('+0.0 ', '0.0 ').replace('-0.0 ', '0.0 ')
                   + f'{c["2"][i][1] / 32:.2f} | {c["5"][i][1] / 32:.2f} | {thru} | {z[i]:.0f} |')
    return body('\n'.join(out)), rel


def adcdev():
    """each ADC against the mean of the four in the settings from 10 mV to 200 mV/div, in %"""
    out = {x: [] for x in PH}
    for t in d['table']:
        if 0.01 <= t['vdiv'] <= 0.2:
            for x, i in PH.items(): out[x].append((t['adc'][i] / mean(t['adc']) - 1) * 100)
    return out


def bysize(j):
    g = {}
    for r in j['rows']: g.setdefault(r['want'], []).append(r['dev'])
    return {n: {x: mean([v[x] for v in vs]) for x in PH} for n, vs in g.items()}, g


def steptab():
    a, ga = bysize(st1); b, gb = bysize(st2); sizes = sorted(a)
    spread = lambda v: max(v.values()) - min(v.values())
    out = ['  | Step, counts | ' + ' | '.join(str(n) for n in sizes) + ' |', '  |' + '---|' * (len(sizes) + 1)]
    for x in 'abcd':
        out.append(f'  | {"ADC " if x == "a" else ""}{x} | ' + ' | '.join(f'{a[n][x]:+.2f}' for n in sizes) + ' |')
    out.append('  | Spread | ' + ' | '.join(f'{spread(a[n]):.2f}' for n in sizes) + ' |')
    out.append('  | Spread at 100 mV/div | ' + ' | '.join(f'{spread(b[n]):.2f}' for n in sizes) + ' |')
    again = max(max(v[x] for v in vs) - min(v[x] for v in vs) for g in (ga, gb) for vs in g.values() for x in PH)
    both = max(abs(a[n][x] - b[n][x]) for n in sizes for x in PH)
    return body('\n'.join(out)), a, b, again, both


def places():
    rows = [('÷10 against ÷1, first', r1['att10_f']), ('÷10 against ÷1, second', d['att10_f']),
            ('÷100 against ÷10, first', r1['att100_f']), ('÷100 against ÷10, second', d['att100_f'])]
    out = ['  | Run | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |', '  |' + '---|' * 9]
    for name, f in rows: out.append(f'  | {name} | ' + ' | '.join(f'{v:.4f}' for v in f) + ' |')
    return '\n'.join(out)


def reptab():
    out = ['  | Through | The 12 readings | Mean | sd |', '  |---|---|---|---|']; res = {}
    for m in (10, 100):
        rows = [r for r in rep if r[0] == m]; e = [r[7] for r in rows]; lev = rows[0][1]
        turns = ', '.join(' '.join(f2(r[7]) for r in rows if r[2] == k) for k in sorted({r[2] for r in rows}))
        out.append(f'  | ÷{m}, level 0x{lev:04X} | {turns} | {f2(mean(e))} | {sd(e):.2f} |')
        res[m] = (mean(e), sd(e), len(e), mean([r[5] for r in rows]), max(r[4] for r in rows))
    return '\n'.join(out), res


def line(f, v):
    return (f'{f / 1e3:.0f} kHz' if f < 1e6 else f'{f / 1e6:.1f} MHz') + f' {v:.1f}'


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


TEXT = '''### 11.16 Gain calibration with the CAL signal: the channel 4 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 4 BNC: front end 3, record channel 4
  (§11.8).
  - The same firmware (1213-1523), scripts, method and CAL levels as for channels 2 and 3 (§11.14, §11.15).
  - The instrument had been on for 3.5 hours.
  - The run has two parts. The first (`fecal.py 3`) stopped after 19 minutes in its last stage, at the check
    of 2 mV/div (below). The second (`fecal.py 3 --reuse --curves`, 22 minutes, no errors) took the trims and
    the gain curves of the first, measured the attenuators again and found the codes.
- **The result against the other two inputs [measured]:**

  | | Channel 4 input | Channel 3 input (§11.15) | Channel 2 input (§11.14) |
  |---|---|---|---|
  | ÷10 | @A10@ | @B10@ | @C10@ |
  | ÷100 against ÷10 | @A1000@ | @B1000@ | @C1000@ |
  | ÷100 | @A100@ | @B100@ | @C100@ |
  | Gain step ×2 | @X2@ | @Y2@ | @W2@ |
  | Gain step ×5 | @X5@ | @Y5@ | @W5@ |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | @G0@ to @G1@ | @H0@ to @H1@ | @I0@ to @I1@ |
  | Offset DAC, µV per step at the hybrid input | @K1@ | @L1@ | @N1@ |
  | Offset of the amplifier, mV | @OFF@ | @OFF3@ | @OFF2@ |
  | Offset code for 0 V on 0 counts, ×1 | @Z0@ to @Z1@ | @V0@ to @V1@ | @U0@ to @U1@ |

  - The three ÷10 factors lie within @SPR10@ % and the three ÷100 factors within @SPR100@ %.
  - The hybrids differ by up to 10 % at one gain code, and their offsets span @OSPAN@ mV. So each input needs
    its own gain codes and its own offset codes.
- **The four ADCs of the digitizer (record 4)**, ÷1, ×1, gain 0x1000, a step of 166 counts [measured]:

@ADCS@

  - The middle of the step: @MID0@ counts apart before, @MID1@ after. Three passes, as for the other records.
  - In the settings from 10 mV to 200 mV/div the four are @SP0@ to @SP1@ % apart, as on record 2. ADC a reads
    @DA@ % under the mean there, b @DB@ % and c @DC@ % over it, d @DD@ %: the same in all five settings.
- **The four ADCs against the size of the step [measured]** (`adcstep.py`). The same reading with steps of
  136 to 184 counts round the middle of the scale, at ÷1, ×1, gain 0x1000. Each ADC against the mean of the
  four, in %:

@STEPS@

  - **The trims make the four ADCs equal on the step that they were found on (166 counts), and only there.**
    At 160 counts, the size of the steps in the settings, they are @S160@ % apart, and at 136 counts @S136@ %.
  - It is not a matter of gain. The last row is the same test in the 100 mV/div setting (÷10, gain 0x2D9C):
    all figures agree within @BOTH@ %. Steps read two or three times agree within @AGAIN@ %.
  - So each ADC has its own curve over the scale. ADC a reads @A136@ counts less than the mean on a step of
    136 counts (levels of ±68) and the same as the mean at 166 (±83).
    - A third of a count is what the non-linearity of an 8-bit converter may be. Gain and offset trims
      cannot take it out, and nothing is wrong [inferred].
  - This answers the open point of §11.15. Record 2 was trimmed on 152 counts and has 0.1 % at 156 to 163
    counts. Record 3 was trimmed on 157 counts, inside the range of its settings, and has 0.02 to 0.04 %
    there [inferred for records 2 and 3; they were not put through this test].
  - The mean of the four ADCs has a curve of its own as well, which this test cannot show. A tenth of a
    count on a step of 160 is 0.06 %. About that is the floor of every figure of this method [inferred].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio, measured twice (first and second
  part of the run). The second is the one in use.

  | Ratio | Mean | The 8 runs | Scatter (sd) | First measurement | Its scatter |
  |---|---|---|---|---|---|
  | ÷10 against ÷1 | **@A10@** | @R10@ | @S10@ % | @F10@ | @FS10@ % |
  | ÷100 against ÷10 | **@A1000@** | @R100@ | @S100@ % | @F1000@ | @FS100@ % |

  - ÷100 = **@A100@** (first measurement: @F100@).
  - Two set-ups for each ratio, 4 runs each, from four starting places 2 counts apart: gain 0x0EA7 with
    level 0x3333 (@T10A@) and gain 0x2730 with 0x2333 (@T10B@) for ÷10; gain 0x2701 with 0x3FFF at ×1
    (@T100A@) and gain 0x182D with 0x3333 at ×5 (@T100B@) for ÷100 against ÷10.
  - The runs one by one, in the order of the set-ups and places:

@PLACES@

  - **The ÷10 runs come back place by place:** the second measurement repeats the first within @RB10@ %
    (sd of the differences @RD10@ %), while the 8 places are @RS10@ % apart. So that scatter is not noise. It
    belongs to the levels that a run touches: the curve of the ADCs again [inferred].
    - So the mean of 8 runs is not better than about 0.05 %. §11.14 and §11.15 took the scatter for noise and
      stated 0.02 to 0.025 %.
  - The ÷100 against ÷10 runs do not come back so well: differences up to @RB100@ % (sd @RD100@ %), about as
    much as the runs of one measurement differ. Why they scatter more than the ÷10 runs is [open].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

@CURVE@

  - ×1 runs from @C0@ to @C1@ counts per volt, a factor of @CF@ (channel 2: 14.4, channel 3: 13.7). The DAC
    acts between 0x0C00 and 0x3400 here too.
  - **×2 = @X2@** (@X2R@) and **×5 = @X5@** (@X5R@), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within @TOP@ %.
  - Against channel 2 the ×1 curve runs from @G2LO@ % (code 0x@G2LOC@) to @G2HI@ % (0x@G2HIC@), against channel 3
    from @G3LO@ % (0x@G3LOC@) to @G3HI@ % (0x@G3HIC@). The three hybrids agree within 2 % from 0x3400 up and
    differ most in the middle of the range.
- **The offset DAC [measured]:** @K1@ µV per step at the input of the hybrid (@K1R@ over the gain codes;
  ×2 @K2@, ×5 @K5@). Channels 2 and 3 have @N1@ and @L1@.
  - With the offset DAC at 0x1FFF the level is @OA@ counts − @OFFA@ mV × the hybrid sensitivity (within @ORES@
    counts over the ×1 curve). So this amplifier has @OFF@ mV of its own offset.
  - So the zero-offset code is far from 0x1FFF here: @Z0@ to @Z1@ at ×1 and @Z50@ to @Z51@ at ×5, about
    @ZD@ steps under it.
  - **The step from 0x1FFF to 0x2000 is a plain step on this channel:** @CARRY@ counts, against @PLAIN@ for the
    mean of the 14 other steps (sd @PLAINSD@). That is @CARRYR@ of a plain step.
    - Read at ÷10, ×5, gain 0x1000 (@OCS@ counts per volt), ground level on the BNC, 16 codes round the
      carry, @PASSES@ passes up and down (`ocarry.py 3 1000 32`).
    - The gain of 2 mV/div cannot be used for it here: with the zero @ZD@ steps away, the codes round 0x2000
      put the level off the scale.
    - So the heavy top bit of §11.15 (1.9 steps) belongs to the offset DAC of channel 3, not to the type.
- **A gain code for each setting [measured]**, columns as in §11.14:

@CODES@

  - "Check in the setting": 10 mV to 200 mV/div within @CHK@ %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are @CHKC@ counts at most.
  - 2 mV and 5 mV/div got no check in the setting in this run (noise, below). The closure test read 5 mV/div
    in the setting: @E5@ %.
  - The codes are @CD0@ to @CD1@ under those of channel 2 and @CE0@ to @CE1@ under those of channel 3.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

@CLOSURE@

  - All @N@ readings: @LO@ to @HI@ %, mean @MEAN@ %, rms @RMS@ % (channel 3: −0.12 to +0.11 %, rms 0.06 %;
    channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: @LEV@.
  - Mean by attenuator: @ATT@.
  - 2 mV/div through ÷1 with the 10 mV level is off the scale, as on the other inputs.
- **÷1 against ÷10 at one gain code, on the three inputs [measured]:** seven settings have both readings.

  | Input | ÷1 reading against ÷10 reading, mean, % | The seven | ÷10 by the tiles | ÷10 by the pairs |
  |---|---|---|---|---|
  | Channel 2 | @P2M@ | @P2R@ | @C10@ | @C10P@ |
  | Channel 3 | @P3M@ | @P3R@ | @B10@ | @B10P@ |
  | Channel 4 | @P4M@ | @P4R@ | @A10@ | @A10P@ |

  - "÷10 by the pairs": the factor that would bring the two readings together.
  - The mean of the three inputs is @PMEAN@ %. So the CAL levels, which all three share, are not the cause.
  - On channels 2 and 4 all seven pairs have one sign, and the two signs are opposite. So the gap belongs to
    the input: to its ÷10 factor by the tiles, or to its ADCs, which read the two steps of a pair at
    different levels.
    - §11.15 put the gap of channel 2 into its ÷10 factor. That stays possible. The curve of the ADCs
      explains a gap of this size as well, and the test above shows that it is there [inferred].
  - So the ÷10 factors are good to about 0.05 %. They and the codes were left as they are.
- **How well a reading at the gain of 2 mV/div repeats [measured]** (`rep.py 3`). The code 0x2D23, read 12
  times through each of two paths, in turns of four readings. Error in % against the table:

@REP@

  - There is no trend over the @REPT@ s after a change of the path. So one reading scatters by @REPSD@ % (sd)
    at this gain: @REPC@ counts on a step of 163.
  - The tuning of this code ended on one reading through ÷100, @TUNE@ %. The closure test read @CL100@ %. Both
    are single readings of this scatter.
  - **Between the two paths lie @REPD@ %**, more than the scatter leaves (@REPDS@ % for the difference of the
    two means). The code is right through ÷10 and @REP100@ % low through ÷100.
    - Channels 2 and 3 have @D2@ and @D3@ % there in the closure test, one reading each.
    - So the ÷100 factor is good to about 0.1 %. The code was left.
- **Noise at the gains of 2 mV and 5 mV/div [measured]** (`noise.py 3`), ground level on the BNC:

@NOISE@

  - Peaks: the largest single samples in 8 records of 20,000 samples. Lines: the largest in the spectrum of
    one record of 65,536 samples.
  - Through ÷1 the rms and the lines are those of channel 3 (4.6 counts rms at 2 mV/div).
  - The peaks are rare single samples. At 2 mV/div the record of 65,536 samples had @PK0@ to @PK1@ counts and
    the 8 records together @PKA@ to @PKB@ (channel 3: −42 to +77 in one record of 20,000 samples). So no
    difference between the two inputs shows in this.
  - Through ÷10 the lines and the peaks are gone. So they come in on the cable, as on the other inputs.
  - At 5 mV/div the step of 160 counts and peaks of 46 just fill the 254 counts of the scale. So it is a
    matter of chance whether a record touches the end. The check in the calibration run got no reading, the
    closure test got one.
  - **The first run stopped at the check of 2 mV/div.** The centring routine could not hold the level
    (`centre: stuck`), as in the first closure run of §11.15, and the run ended there.
    - Now the routine raises `gcal.Stuck`, and `Cal.stepm` takes that as a reading off the scale. After three
      attempts the setting goes without a check.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | @SQ10@ |
  | 20 mV/div: ÷1, level 0x2333 | @SQ1@ |

  - Mean over the plateau from 5 µs on: @SQ10M@ % and @SQ1M@ %. So the steady levels stand for the square wave
    on this input too.
  - This ÷10 path has no slow tail either. Both positions show a small excess right after the edge, as on
    channel 3: @SQ10A@ and @SQ1A@ % from 5 to 20 µs.
- **How exact [inferred]:** about 0.1 % against the CAL level of 1.000 V from 5 mV to 500 mV/div. About
  0.15 % at 2 mV/div and from 1 V/div up, where the ÷100 factor comes in. About 0.3 % in volts, as in §11.14.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 4 at 200 mV/div: front end 3 = 0x407E00, gain 0x@LG@, offset 0x20A8 (0 V at −2.5
  divisions). Record 4 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 4 reads −85
  to 85.
  - Channels 2 and 3 are as §11.14 and §11.15 left them, with their BNCs open. Front end 0 is untouched
    (0x107E00).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame3.json` (first part:
  `cal_frame3_run1.json`), `closure_frame3.json`, `sqcheck_frame3*.json`, `ocarry_frame3.json`,
  `noise_frame3.json`, `adcstep_frame3*.json`, `rep_frame3_0.002.json` and the logs of the runs.
  - Changed: `gcal.py` (`Stuck`; `Cal.stepm` as said above; new `Cal.look` for the noise of a record and
    `Cal.leave` for the state left), `oscan.py` (uses them).
  - New tests: `noise.py <frame>`, `adcstep.py <frame> [V/div]`, `rep.py <frame> [V/div]`.
- **Open:**
  - The channel 1 input. It needs the CAL cable on its BNC.
  - Whether to find the trims on a step of 160 counts, the size of the steps in the settings. `adcstep.py`
    on records 2 and 3 (each needs the cable on its BNC again).
  - The @REPD@ % between the ÷10 and the ÷100 reading at the gain of 2 mV/div.
  - The carry of the offset DAC at 0x2000 on channels 1 and 2, and the other carries.
  - The excess of @SQ1B@ to @SQ10B@ % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against @A10S@ and
    @A100@), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.'''


def values():
    A = [x['att'] for x in (d, d3, d2)]; f10, f100 = d['att10_f'], d['att100_f']
    c = d['curves']
    def steps(x):
        cc = x['curves']
        return [p[1] / q[1] for p, q in zip(cc['2'], cc['1'])], [p[1] / q[1] for p, q in zip(cc['5'], cc['1'])]
    (r2, r5), (t2, t5), (u2, u5) = steps(d), steps(d3), steps(d2)
    ctab, rel = curve(); S = [[x[1] for x in y['curves']['1']] for y in (d, d3, d2)]
    k1, k2, k5 = kstep(d, '1d'), kstep(d, '2'), kstep(d, '5'); l1 = kstep(d3, '1d'); n1 = kstep(d2, '1d')
    oa, ob, ores = offset_fit(d); _, ob3, _ = offset_fit(d3); _, ob2, _ = offset_fit(d2)
    Z = [[v for v in zeros(x) if v] for x in (d, d3, d2)]
    z5 = [x[2]['zero'] for x in c['5'] if x[2] and x[2].get('zero')]
    di = d['di']; msp = lambda r: max(r['mid'].values()) - min(r['mid'].values())
    sp = [t['adc_spread'] for t in d['table'] if 0.01 <= t['vdiv'] <= 0.2]; dev = adcdev()
    stab, sa, sb, again, both = steptab(); spread = lambda v: max(v.values()) - min(v.values())
    top = [abs(p[1] / q[1] - 1) * 100 for p, q in zip(c['1'], c['1d']) if p[1] and q[1] and (p[2] or {}).get('att') == 10]
    psd = lambda v: sd(v) / mean(v) * 100
    cfg = {}
    for key in ('10', '100'):
        for r in d['att_tiles'][key]: cfg.setdefault((key, r['gain']), []).extend(r['f'])
    tm = lambda key, g: f'{mean(cfg[(key, g)]):.4f}'
    dd10 = [(y / x - 1) * 100 for x, y in zip(r1['att10_f'], f10)]; dd100 = [(y / x - 1) * 100 for x, y in zip(r1['att100_f'], f100)]
    T = d['table']; cd = [p['code'] - q['code'] for p, q in zip(T, d2['table'])]; ce = [p['code'] - q['code'] for p, q in zip(T, d3['table'])]
    chk = [abs(t['direct_err']) for t in T if 0.01 <= t['vdiv'] <= 0.2]
    chkc = [abs(t['direct_err']) * t['direct_step'] / 100 for t in T if t['vdiv'] >= 0.5]
    st = mk12.stats(); P = [pairs(x) for x in (cl, cl3, cl2)]
    e5 = [x[5] for x in cl if x[0] == 0.005 and x[1] == 1]; e2 = {x[1]: x[5] for x in cl if x[0] == 0.002}
    gap = lambda x: [y[5] for y in x if y[0] == 0.002 and y[1] == 100][0] - [y[5] for y in x if y[0] == 0.002 and y[1] == 10][0]
    rtab, rr = reptab(); repd = rr[100][0] - rr[10][0]; repds = (rr[10][1] ** 2 / rr[10][2] + rr[100][1] ** 2 / rr[100][2]) ** 0.5
    w10, m10 = sqrow(sq10); w1, m1 = sqrow(sq1)
    carry, plain = oc['carry'], oc['plain']; ocs = [x[1] for x in c['5'] if x[0] == oc['gain']][0]
    zd = 0x1fff - mean(Z[0])
    a136 = sa[136]['a'] * 136 / 100
    # what the fixed text says
    assert all(len(p) == 7 for p in P) and max(P[2]) < 0 and min(P[0]) > 0, P
    assert di[-1]['steps']['a'] > 165.9 and len(di) == 4 and len(sp) == 5
    assert max(dev['a']) < 0 and min(dev['b']) > 0 and min(dev['c']) > 0 and all(max(v) - min(v) < 0.03 for v in dev.values()), dev
    assert abs(sa[166]['a']) < 0.01 and spread(sa[166]) < 0.02 and 0.3 < -a136 < 0.37, (sa[166], a136)
    assert max(top) < 0.35 and abs(ob2 - 32.6) < 0.3 and abs(ob3 + 5.1) < 0.3 and oc['gain'] == 0x1000 and oc['passes'] == 32
    assert abs(carry / plain - 1) * abs(plain) < oc['plain_sd'] and 600 < zd < 660
    assert max(abs(x) for x in dd10) < 0.04 and max(abs(x) for x in dd100) > 0.1
    assert 'direct_step' not in T[0] and 'direct_step' not in T[1] and len(e5) == 1 and 1 not in e2
    assert abs(repd) > 2.5 * repds and abs(rr[10][0]) < 0.03 and 0.08 < -rr[100][0] < 0.15 and rr[10][2] == rr[100][2] == 12
    assert max(abs(S[0][i] / S[j][i] - 1) for j in (1, 2) for i in range(13, 17)) < 0.02 and 0.09 < max(S[0][i] / S[j][i] - 1 for j in (1, 2) for i in range(17)) < 0.11
    assert abs(mean(f10) - A[0]['10']) < 2e-4 and abs(mean(f100) * A[0]['10'] - A[0]['100']) < 2e-3
    assert f'{T[0]["code"]:04X}' == '2D23' and f'{[t for t in T if t["vdiv"] == 0.1][0]["code"]:04X}' == '2D9C'
    assert 0.1 < w10[0] < 0.3 and 0.1 < w1[0] < 0.3 and max(abs(x) for x in w10[1:] + w1[1:]) < 0.12
    noise1 = [r for r in noise if r['vdiv'] == 0.005 and r['att'] == 1][0]; assert round(noise1['hi']) == 46
    a = A[0]
    rp = {'@A10@': f'{a["10"]:.4f}', '@B10@': f'{A[1]["10"]:.4f}', '@C10@': f'{A[2]["10"]:.4f}',
          '@A1000@': f'{a["100"] / a["10"]:.4f}', '@B1000@': f'{A[1]["100"] / A[1]["10"]:.4f}', '@C1000@': f'{A[2]["100"] / A[2]["10"]:.4f}',
          '@A100@': f'{a["100"]:.2f}', '@B100@': f'{A[1]["100"]:.2f}', '@C100@': f'{A[2]["100"]:.2f}', '@A10S@': f'{a["10"]:.3f}',
          '@SPR10@': f'{(max(x["10"] for x in A) / min(x["10"] for x in A) - 1) * 100:.2f}',
          '@SPR100@': f'{(max(x["100"] for x in A) / min(x["100"] for x in A) - 1) * 100:.2f}',
          '@X2@': f'{mean(r2):.3f}', '@Y2@': f'{mean(t2):.3f}', '@W2@': f'{mean(u2):.3f}',
          '@X5@': f'{mean(r5):.3f}', '@Y5@': f'{mean(t5):.3f}', '@W5@': f'{mean(u5):.3f}',
          '@X2R@': f'{min(r2):.3f} to {max(r2):.3f}', '@X5R@': f'{min(r5):.3f} to {max(r5):.3f}',
          '@G0@': f'{S[0][0] / 32:.2f}', '@G1@': f'{S[0][-1] / 32:.2f}', '@H0@': f'{S[1][0] / 32:.2f}', '@H1@': f'{S[1][-1] / 32:.2f}',
          '@I0@': f'{S[2][0] / 32:.2f}', '@I1@': f'{S[2][-1] / 32:.2f}',
          '@K1@': M(f'{k1[0]:.1f}'), '@L1@': M(f'{l1[0]:.1f}'), '@N1@': M(f'{n1[0]:.1f}'), '@K1R@': M(f'{k1[1]:.1f} to {k1[2]:.1f}'),
          '@K2@': M(f'{k2[0]:.1f}'), '@K5@': M(f'{k5[0]:.1f}'),
          '@OFF@': M(f'{ob:.1f}'), '@OFFA@': f'{abs(ob):.1f}', '@OFF3@': M(f'{ob3:+.1f}'), '@OFF2@': f'{ob2:+.1f}',
          '@OSPAN@': f'{max(ob, ob2, ob3) - min(ob, ob2, ob3):.0f}', '@OA@': f'{oa:.1f}', '@ORES@': f'{ores:.1f}',
          '@Z0@': f'{min(Z[0]):.0f}', '@Z1@': f'{max(Z[0]):.0f}', '@V0@': f'{min(Z[1]):.0f}', '@V1@': f'{max(Z[1]):.0f}',
          '@U0@': f'{min(Z[2]):.0f}', '@U1@': f'{max(Z[2]):.0f}', '@Z50@': f'{min(z5):.0f}', '@Z51@': f'{max(z5):.0f}', '@ZD@': f'{zd:.0f}',
          '@ADCS@': body(frag.adcs(d)), '@MID0@': f'{msp(di[0]):.2f}', '@MID1@': f'{msp(di[-1]):.2f}',
          '@SP0@': f'{min(sp):.2f}', '@SP1@': f'{max(sp):.2f}',
          '@DA@': f'{-mean(dev["a"]):.2f}', '@DB@': f'{mean(dev["b"]):.2f}', '@DC@': f'{mean(dev["c"]):.2f}', '@DD@': f2(mean(dev['d'])),
          '@STEPS@': stab, '@S160@': f'{spread(sa[160]):.2f}', '@S136@': f'{spread(sa[136]):.2f}', '@BOTH@': f'{both:.2f}',
          '@AGAIN@': f'{again:.2f}', '@A136@': f'{-a136:.2f}',
          '@R10@': f'{min(f10):.4f} to {max(f10):.4f}', '@R100@': f'{min(f100):.4f} to {max(f100):.4f}',
          '@S10@': f'{psd(f10):.3f}', '@S100@': f'{psd(f100):.3f}',
          '@F10@': f'{r1["att"]["10"]:.4f}', '@F1000@': f'{r1["att"]["100"] / r1["att"]["10"]:.4f}', '@F100@': f'{r1["att"]["100"]:.2f}',
          '@FS10@': f'{psd(r1["att10_f"]):.3f}', '@FS100@': f'{psd(r1["att100_f"]):.3f}',
          '@T10A@': tm('10', 0x0ea7), '@T10B@': tm('10', 0x2730), '@T100A@': tm('100', 0x2701), '@T100B@': tm('100', 0x182d),
          '@PLACES@': places(), '@RB10@': f'{max(abs(x) for x in dd10):.3f}', '@RD10@': f'{sd(dd10):.3f}',
          '@RS10@': f'{(max(f10) / min(f10) - 1) * 100:.2f}', '@RB100@': f'{max(abs(x) for x in dd100):.2f}', '@RD100@': f'{sd(dd100):.3f}',
          '@CURVE@': ctab, '@C0@': f'{min(S[0]):.0f}', '@C1@': f'{max(S[0]):.0f}', '@CF@': f'{max(S[0]) / min(S[0]):.1f}', '@TOP@': f'{max(top):.2f}',
          '@G2LO@': M(f'{min(rel[2])[0]:+.1f}'), '@G2LOC@': f'{min(rel[2])[1]:04X}', '@G2HI@': M(f'{max(rel[2])[0]:+.1f}'), '@G2HIC@': f'{max(rel[2])[1]:04X}',
          '@G3LO@': M(f'{min(rel[3])[0]:+.1f}'), '@G3LOC@': f'{min(rel[3])[1]:04X}', '@G3HI@': M(f'{max(rel[3])[0]:+.1f}'), '@G3HIC@': f'{max(rel[3])[1]:04X}',
          '@CARRYR@': f'{carry / plain:.2f}', '@CARRY@': M(f'{carry:.3f}'), '@PLAIN@': M(f'{plain:.3f}'),
          '@PLAINSD@': f'{oc["plain_sd"]:.3f}', '@PASSES@': str(oc['passes']), '@OCS@': f'{ocs:,.0f}',
          '@CODES@': mk12.codes(), '@CHK@': f'{max(chk):.2f}', '@CHKC@': f'{max(chkc):.2f}', '@E5@': f2(e5[0]),
          '@CD0@': str(-max(cd)), '@CD1@': str(-min(cd)), '@CE0@': str(-max(ce)), '@CE1@': str(-min(ce)),
          '@CLOSURE@': mk12.closure(), '@N@': str(st['n']), '@LO@': st['lo'], '@HI@': st['hi'], '@MEAN@': st['mean'],
          '@RMS@': st['rms'], '@LEV@': st['lev'], '@ATT@': st['att'],
          '@P4M@': M(f'{mean(P[0]):+.3f}'), '@P3M@': M(f'{mean(P[1]):+.3f}'), '@P2M@': M(f'{mean(P[2]):+.3f}'),
          '@P4R@': rng(P[0]), '@P3R@': rng(P[1]), '@P2R@': rng(P[2]), '@PMEAN@': f2(mean([mean(p) for p in P])),
          '@A10P@': f'{a["10"] * (1 + mean(P[0]) / 100):.4f}', '@B10P@': f'{A[1]["10"] * (1 + mean(P[1]) / 100):.4f}',
          '@C10P@': f'{A[2]["10"] * (1 + mean(P[2]) / 100):.4f}',
          '@REP@': rtab, '@REPT@': f'{max(rr[10][4], rr[100][4]):.0f}', '@REPSD@': f'{max(rr[10][1], rr[100][1]):.2f}',
          '@REPC@': f'{max(rr[10][1], rr[100][1]) * 163 / 100:.2f}', '@TUNE@': f2(T[0]['err']), '@CL100@': f2(e2[100]),
          '@REPD@': f'{abs(repd):.2f}', '@REPDS@': f'{repds:.2f}', '@REP100@': f'{-rr[100][0]:.2f}',
          '@D2@': f2(gap(cl2)), '@D3@': f2(gap(cl3)),
          '@NOISE@': noisetab(), '@PK0@': M(f'{noise[0]["min"] - noise[0]["mean"]:+.0f}'),
          '@PK1@': f'{noise[0]["max"] - noise[0]["mean"]:+.0f}', '@PKA@': M(f'{noise[0]["lo"]:+.0f}'), '@PKB@': f'{noise[0]["hi"]:+.0f}',
          '@SQ10@': ' | '.join(f2(v) for v in w10), '@SQ1@': ' | '.join(f2(v) for v in w1), '@SQ10M@': f2(m10), '@SQ1M@': f2(m1),
          '@SQ10A@': f2(w10[0]), '@SQ1A@': f2(w1[0]), '@SQ10B@': f'{max(w10[0], w1[0]):.2f}', '@SQ1B@': f'{min(w10[0], w1[0]):.2f}',
          '@LG@': f'{d["left"]["gain"]:04X}'}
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
