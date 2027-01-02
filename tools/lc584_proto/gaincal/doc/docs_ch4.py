"""Doc edits for the gain calibration of the channel 4 input (docs/12 new 11.16, the chip notes, the tools README).
Every replacement must match once. Run from the gaincal folder."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mk16
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../..'))
DRY = '--dry' in sys.argv                       # check and print the new text, write nothing
d, d2, d3, oc, M, mean = mk16.d, mk16.d2, mk16.d3, mk16.oc, mk16.M, mk16.mean
v = mk16.values(); g = lambda k: v[f'@{k}@']


def edit(path, pairs, append=None, guard=None):
    p = os.path.join(R, path); s = open(p).read()
    if guard and guard in s:
        print(path, 'already edited'); return
    for old, new in pairs:
        assert s.count(old) == 1, (path, s.count(old), old[:60])
        s = s.replace(old, new)
    if append:
        s = s.rstrip('\n') + '\n\n' + append + '\n'
    new_lines = set()
    for _, new in pairs:
        new_lines.update(new.split('\n'))
    if append:
        new_lines.update(append.split('\n'))
    new_lines.discard('')
    for i, line in enumerate(s.split('\n'), 1):
        if len(line) > 120 and line in new_lines:
            if not DRY: raise SystemExit(f'{path}:{i}: {len(line)} columns')
            print(f'** {path}:{i}: {len(line)} columns')
    if DRY:
        print(f'==== {path}'); print('\n----\n'.join(new for _, new in pairs)); return
    open(p, 'w').write(s); print(path, 'edited')


vd = mk16.frag.vd
path = lambda t: f'÷{t["att"]}' + (f' ×{t["step"]}' if t['step'] != 1 else '')
PICK = [0x0000, 0x1000, 0x1400, 0x1800, 0x1C00, 0x2000, 0x2400, 0x2800, 0x2C00, 0x3000, 0x3FFF]

T = d['table']; assert len(T) == 12
codes = '\n'.join(['    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[:6]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[:6]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[:6]) + ' |', '',
                   '    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[6:]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[6:]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[6:]) + ' |'])
a, a2, a3 = d['att'], d2['att'], d3['att']; c = d['curves']; di = d['di']
pct = lambda x: M(f'{x:+.2f}')
P = {n: mean(mk16.pairs(x)) for n, x in ((4, mk16.cl), (3, mk16.cl3), (2, mk16.cl2))}
worst = max(abs(x[5]) for x in mk16.cl)
nz = {(r['vdiv'], r['att']): r for r in mk16.noise}; sens = {t['vdiv']: t['Sh_target'] for t in T}
nmv = lambda vdiv, m: f'{nz[(vdiv, m)]["rms"] / sens[vdiv] * 1000:.2f}'
spr = lambda r: (max(r['steps'].values()) / min(r['steps'].values()) - 1) * 100
_, rel = mk16.curve(); r2 = {k: x for x, k in rel[2]}; r3 = {k: x for x, k in rel[3]}
p1 = lambda x: M(f'{x:+.1f}')
# the figures that the fixed text below states
assert a3['10'] < a['10'] < a2['10'] and a2['100'] < a['100'] < a3['100']
assert float(v['@W2@']) < float(g('X2')) < float(v['@Y2@']) and float(v['@W5@']) < float(g('X5')) < float(v['@Y5@'])
assert [di[-1]['gain'][x] for x in 'abcd'] == [0x1f7, 0x205, 0x1f5, 0x214]
assert [di[-1]['offset'][x] for x in 'abcd'] == [0x203, 0x210, 0x209, 0x1e4]
assert [t['code'] for t in T if t['vdiv'] == 0.002] == [0x2d23] and round(di[-1]['steps']['a']) == 166
assert pct(P[4]) == '+0.05' and pct(P[2]) == '−0.05' and g('REPSD') == '0.07' and g('S160') == '0.12'
assert oc['gain'] == 0x1000 and oc['passes'] == 32 and g('CARRYR') == '0.93'

# ---- docs/chips/lc584/front_end.md
FE_NEW = f'''  - The ÷1 and ÷10 readings of one gain code agree within 0.01 % on average here. On channel 2 the ÷1 reading
    is 0.05 % under the other, on channel 4 0.05 % over it (below).
- **Gain calibration of channel 4 with the CAL signal [measured 2026-12-14]** (docs/12 §11.16). The same
  method.
  - Attenuators: ÷10 = {a["10"]:.3f} and ÷100 = {a["100"]:.2f} (÷100 against ÷10: {a["100"] / a["10"]:.3f}). Both lie between those of
    channels 2 and 3.
  - Gain steps: ×2 = {g("X2")} and ×5 = {g("X5")} of ×1, between those of the other two as well.
  - Gain DAC at ×1: {g("G0")} divisions per volt at 0x0000 to {c["1"][-1][1] / 32:.1f} at 0x3FFF. That is {g("G2LO")} to {g("G2HI")} % against
    channel 2 and {g("G3LO")} to {g("G3HI")} % against channel 3.
  - Offset DAC: {g("K1")} µV per step. The amplifier has {g("OFF")} mV of its own offset. So the offset code for 0 V
    on 0 counts is {g("Z0")} to {g("Z1")}, about {g("ZD")} steps under 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is a plain step here ({g("CARRYR")} of one, precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

{codes}

  - The second pass agrees within {worst:.2f} % (rms {g("RMS")} %, {g("N")} readings).
  - The code of 2 mV/div is right through ÷10 and {g("REP100")} % low through ÷100 (12 readings each). One reading
    scatters by {g("REPSD")} % at that gain. The code was not tuned again.
  - The codes are {g("CD0")} to {g("CD1")} under those of channel 2 and {g("CE0")} to {g("CE1")} under those of channel 3.
  - This ÷10 path has no tail either. ÷1 and ÷10 show a small excess: {g("SQ1B")} and {g("SQ10B")} % from 5 to 20 µs
    after the edge.
  - Noise at 2 mV/div (×5, gain DAC 0x2D23): {nz[(0.002, 1)]["rms"]:.1f} counts rms at ÷1 with the CAL cable on ({nmv(0.002, 1)} mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is {nz[(0.002, 10)]["rms"]:.1f} counts ({nmv(0.002, 10)} mV). At 5 mV/div (×2): {nz[(0.005, 1)]["rms"]:.1f} and {nz[(0.005, 10)]["rms"]:.1f}
    counts.
  - **÷1 against ÷10 at one gain code:** here the ÷1 reading is {pct(P[4])} % from the ÷10 reading, on channel 3
    {pct(P[3])} % and on channel 2 {pct(P[2])} %. The mean of the three is {g("PMEAN")} %, so the CAL levels are not the cause.
    - It is the ÷10 factor of an input or the curve of its ADCs (ham435_digitizer.md §2.3) [inferred].
    - So the ÷10 factors are good to about 0.05 %, and the ÷100 factors to about 0.1 %.
  - Channel 1 is not measured yet [open].'''
edit('docs/chips/lc584/front_end.md', [
    ('''  - The gains differ by up to 10 % between the channels. Channels 2 and 3 have measured gain codes (below);
    channels 1 and 4 have none yet.''',
     '''  - The gains differ by up to 10 % between the channels. Channels 2, 3 and 4 have measured gain codes
    (below); channel 1 has none yet.'''),
    ('''  - The ÷1 and ÷10 readings of one gain code agree within 0.01 % on average here. On channel 2 they are
    0.05 % apart. That points at the ÷10 factor of channel 2: 9.848, not 9.853 [inferred].
  - Channels 1 and 4 are not measured yet [open].''', FE_NEW),
    ('''- Gain calibration: channels 2 and 3 are measured (§3.4, docs/12 §11.14, §11.15). Channels 1 and 4, and a
  table in the firmware, are [open].''',
     '''- Gain calibration: channels 2, 3 and 4 are measured (§3.4, docs/12 §11.14 to §11.16). Channel 1, and a
  table in the firmware, are [open].'''),
    ('''- The EEPROM attenuator factors against the measured 9.853 and 97.05 (channel 2) and 9.848 and 97.17
  (channel 3) [open].''',
     f'''- The EEPROM attenuator factors against the measured 9.853 and 97.05 (channel 2), 9.848 and 97.17
  (channel 3) and {a["10"]:.3f} and {a["100"]:.2f} (channel 4) [open].'''),
    ('- The excess of 0.15 to 0.28 % in the first 20 µs after an edge on channel 3, at ÷1 and ÷10 (§3.4) [open].',
     f'''- The excess in the first 20 µs after an edge, at ÷1 and ÷10: 0.15 to 0.28 % on channel 3, {g("SQ1B")} to {g("SQ10B")} % on
  channel 4 (§3.4) [open].'''),
], guard='Gain calibration of channel 4')

# ---- docs/chips/lc584/ham435_digitizer.md
HAM_NEW = f'''  - On the steps of 156 to 163 counts of the volt settings the four are 0.08 to 0.13 % apart: ADCs a and c
    about 0.05 % over the mean, b and d as much under it. Record 3 has 0.02 to 0.04 % there. The cause is
    the size of the step (below) [inferred].
- **Trims found for record 4 at 100 MS/s** [measured 2026-12-14], on a step of 166 counts (docs/12 §11.16):
  gain a, b, c, d = 0x1F7, 0x205, 0x1F5, 0x214; offset = 0x203, 0x210, 0x209, 0x1E4.
  - Before, with all fields at 0x200: the four steps {spr(di[0]):.1f} % apart, the middles of the step {g("MID0")} counts apart.
    After: {spr(di[-1]):.2f} % and {g("MID1")} counts.
  - On the steps of about 160 counts of the volt settings the four are {g("SP0")} to {g("SP1")} % apart.
- **The trims make the four ADCs equal only on the size of step that they were found on** [measured
  2026-12-14 on record 4] (`adcstep.py`, docs/12 §11.16). Each ADC against the mean of the four, in %, with
  steps of 136 to 184 counts round the middle of the scale (÷1, ×1, gain 0x1000):

{g("STEPS")}

  - The last row is the same test through ÷10 with gain 0x2D9C. All figures agree within {g("BOTH")} %. So the
    size of the step in counts sets the difference, not the gain.
  - So each ADC has its own curve over the scale. ADC a reads {g("A136")} counts short on a step between levels
    of ±68, and right on ±83. A third of a count is what the non-linearity of an 8-bit converter may be.
    Gain and offset trims cannot take it out [inferred].
  - Records 2 and 3 fit. Record 2 was trimmed on 152 counts and has 0.1 % on the steps of the settings.
    Record 3 was trimmed on 157 counts and has 0.02 to 0.04 % [inferred; they were not put through this
    test].
  - A trim on a step of 160 counts, the size in the volt settings, is [open].'''
edit('docs/chips/lc584/ham435_digitizer.md', [
    ('''  - On the steps of 156 to 163 counts of the volt settings the four are 0.08 to 0.13 % apart: ADCs a and c
    about 0.05 % over the mean, b and d as much under it. Record 3 has 0.02 to 0.04 % there. The cause is
    [open].''', HAM_NEW),
    ('- Physical location of the 10-bit gain/offset trims, and why the order is a, d, b, c [open].',
     '''- Physical location of the 10-bit gain/offset trims, and why the order is a, d, b, c [open].
- The curve of each ADC over the scale (§2.3): a trim on a step of 160 counts, or a table for each ADC [open].'''),
], guard='Trims found for record 4')

# ---- docs/chips/lc584/precision_dac.md
z = dict(zip([r[0] for r in c['1']], mk16.zeros(d))); s1 = {r[0]: r[1] for r in c['1']}
row = lambda name, f: f'    | {name} | ' + ' | '.join(f(k) for k in PICK) + ' |'
DAC_TAB = '\n'.join([row('Code', lambda k: f'0x{k:04X}'), '    |' + '---|' * 12,
                     row('Div/V', lambda k: f'{s1[k] / 32:.2f}'), row('Zero code', lambda k: f'{z[k]:.0f}')])
OLD = '''  - Against front end B the gain is 6.4 % higher at 0x0000, 5.4 % lower at 0x1400 and 1.7 % higher at 0x3FFF.
    So each channel needs its own curve.'''
DAC_NEW = f'''
- **The same for front end D, the channel 4 BNC** (docs/12 §11.16) [measured 2026-12-14]:
  - Offset: {g("K1")} µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is a plain step here:** {g("CARRY")} counts against {g("PLAIN")} (sd {g("PLAINSD")}), at
    {g("OCS")} counts per volt. That is {g("CARRYR")} of a plain step.
    - Read through ÷10 at ×5 with gain 0x1000, {g("PASSES")} passes. The zero of this channel lies about {g("ZD")} steps under
      0x1FFF (zero codes below), so the gain of 2 mV/div puts these codes off the scale.
    - So the heavy top bit of front end C belongs to that one DAC, not to the type.
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

{DAC_TAB}

  - Against front end B the gain is {p1(r2[0])} % at 0x0000, {p1(r2[0x1400])} % at 0x1400 and {p1(r2[0x3fff])} % at 0x3FFF. Against front
    end C it is {p1(r3[0])} %, {p1(r3[0x1400])} % and {p1(r3[0x3fff])} %.'''
edit('docs/chips/lc584/precision_dac.md', [
    (OLD, OLD + DAC_NEW),
    ('''- The FE offset DAC of front end C: the step into 0x2000 is 1.9 steps (§6). The other carries and the other
  channels [open].''',
     '''- The FE offset DAC of front end C: the step into 0x2000 is 1.9 steps; on front end D it is a plain step
  (§6). The other carries, and front ends A and B [open].'''),
], guard='The same for front end D')

# ---- tools/lc584_proto/README.md
edit('tools/lc584_proto/README.md', [
    ('''are in docs/12 §11.14 (channel 2 input) and §11.15 (channel 3 input). They use the firmware's `lc584` commands over
the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`) and need `lc584 init` and the set-up of §11.14 first.
They write to the front end, the DACs and the calibrator latch of the acquisition board. Run them from the folder,
one at a time.''',
     '''are in docs/12 §11.14 (channel 2 input), §11.15 (channel 3 input) and §11.16 (channel 4 input). They use the
firmware's `lc584` commands over the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`) and need `lc584 init`
and the set-up of §11.14 first. They write to the front end, the DACs and the calibrator latch of the acquisition
board. Run them from the folder, one at a time.'''),
    ('''| `fecal.py <frame>` | the whole run for one input, 26 minutes; writes `cal_frame<k>.json` |''',
     '''| `fecal.py <frame>` | the whole run for one input, 26 minutes; writes `cal_frame<k>.json` |
| `fecal.py <frame> --reuse [--curves]` | takes the ADC trims and the ×1 curve (`--curves`: all curves) from that file |'''),
    ('''| `ocarry.py <frame>` | §11.15: the steps of the offset DAC round 0x2000; writes `ocarry_frame<k>.json` |''',
     '''| `ocarry.py <frame> [gain] [passes]` | §11.15: the steps of the offset DAC round 0x2000; `ocarry_frame<k>.json` |
| `noise.py <frame>` | §11.16: noise at the gains of 2 mV and 5 mV/div, ground level; writes `noise_frame<k>.json` |
| `adcstep.py <frame> [V/div]` | §11.16: the four ADCs against the size of the step; writes `adcstep_frame<k>*.json` |
| `rep.py <frame> [V/div]` | §11.16: one gain code read 12 times through two attenuators; `rep_frame<k>_*.json` |'''),
    ('''| `doc/mk15.py`, `doc/docs_ch3.py` | the same for §11.15 (channel 3 input) |''',
     '''| `doc/mk15.py`, `doc/docs_ch3.py` | the same for §11.15 (channel 3 input) |
| `doc/mk16.py`, `doc/docs_ch4.py` | the same for §11.16 (channel 4 input) |'''),
    ('''| `*_frame2*.json`, `*2_v4.log`, `sqcheck2*.log`, `o*2.log` | results for the channel 3 input (frame 2, record 2) |''',
     '''| `*_frame2*.json`, `*2_v4.log`, `sqcheck2*.log`, `o*2.log` | results for the channel 3 input (frame 2, record 2) |
| `*_frame3*.json`, `*3_v4*.log`, `sqcheck3*.log` | results for the channel 4 input (frame 3, record 4) |
| `ocarry3.log`, `noise3.log`, `adcstep3*.log`, `rep3.log` | the single tests on the channel 4 input |'''),
], guard='§11.16')

# ---- docs/log/gain_calibration.md (docs/12 until 2027-01-01)
edit('docs/log/gain_calibration.md', [
    ('''    There is no order by place or set-up (sd 0.05 %). So each mean is good to about 0.02 %, and ÷100 to
    0.03 %.''',
     '''    There is no order by place or set-up (sd 0.05 %). So each mean is good to about 0.02 %, and ÷100 to
    0.03 %, if that scatter is noise. On channel 4 it is not: the ÷10 runs come back one by one, and the factors
    are good to about 0.05 % and 0.1 % (§11.16).'''),
    ('''    good to about 0.02 %, so the gap is at the edge of their errors. Channel 3 does not show it. That points
    at the ÷10 factor of this channel: 9.848, not 9.853 (§11.15) [inferred].''',
     '''    good to about 0.02 %, so the gap is at the edge of their errors. Channel 3 does not show it, and channel 4
    has it with the other sign (+0.05 %). So it belongs to the input: to its ÷10 factor (9.848, not 9.853) or
    to the curve of its ADCs (§11.15, §11.16) [inferred].'''),
    ('  - The channel 4 and channel 1 inputs (channel 3: §11.15). Each needs the CAL cable on its BNC.',
     '  - The channel 1 input (channel 3: §11.15, channel 4: §11.16). It needs the CAL cable on its BNC.'),
    ('''      between the curves of the ADCs over those 4 counts at each end would explain it. Not tested [open].''',
     '''      between the curves of the ADCs over those 4 counts at each end would explain it. Tested on record 4:
      there the four ADCs differ with the size of the step in just this way (§11.16) [measured there].'''),
    ('  - ÷100 = **97.17**. Each mean is good to about 0.025 %, ÷100 to 0.035 %.',
     '''  - ÷100 = **97.17**. Each mean is good to about 0.025 %, ÷100 to 0.035 %, if the scatter is noise. By §11.16
    it is not: about 0.05 % and 0.1 %.'''),
    ('''    - So that factor is good to 0.05 %, not 0.02 %. The codes of channel 2 that were tuned through another
      attenuator position carry it. That is inside the 0.1 % stated in §11.14.''',
     '''    - So that factor is good to 0.05 %, not 0.02 %. The codes of channel 2 that were tuned through another
      attenuator position carry it. That is inside the 0.1 % stated in §11.14.
    - Channel 4 has the gap with the other sign (+0.05 %). So the curve of the ADCs of an input can be the
      cause as well as its ÷10 factor (§11.16).'''),
    ('''  - The channel 4 and channel 1 inputs.
  - The carry of the offset DAC on the other channels, and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step).''',
     '''  - The channel 1 input (channel 4: §11.16).
  - The carry of the offset DAC on channels 1 and 2 (channel 4: a plain step, §11.16), and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step). By
    §11.16 it is the size of the step; a trim on 160 counts is [open].'''),
], append=mk16.build(), guard='## 11.16')
