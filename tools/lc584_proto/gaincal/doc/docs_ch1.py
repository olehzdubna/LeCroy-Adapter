"""Doc edits for the gain calibration of the channel 1 input (docs/12 new 11.17, the chip notes, the tools README).
Every replacement must match once. Run from the gaincal folder; --dry checks and prints, and writes nothing."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mk17
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../..'))
DRY = '--dry' in sys.argv                       # check and print the new text, write nothing
d, oc, M, mean, spread = mk17.d, mk17.oc, mk17.M, mk17.mean, mk17.spread
v = mk17.values(); g = lambda k: v[f'@{k}@']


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


vd = mk17.frag.vd
path = lambda t: f'÷{t["att"]}' + (f' ×{t["step"]}' if t['step'] != 1 else '')
PICK = [0x0000, 0x1000, 0x1400, 0x1800, 0x1C00, 0x2000, 0x2400, 0x2800, 0x2C00, 0x3000, 0x3FFF]

T = d['table']; assert len(T) == 12
codes = '\n'.join(['    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[:6]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[:6]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[:6]) + ' |', '',
                   '    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[6:]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[6:]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[6:]) + ' |'])
a = d['att']; c = d['curves']; di = d['di']
pct = lambda x: M(f'{x:+.2f}').replace('+0.00', '0.00').replace('−0.00', '0.00')
P = {n: mean(mk17.pairs(x)) for n, x in ((1, mk17.cl), (4, mk17.cl4), (3, mk17.cl3), (2, mk17.cl2))}
worst = max(abs(x[5]) for x in mk17.cl)
nz = {(r['vdiv'], r['att']): r for r in mk17.noise}; sens = {t['vdiv']: t['Sh_target'] for t in T}
nmv = lambda vdiv, m: f'{nz[(vdiv, m)]["rms"] / sens[vdiv] * 1000:.2f}'
spr = lambda r: (max(r['steps'].values()) / min(r['steps'].values()) - 1) * 100
_, rel = mk17.curve(); rl = {n: {k: x for x, k in rel[n]} for n in (4, 3, 2)}
p1 = lambda x: M(f'{x:+.1f}')
_, rr = mk17.reptab()
_, sa, sb, s4, _, _ = mk17.steptab(); sizes = sorted(sa)
z = dict(zip([r[0] for r in c['1']], mk17.zeros(d))); s1 = {r[0]: r[1] for r in c['1']}
zs = [x for x in z.values() if x]
c10 = s1[0x1000] / a['10']                      # counts for 1 V at ÷10, ×1, gain 0x1000
lo = min((min(rel[n]), n) for n in (4, 3, 2)); hi = max((max(rel[n]), n) for n in (4, 3, 2))
# the figures that the fixed text below states
assert [di[-1]['gain'][x] for x in 'abcd'] == [0x1ff, 0x203, 0x204, 0x1fc]
assert [di[-1]['offset'][x] for x in 'abcd'] == [0x20d, 0x1ff, 0x200, 0x1f5]
assert [t['code'] for t in T if t['vdiv'] == 0.002] == [0x2fd4] and round(di[-1]['steps']['a']) == 160
assert 36.5 < c10 < 37.3 and [f'{c10 / x - 1:.1f}' for x in (33.65, 31.92, 30.68)] == ['0.1', '0.2', '0.2']
assert pct(P[1]) == '0.00' and pct(P[4]) == '+0.05' and pct(P[3]) == '+0.01' and pct(P[2]) == '−0.05'
assert oc['gain'] == 0x1800 and oc['passes'] == 32 and g('CARRYR') == '1.48' and g('CARRY3') == '1.9' and g('CARRY4') == '0.93'
assert lo[0][1] == 0x2C00 and lo[1] == 4 and hi[0][1] == 0x1000 and hi[1] == 3 and g('HMAX') == '20'
assert g('SQ10A') == '0.70' and g('SQ10B') == '0.14' and abs(rr[10][0] - rr[100][0]) < 0.04
assert f'{a["10"]:.3f}' == '9.860' and f'{a["100"]:.2f}' == '97.18'

# ---- docs/chips/lc584/front_end.md
FE_NEW = f'''- **Gain calibration of channel 1 with the CAL signal [measured 2026-12-14]** (docs/12 §11.17). The same
  method, with the ADC trims found on a step of 160 counts (ham435_digitizer.md §2.3).
  - Attenuators: ÷10 = {a["10"]:.3f} and ÷100 = {a["100"]:.2f} (÷100 against ÷10: {a["100"] / a["10"]:.3f}). Both are the largest of the
    four inputs. The four lie within {g("SPR10")} % (÷10) and {g("SPR100")} % (÷100).
  - Gain steps: ×2 = {g("X2")} and ×5 = {g("X5")} of ×1.
  - Gain DAC at ×1: {g("G0")} divisions per volt at 0x0000 to {c["1"][-1][1] / 32:.1f} at 0x3FFF. Against the other three it
    runs from {p1(lo[0][0])} % (0x{lo[0][1]:04X}, channel {lo[1]}) to {p1(hi[0][0])} % (0x{hi[0][1]:04X}, channel {hi[1]}). So two hybrids differ by up to
    {g("HMAX")} % at one gain code. From 0x3800 up the four agree within 2 %.
  - Offset DAC: {g("K1")} µV per step. The amplifier has {g("OFF")} mV of its own offset. So the offset code for 0 V
    on 0 counts is {g("Z0")} to {g("Z1")}, {0x1fff - max(zs):.0f} to {0x1fff - min(zs):.0f} steps under 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is {g("CARRYR")} plain steps here (precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

{codes}

  - The second pass agrees within {worst:.2f} % (rms {g("RMS")} %, {g("N")} readings).
  - The code of 2 mV/div reads {pct(rr[10][0])} % through ÷10 and {pct(rr[100][0])} % through ÷100 (12 readings each). So the
    two paths agree here; channel 4 has 0.12 % between them. One reading scatters by {g("REPSD")} % at that gain.
  - Against the codes of the other channels these are {g("X2HI")[1:]} to {g("X4HI")[1:]} higher at 2 mV/div and {g("X4LO")[1:]} to {g("X3LO")[1:]}
    lower at 10 V/div: the gain curves cross.
  - **This ÷10 path has a tail, as that of channel 2:** the step is {g("SQ10A")} % short from 5 to 20 µs after the
    edge and {g("SQ10B")} % short up to 50 µs. Through ÷1 there is no tail and no excess.
    - So channels 1 and 2 have the tail through ÷10, and channels 3 and 4 the small excess in both
      positions.
  - Noise at 2 mV/div (×5, gain DAC 0x2FD4): {nz[(0.002, 1)]["rms"]:.1f} counts rms at ÷1 with the CAL cable on ({nmv(0.002, 1)} mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is {nz[(0.002, 10)]["rms"]:.1f} counts ({nmv(0.002, 10)} mV). At 5 mV/div (×2): {nz[(0.005, 1)]["rms"]:.1f} and {nz[(0.005, 10)]["rms"]:.1f}
    counts.
  - **÷1 against ÷10 at one gain code:** {pct(P[1])} % here. With channel 2 ({pct(P[2])} %), channel 3 ({pct(P[3])} %) and
    channel 4 ({pct(P[4])} %) the mean of the four is {g("PMEAN")} %.
- **All four channels have gain codes now**, for 100 MS/s on four channels, DC 1 MΩ. A table of them in the
  firmware is [open].'''
edit('docs/chips/lc584/front_end.md', [
    ('''  - The gains differ by up to 10 % between the channels. Channels 2, 3 and 4 have measured gain codes
    (below); channel 1 has none yet.
  - Channel 1 has not had the CAL signal. Its source gives 107.4 counts, so 3.2 to 3.5 V.''',
     f'''  - The gains of these three differ by up to 10 %. Channel 1 gives {c10:.1f} counts there by its gain curve
    (below): {1000 / c10:.1f} mV per count, 10 to 20 % more gain than the others. All four channels have measured
    gain codes (below).
  - So the generator on channel 1 (107.5 counts, above) gave about {107.5 / c10:.1f} V [inferred].'''),
    ('  - Channel 1 is not measured yet [open].', FE_NEW),
    ('''- Gain calibration: channels 2, 3 and 4 are measured (§3.4, docs/12 §11.14 to §11.16). Channel 1, and a
  table in the firmware, are [open].''',
     '''- Gain calibration: all four channels are measured (§3.4, docs/12 §11.14 to §11.17). A table in the
  firmware, and the other rates and modes, are [open].'''),
    ('''- The EEPROM attenuator factors against the measured 9.853 and 97.05 (channel 2), 9.848 and 97.17
  (channel 3) and 9.852 and 97.07 (channel 4) [open].''',
     f'''- The EEPROM attenuator factors against the measured {a["10"]:.3f} and {a["100"]:.2f} (channel 1), 9.853 and 97.05
  (channel 2), 9.848 and 97.17 (channel 3) and 9.852 and 97.07 (channel 4) [open].'''),
    ('- The compensation of the ÷10 divider of channel 2: a tail of 0.5 % over 50 µs (§3.4) [open].',
     '''- The compensation of the ÷10 dividers of channels 1 and 2: tails of 0.7 % and 0.5 % over 50 µs (§3.4)
  [open].'''),
], guard='Gain calibration of channel 1')

# ---- docs/chips/lc584/ham435_digitizer.md
srow = lambda name, x: f'    | {name} | ' + ' | '.join(f'{spread(x[n]):.2f}' for n in sizes) + ' |'
STEP_TAB = '\n'.join(['    | Step, counts | ' + ' | '.join(str(n) for n in sizes) + ' |', '    |' + '---|' * (len(sizes) + 1),
                      srow('Record 1, trims found on 160', sa), srow('Record 4, trims found on 166', s4)])
OLD_T = '  - On the steps of about 160 counts of the volt settings the four are 0.11 to 0.12 % apart.\n'
HAM_T = f'''- **Trims found for record 1 at 100 MS/s** [measured 2026-12-14], on a step of 160 counts (docs/12 §11.17):
  gain a, b, c, d = 0x1FF, 0x203, 0x204, 0x1FC; offset = 0x20D, 0x1FF, 0x200, 0x1F5.
  - Before, with all fields at 0x200: the four steps {spr(di[0]):.1f} % apart, the middles of the step {g("MID0")} counts apart.
    After: {spr(di[-1]):.2f} % and {g("MID1")} counts.
  - In the volt settings from 5 mV to 200 mV/div the four are {g("SP0")} to {g("SP1")} % apart: the steps there have
    the size that the trims were found on (below).
'''
HAM_S = f'''  - **Record 1, with trims found on a step of 160 counts, has its least spread at 160 counts** [measured
    2026-12-14] (docs/12 §11.17). The same test, the spread of the four ADCs in %:

{STEP_TAB}

    - So the place of the least follows the step of the trims. Trims found on 160 counts bring the four
      together in the volt settings, where the calibration reads steps of 155 to 165 counts.
    - Away from that step the curves show on record 1 as well: on a step of 184 counts ADC d reads {g("D184")}
      counts less than the mean of the four.
    - `fecal.py --trim160` sets that step. On record 1 the plain run would have taken {g("TSTEP0")} counts, so
      the option changed little there.
  - Records 2, 3 and 4 with trims found on 160 counts are [open]. Each needs the CAL cable on its BNC.'''
edit('docs/chips/lc584/ham435_digitizer.md', [
    (OLD_T, OLD_T + HAM_T),
    ('  - A trim on a step of 160 counts, the size in the volt settings, is [open].', HAM_S),
    ('- The curve of each ADC over the scale (§2.3): a trim on a step of 160 counts, or a table for each ADC [open].',
     '''- The curve of each ADC over the scale (§2.3): record 1 has trims found on a step of 160 counts. The same
  for records 2 to 4, and a table for each ADC for signals of other sizes, are [open].'''),
], guard='Trims found for record 1')

# ---- docs/chips/lc584/precision_dac.md
row = lambda name, f: f'    | {name} | ' + ' | '.join(f(k) for k in PICK) + ' |'
DAC_TAB = '\n'.join([row('Code', lambda k: f'0x{k:04X}'), '    |' + '---|' * 12,
                     row('Div/V', lambda k: f'{s1[k] / 32:.2f}'), row('Zero code', lambda k: f'{z[k]:.0f}')])
OLD = '''  - Against front end B the gain is +8.9 % at 0x0000, +4.4 % at 0x1400 and +1.5 % at 0x3FFF. Against front
    end C it is +2.3 %, +10.4 % and −0.1 %.'''
three = lambda n: f'{p1(rl[n][0])} %, {p1(rl[n][0x1400])} % and {p1(rl[n][0x3fff])} %'
DAC_NEW = f'''
- **The same for front end A, the channel 1 BNC** (docs/12 §11.17) [measured 2026-12-14]:
  - Offset: {g("K1")} µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is {g("CARRYR")} plain steps here:** {g("CARRY")} counts against {g("PLAIN")} (sd {g("PLAINSD")}),
    at {g("OCS")} counts per volt.
    - Read through ÷10 at ×5 with gain 0x1800, {g("PASSES")} passes.
    - So three DACs of the type have three weights of that bit: {g("CARRY3")} (front end C), {g("CARRYR")} (A) and {g("CARRY4")} (D)
      plain steps. Here the excess is {g("CEX")} µV at the input of the hybrid.
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

{DAC_TAB}

  - Against front end B the gain is {p1(rl[2][0])} % at 0x0000, {p1(rl[2][0x1400])} % at 0x1400 and {p1(rl[2][0x3fff])} % at 0x3FFF. Against front
    end C it is {three(3)}, against front end D {three(4)}.
  - The largest differences between two front ends are here: {p1(hi[0][0])} % against C at 0x{hi[0][1]:04X} and {p1(lo[0][0])} % against
    D at 0x{lo[0][1]:04X}.'''
edit('docs/chips/lc584/precision_dac.md', [
    (OLD, OLD + DAC_NEW),
    ('''- The FE offset DAC of front end C: the step into 0x2000 is 1.9 steps; on front end D it is a plain step
  (§6). The other carries, and front ends A and B [open].''',
     f'''- The FE offset DACs: the step into 0x2000 is {g("CARRY3")} plain steps on front end C, {g("CARRYR")} on A and {g("CARRY4")} on D
  (§6). The other carries, and front end B [open].'''),
], guard='The same for front end A')

# ---- tools/lc584_proto/README.md
edit('tools/lc584_proto/README.md', [
    ('''are in docs/12 §11.14 (channel 2 input), §11.15 (channel 3 input) and §11.16 (channel 4 input). They use the
firmware's `lc584` commands over the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`) and need `lc584 init`
and the set-up of §11.14 first. They write to the front end, the DACs and the calibrator latch of the acquisition
board. Run them from the folder, one at a time.''',
     '''are in docs/12 §11.14 (channel 2 input), §11.15 (channel 3 input), §11.16 (channel 4 input) and §11.17 (channel 1
input). They use the firmware's `lc584` commands over the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`)
and need `lc584 init` and the set-up of §11.14 first. They write to the front end, the DACs and the calibrator
latch of the acquisition board. Run them from the folder, one at a time.'''),
    ('''| `fecal.py <frame> --reuse [--curves]` | takes the ADC trims and the ×1 curve (`--curves`: all curves) from that file |''',
     '''| `fecal.py <frame> --reuse [--curves]` | takes the ADC trims and the ×1 curve (`--curves`: all curves) from that file |
| `fecal.py <frame> --trim160` | §11.17: finds the ADC trims on a step of 160 counts, the size in the settings |
| `pre.py` | the state before a run: the front-end words and two records of every channel; changes no setting |'''),
    ('''| `doc/mk16.py`, `doc/docs_ch4.py` | the same for §11.16 (channel 4 input) |''',
     '''| `doc/mk16.py`, `doc/docs_ch4.py` | the same for §11.16 (channel 4 input) |
| `doc/mk17.py`, `doc/docs_ch1.py` | the same for §11.17 (channel 1 input) |'''),
    ('''| `ocarry3.log`, `noise3.log`, `adcstep3*.log`, `rep3.log` | the single tests on the channel 4 input |''',
     '''| `ocarry3.log`, `noise3.log`, `adcstep3*.log`, `rep3.log` | the single tests on the channel 4 input |
| `*_frame0*.json`, `*0_v4.log`, `sqcheck0*.log` | results for the channel 1 input (frame 0, record 1) |
| `ocarry0.log`, `noise0.log`, `adcstep0*.log`, `rep0.log` | the single tests on the channel 1 input |'''),
], guard='§11.17')

# ---- docs/log/gain_calibration.md (docs/12 until 2027-01-01)
edit('docs/log/gain_calibration.md', [
    ('  - The channel 1 input (channel 3: §11.15, channel 4: §11.16). It needs the CAL cable on its BNC.',
     '  - Done since: the other three inputs (channel 3: §11.15, channel 4: §11.16, channel 1: §11.17).'),
    ('''  - The channel 1 input (channel 4: §11.16).
  - The carry of the offset DAC on channels 1 and 2 (channel 4: a plain step, §11.16), and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step). By
    §11.16 it is the size of the step; a trim on 160 counts is [open].''',
     f'''  - Done since: the channel 4 input (§11.16) and the channel 1 input (§11.17).
  - The carry of the offset DAC on channel 2 (channel 4: a plain step, §11.16; channel 1: {g("CARRYR")} steps,
    §11.17), and its other carries.
  - The 0.1 % between the four ADCs of record 2 on the steps of the settings (0.02 % on the trim step). By
    §11.16 it is the size of the step. Record 1, with trims found on 160 counts, has {g("SP0")} to {g("SP1")} % there
    (§11.17). Such trims for this record are [open].'''),
    ('''  - The hybrids differ by up to 10 % at one gain code, and their offsets span 72 mV. So each input needs
    its own gain codes and its own offset codes.''',
     f'''  - The hybrids differ by up to 10 % at one gain code ({g("HMAX")} % with channel 1, §11.17), and their offsets
    span 72 mV. So each input needs its own gain codes and its own offset codes.'''),
    ('''  - The channel 1 input. It needs the CAL cable on its BNC.
  - Whether to find the trims on a step of 160 counts, the size of the steps in the settings. `adcstep.py`
    on records 2 and 3 (each needs the cable on its BNC again).
  - The 0.10 % between the ÷10 and the ÷100 reading at the gain of 2 mV/div.
  - The carry of the offset DAC at 0x2000 on channels 1 and 2, and the other carries.''',
     f'''  - Done since: the channel 1 input, with the trims found on a step of 160 counts (§11.17). Its four ADCs
    are {g("SP0")} to {g("SP1")} % apart in the settings.
  - The same trims for records 2, 3 and 4, and `adcstep.py` on records 2 and 3 (each needs the cable on its
    BNC again).
  - The 0.10 % between the ÷10 and the ÷100 reading at the gain of 2 mV/div. Channel 1 does not have it
    (§11.17).
  - The carry of the offset DAC at 0x2000 on channel 2 (channel 1: {g("CARRYR")} steps, §11.17), and the other
    carries.'''),
], append=mk17.build(), guard='## 11.17')
