"""Builds the text of docs/12 section 11.15 (gain calibration of the channel 3 input, front-end frame 2) from the
JSON files of the run, with the channel 2 input (frame 1) beside it.
usage: mk15.py  (run from the gaincal folder; prints the section)"""
import sys, json, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frag, mk12

K = 2
d1, cl1 = mk12.d, mk12.cl                       # the channel 2 input
d = json.load(open(f'cal_frame{K}.json')); cl = json.load(open(f'closure_frame{K}.json'))
sq10 = json.load(open(f'sqcheck_frame{K}.json')); sq1 = json.load(open(f'sqcheck_frame{K}_0.02.json'))
oc = json.load(open(f'ocarry_frame{K}.json'))
assert d['version'] == 4 and d['ok'] and d['errors'] == 0 and d['record'] == 2
mk12.d, mk12.cl = d, cl                         # codes(), closure() and stats() of mk12 read these
body = mk12.body
M = lambda s: s.replace('-', '−')


def zeros(x):
    c = x['curves']; out = []
    for i, r in enumerate(c['1']):
        z = c['1d'][i][2].get('zero') if c['1d'][i][2] else None
        if z is None and r[2]: z = r[2].get('zero')
        out.append(z)
    return out


def curve():
    c, c1 = d['curves'], d1['curves']; z = zeros(d)
    out = ['  | Gain code | ×1 | Against channel 2, % | ×2 | ×5 | Level through | Zero-offset code, ×1 |', '  |---|---|---|---|---|---|---|']
    rel = []
    for i, (code, s, i1) in enumerate(c['1']):
        th = [(x or {}).get('att', 1) for x in (i1, c['2'][i][2], c['5'][i][2])]
        thru = f'÷{th[0]}' if len(set(th)) == 1 else '; '.join(f'×{n} ÷{t}' for n, t in zip((1, 2, 5), th))
        r = (s / c1['1'][i][1] - 1) * 100; rel.append((r, code))
        out.append(f'  | 0x{code:04X} | {s / 32:.2f} | {r:+.1f} | '.replace('+0.0 ', '0.0 ').replace('-0.0 ', '0.0 ') + f'{c["2"][i][1] / 32:.2f} | {c["5"][i][1] / 32:.2f} | {thru} | {z[i]:.0f} |')
    return body('\n'.join(out)), rel


def offset_fit(x):
    """level with the offset DAC at 0x1FFF = a counts + b volts x hybrid sensitivity, over the x1 curve"""
    p = [(r[1], -(r[2]['zero'] - 0x1fff) * r[2]['k']) for r in x['curves']['1'] if r[2] and r[2].get('zero') and r[2].get('k')]
    n = len(p); sx = sum(q[0] for q in p); sy = sum(q[1] for q in p); sxx = sum(q[0] ** 2 for q in p); sxy = sum(q[0] * q[1] for q in p)
    b = (n * sxy - sx * sy) / (n * sxx - sx * sx); a = (sy - b * sx) / n
    return a, b * 1000, max(abs(y - a - b * s) for s, y in p)


def kstep(x, key):
    v = [r[2]['k'] / r[1] * 1e6 for r in x['curves'][key] if r[2] and r[2].get('k')]
    return sum(v) / len(v), min(v), max(v)


def pairs(c):
    """error through /1 minus error through /10 for the settings that have both"""
    by = {}
    for v, m, _, _, _, e in c: by.setdefault(v, {})[m] = e
    return [r[1] - r[10] for r in by.values() if 1 in r and 10 in r]


def sqrow(s):
    st = sum(s['steady']) / 2
    return [(h - l) / st * 100 - 100 for h, l in zip(s['high'], s['low'])], s['amp'] / st * 100 - 100


TEXT = '''### 11.15 Gain calibration with the CAL signal: the channel 3 input (2026-12-14)

- **Set-up:** as in §11.14, with the CAL cable moved to the channel 3 BNC: front end 2, record channel 2
  (§11.7).
  - The same firmware (1213-1523), scripts and method: steps between the two steady levels of the CAL BNC,
    each read at four places 2 counts apart, 4 s wait after a change of the amplitude DAC, ratios by tiles.
  - The CAL levels are the table of §11.14. They belong to the source, so they were not measured again.
  - The instrument had been on for 2.4 hours. The run (`fecal.py 2`) took 26 minutes and had no errors.
- **The result against channel 2 [measured]:**

  | | Channel 3 input | Channel 2 input (§11.14) | Difference |
  |---|---|---|---|
  | ÷10 | @A10@ | @B10@ | @D10@ % |
  | ÷100 against ÷10 | @A1000@ | @B1000@ | @D1000@ % |
  | ÷100 | @A100@ | @B100@ | @D100@ % |
  | Gain step ×2 | @X2@ | @Y2@ | @DX2@ % |
  | Gain step ×5 | @X5@ | @Y5@ | @DX5@ % |
  | Gain DAC at ×1, 0x0000 to 0x3FFF, div/V | @G0@ to @G1@ | @H0@ to @H1@ | @GLO@ to @GHI@ % by code |
  | Offset DAC, µV per step at the hybrid input | @K1@ | @L1@ | |
  | Offset of the amplifier, mV | @OFF@ | @OFF1@ | |
  | Offset code for 0 V on 0 counts, ×1 | @Z0@ to @Z1@ | @W0@ to @W1@ | |

  - The two hybrids differ by a few percent in every figure, and the attenuators by 0.05 to 0.2 %. So each
    input needs its own factors and its own gain codes.
- **The four ADCs of the digitizer (record 2)**, ÷1, ×1, gain 0x1000, a step of 152 counts [measured]:

@ADCS@

  - The middle of the step: @MID0@ counts apart before, @MID1@ after. Three passes, as for record 3.
  - In the settings from 5 mV to 200 mV/div the four agree within @SP0@ to @SP1@ % (record 3: 0.02 to 0.04 %).
    ADCs a and c read about 0.05 % over the mean there and b and d about 0.05 % under it, the same in all six
    settings. That is 0.08 counts on a step of 160, or 1.5 codes of the gain trim.
    - The trim step is 152 counts high and the steps of the settings 156 to 163. A difference of 0.08 counts
      between the curves of the ADCs over those 4 counts at each end would explain it. Not tested [open].
- **Attenuators [measured]:** tiles as in §11.14, 8 runs for each ratio.

  | Ratio | Mean | The 8 runs | Scatter (sd) |
  |---|---|---|---|
  | ÷10 against ÷1 | **@A10@** | @R10@ | @S10@ % |
  | ÷100 against ÷10 | **@A1000@** | @R100@ | @S100@ % |

  - ÷100 = **@A100@**. Each mean is good to about 0.025 %, ÷100 to 0.035 %.
  - Two set-ups for each ratio, 4 runs each: gain 0x1081 with level 0x3333 (@T10A@) and gain 0x27AE with
    0x2333 (@T10B@) for ÷10; gain 0x2782 with 0x3FFF at ×1 (@T100A@) and gain 0x191C with 0x3333 at ×5
    (@T100B@) for ÷100 against ÷10. The set-ups differ by 0.05 and 0.07 %, inside the scatter.
  - The closure test below agrees with the ÷10 figure within 0.01 %.
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

@CURVE@

  - ×1 runs from @C0@ to @C1@ counts per volt, a factor of @CF@ (channel 2: 14.4). The DAC acts between 0x0C00
    and 0x3400 here too.
  - **×2 = @X2@** (@X2R@) and **×5 = @X5@** (@X5R@), the same at all 17 codes.
  - The eight top points of ×1, taken through ÷1 as well, agree within @TOP@ %.
  - "Against channel 2": the ×1 curve of this hybrid over that of §11.14. It runs from @GLO@ % (code
    0x@GLOC@) to @GHI@ % (code 0x@GHIC@). So one curve with a factor for each channel would not do.
- **The offset DAC [measured]:** @K1@ µV per step at the input of the hybrid (@K1R@ over the gain codes;
  ×2 @K2@, ×5 @K5@). That is the figure of channel 2 within 0.2 %.
  - With the offset DAC at 0x1FFF the level is @OA@ counts − @OFFA@ mV × the hybrid sensitivity (within @ORES@
    counts over the ×1 curve). So this amplifier has @OFF@ mV of its own offset, against @OFF1@ mV on channel
    2, and the digitizer 1 count.
  - So the zero-offset code stays near 0x1FFF: @Z0@ to @Z1@ at ×1 and @Z50@ to @Z51@ at ×5.
  - **The step from 0x1FFF to 0x2000 is @CARRYR@ plain steps.** Read at the gain of 2 mV/div through ÷10, ground
    level on the BNC, 16 codes round the carry, @PASSES@ passes up and down (`ocarry.py`): @CARRY@ counts, against
    @PLAIN@ for the mean of the 14 other steps (sd @PLAINSD@). So the top bit weighs about @EXTRA@ step
    (@EXTRAUV@ µV) too much. The zero of this channel lies at that carry.
- **A gain code for each setting [measured]**, columns as in §11.14:

@CODES@

  - "Check in the setting": 5 mV to 200 mV/div within 0.04 %. From 500 mV/div up the largest level gives 64
    counts or less; the errors are 0.25 counts at most.
  - 2 mV/div has no check in the setting, as on channel 2 (noise, below).
  - Against channel 2 the codes differ by @CD0@ to @CD1@. One code is about 0.03 % of gain, so the two inputs
    are up to 7 % apart at one code.
- **Closure test [measured]**, as in §11.14. Level code: step in counts, error in % against the table:

@CLOSURE@

  - All @N@ readings: @LO@ to @HI@ %, mean @MEAN@ %, rms @RMS@ % (channel 2: −0.10 to +0.03 %, rms 0.04 %).
  - Mean by level: @LEV@.
  - Mean by attenuator: @ATT@.
  - The code of 1 V/div reads 0.09 and 0.12 % low and the code of 2 mV/div 0.09 and 0.11 % high: about 3 gain
    codes each. They were not tuned again. The other ten settings are within 0.06 %.
  - **÷1 against ÷10 at one gain code:** @NP@ settings have both readings. Here the ÷1 reading is @PM@ % from the
    ÷10 reading on average (@PR@). On channel 2 it is @QM@ % on average, and under it in all seven.
    - The CAL levels are the same table in both tests, and the hybrid sees the same step in both readings. So
      the gap of channel 2 is not in the levels. It is in the ÷10 factor of channel 2: the closure readings
      there want @B10C@, the tiles gave @B10@ and the check without tiles 9.850 [inferred].
    - So that factor is good to 0.05 %, not 0.02 %. The codes of channel 2 that were tuned through another
      attenuator position carry it. That is inside the 0.1 % stated in §11.14.
- **2 mV/div through ÷1 cannot be read with the 10 mV level [measured]:** the record touches the end of the
  scale, as on channel 2.
  - Ground level on the BNC, ÷1, ×5, gain 0x2D66 (16,000 counts per volt): 4.6 counts rms (0.29 mV). Single
    peaks reach −42 to +77 counts from the mean in a record of 20,000 samples.
    - Lines at 12.000 MHz and 40.0 MHz of 2.2 counts each (0.14 mV), at 20 and 24 MHz of 1.0 and at 8 MHz of
      0.7.
  - Through ÷10: 3.0 counts rms, peaks of 13 counts, and the lines are gone (40 MHz: 0.4 counts). So the
    lines and the peaks come in on the cable, as in §11.14.
  - The step of 162 counts and these peaks do not fit into the 254 counts of the scale.
  - **The first closure run stopped at this combination.** A record that touches the end of the scale counts
    as off, and the mean of a record moves by a count or two from one record to the next there. So the
    centring routine got readings that contradicted each other, and gave up.
    - Now it forgets what it had and reads again, up to three times. The closure test notes a combination
      that it cannot centre and goes on to the next one.
  - The offset DAC is in order in this setting (`oscan.py`, `orelax.py`, `odrive.py`):
    - The level follows the code by −1.0 count per step.
    - After a jump of the code the first record, 0.12 s later, has the final level within 1 count. That holds
      for jumps from far off the scale at either end too.
    - After 0.4 s of the 1 V square wave in this setting (60 times the scale) the ground level is 3 counts low
      at 0.12 s and within 1 count after 0.6 s.
- **The square wave against the steady levels [measured]**, plateau in windows after the edge, in % of the
  steady step:

  | Window, µs | 5–20 | 20–50 | 50–100 | 100–150 | 150–200 | 200–300 | 300–400 | 400–490 |
  |---|---|---|---|---|---|---|---|---|
  | 200 mV/div: ÷10, level 0x3FFF | @SQ10@ |
  | 20 mV/div: ÷1, level 0x2333 | @SQ1@ |

  - Mean over the plateau from 5 µs on: @SQ10M@ % and @SQ1M@ %. So the steady levels stand for the square wave
    on this input too.
  - **This ÷10 path has no slow tail.** Channel 2 is 0.5 % short from 5 to 20 µs after the edge (§11.14).
  - Both positions show a small excess right after the edge instead: +0.15 and +0.28 % from 5 to 20 µs.
    Channel 2 through ÷1 has +0.03 % there with the same source. So the excess is in this channel [inferred].
- **How exact [inferred]:** as in §11.14. About 0.1 % against the CAL level of 1.000 V (0.12 % at 2 mV and
  1 V/div), and about 0.3 % in volts.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    excess after an edge is not corrected.
- **State left:** channel 3 at 200 mV/div: front end 2 = 0x107E00, gain 0x2511, offset 0x22F1 (0 V at −2.5
  divisions). Record 2 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 2 reads −85
  to 83.
  - Channel 2 is as §11.14 left it (front end 1 = 0x407E00, gain 0x251F, offset 0x2593, its trims). Its BNC
    is open now. Front ends 0 and 3 are untouched (0x107E00, 0x407600).
- **Software:** `tools/lc584_proto/gaincal/`, with the results `cal_frame2.json`, `closure_frame2.json`,
  `sqcheck_frame2*.json`, `ocarry_frame2.json` and the logs of the runs.
  - Changed: `Cal.centre()` in `gcal.py` and the loop of `closure.py`, as said above.
  - New tests: `oscan.py` (level and noise against the offset code at 2 mV/div), `orelax.py` (level after a
    jump of the offset DAC), `odrive.py` (level after an overdrive), `ocarry.py` (steps of the offset DAC
    round 0x2000).
- **Open:**
  - The channel 4 and channel 1 inputs.
  - The carry of the offset DAC on the other channels, and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step).
  - The excess of 0.15 to 0.28 % in the first 20 µs after an edge on this channel.
  - The points of §11.14 stay open: the bend of the CAL level, the EEPROM factors (here against @A10S@ and
    @A100@), the settings from 500 mV/div up, the calibration in the firmware, the other rates and modes.'''


def build():
    a, b = d['att'], d1['att']; f10, f100 = d['att10_f'], d['att100_f']
    pc = lambda x, y: M(f'{(x / y - 1) * 100:+.2f}')
    c, c1 = d['curves'], d1['curves']
    r2 = [p[1] / q[1] for p, q in zip(c['2'], c['1'])]; r5 = [p[1] / q[1] for p, q in zip(c['5'], c['1'])]
    s2 = [p[1] / q[1] for p, q in zip(c1['2'], c1['1'])]; s5 = [p[1] / q[1] for p, q in zip(c1['5'], c1['1'])]
    x2, x5, y2, y5 = (sum(v) / len(v) for v in (r2, r5, s2, s5))
    ctab, rel = curve(); glo, ghi = min(rel), max(rel)
    s = [x[1] for x in c['1']]; t = [x[1] for x in c1['1']]
    k1, k2, k5 = kstep(d, '1d'), kstep(d, '2'), kstep(d, '5'); l1 = kstep(d1, '1d')
    oa, ob, ores = offset_fit(d); _, ob1, _ = offset_fit(d1)
    z, w = [v for v in zeros(d) if v], [v for v in zeros(d1) if v]
    z5 = [x[2]['zero'] for x in c['5'] if x[2] and x[2].get('zero')]
    di = d['di']; msp = lambda r: max(r['mid'].values()) - min(r['mid'].values())
    sp = [t_['adc_spread'] for t_ in d['table'] if 0.005 <= t_['vdiv'] <= 0.2]
    top = [abs(p[1] / q[1] - 1) * 100 for p, q in zip(c['1'], c['1d']) if p[1] and q[1] and (p[2] or {}).get('att') == 10]
    sd = lambda v: (sum((x - sum(v) / len(v)) ** 2 for x in v) / (len(v) - 1)) ** 0.5 / (sum(v) / len(v)) * 100
    cfg = {}
    for key in ('10', '100'):
        for r in d['att_tiles'][key]: cfg.setdefault((key, r['gain']), []).extend(r['f'])
    tm = lambda key, g: f'{sum(cfg[(key, g)]) / len(cfg[(key, g)]):.4f}'
    cd = [p['code'] - q['code'] for p, q in zip(d['table'], d1['table'])]
    st = mk12.stats(); p, q = pairs(cl), pairs(cl1)
    f2 = lambda v: M(f'{v:+.2f}')
    rng = lambda v: f'{f2(min(v))} to {f2(max(v))}'
    w10, m10 = sqrow(sq10); w1, m1 = sqrow(sq1)
    carry, plain = oc['carry'], oc['plain']
    rep = {'@A10@': f'{a["10"]:.4f}', '@B10@': f'{b["10"]:.4f}', '@D10@': pc(a['10'], b['10']),
           '@A1000@': f'{a["100"] / a["10"]:.4f}', '@B1000@': f'{b["100"] / b["10"]:.4f}',
           '@D1000@': pc(a['100'] / a['10'], b['100'] / b['10']),
           '@A100@': f'{a["100"]:.2f}', '@B100@': f'{b["100"]:.2f}', '@D100@': pc(a['100'], b['100']), '@A10S@': f'{a["10"]:.3f}',
           '@X2@': f'{x2:.3f}', '@Y2@': f'{y2:.3f}', '@DX2@': M(f'{(x2 / y2 - 1) * 100:+.1f}'),
           '@X5@': f'{x5:.3f}', '@Y5@': f'{y5:.3f}', '@DX5@': M(f'{(x5 / y5 - 1) * 100:+.1f}'),
           '@X2R@': f'{min(r2):.3f} to {max(r2):.3f}', '@X5R@': f'{min(r5):.3f} to {max(r5):.3f}',
           '@G0@': f'{s[0] / 32:.2f}', '@G1@': f'{s[-1] / 32:.2f}', '@H0@': f'{t[0] / 32:.2f}', '@H1@': f'{t[-1] / 32:.2f}',
           '@GLO@': M(f'{glo[0]:+.1f}'), '@GHI@': M(f'{ghi[0]:+.1f}'), '@GLOC@': f'{glo[1]:04X}', '@GHIC@': f'{ghi[1]:04X}',
           '@K1@': M(f'{k1[0]:.1f}'), '@L1@': M(f'{l1[0]:.1f}'), '@K1R@': M(f'{k1[1]:.1f} to {k1[2]:.1f}'),
           '@K2@': M(f'{k2[0]:.1f}'), '@K5@': M(f'{k5[0]:.1f}'),
           '@OFF@': M(f'{ob:.1f}'), '@OFFA@': f'{abs(ob):.1f}', '@OFF1@': f'{ob1:+.1f}',
           '@OA@': f'{oa:.1f}', '@ORES@': f'{ores:.1f}',
           '@Z0@': f'{min(z):.0f}', '@Z1@': f'{max(z):.0f}', '@W0@': f'{min(w):.0f}', '@W1@': f'{max(w):.0f}',
           '@Z50@': f'{min(z5):.0f}', '@Z51@': f'{max(z5):.0f}',
           '@ADCS@': body(frag.adcs(d)), '@MID0@': f'{msp(di[0]):.2f}', '@MID1@': f'{msp(di[-1]):.2f}',
           '@SP0@': f'{min(sp):.2f}', '@SP1@': f'{max(sp):.2f}',
           '@R10@': f'{min(f10):.4f} to {max(f10):.4f}', '@R100@': f'{min(f100):.4f} to {max(f100):.4f}',
           '@S10@': f'{sd(f10):.3f}', '@S100@': f'{sd(f100):.3f}',
           '@T10A@': tm('10', 0x1081), '@T10B@': tm('10', 0x27ae), '@T100A@': tm('100', 0x2782), '@T100B@': tm('100', 0x191c),
           '@CURVE@': ctab, '@C0@': f'{min(s):.0f}', '@C1@': f'{max(s):.0f}', '@CF@': f'{max(s) / min(s):.1f}', '@TOP@': f'{max(top):.1f}',
           '@CARRYR@': f'{carry / plain:.1f}', '@CARRY@': M(f'{carry:.2f}'), '@PLAIN@': M(f'{plain:.2f}'),
           '@PLAINSD@': f'{oc["plain_sd"]:.2f}', '@PASSES@': str(oc['passes']), '@EXTRA@': f'{carry / plain - 1:.1f}',
           '@EXTRAUV@': f'{(carry / plain - 1) * abs(k5[0]):.0f}',
           '@CODES@': mk12.codes(), '@CD0@': M(f'{min(cd):+d}'), '@CD1@': f'{max(cd):+d}',
           '@CLOSURE@': mk12.closure(), '@N@': str(st['n']), '@LO@': st['lo'], '@HI@': st['hi'], '@MEAN@': st['mean'],
           '@RMS@': st['rms'], '@LEV@': st['lev'], '@ATT@': st['att'],
           '@NP@': str(len(p)), '@PM@': f2(sum(p) / len(p)), '@PR@': rng(p), '@QM@': f2(sum(q) / len(q)),
           '@B10C@': f'{b["10"] * (1 + sum(q) / len(q) / 100):.3f}',
           '@SQ10@': ' | '.join(f2(v) for v in w10), '@SQ1@': ' | '.join(f2(v) for v in w1), '@SQ10M@': f2(m10), '@SQ1M@': f2(m1)}
    assert len(p) == len(q) == 7 and max(q) < 0 and min(top) >= 0 and abs(ob1 - 32.6) < 0.3, (len(p), len(q), ob1)
    t_ = TEXT
    for k, v in sorted(rep.items(), key=lambda kv: -len(kv[0])):
        assert k in t_, k
        t_ = t_.replace(k, v)
    assert '@' not in t_, [x for x in t_.split('\n') if '@' in x]
    return t_


if __name__ == '__main__':
    t = build(); print(t)
    bad = [(i, len(x)) for i, x in enumerate(t.split('\n'), 1) if len(x) > 120]
    if bad: print('** over 120 columns:', bad, file=sys.stderr)
