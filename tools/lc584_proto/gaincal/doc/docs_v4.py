"""Doc edits for the gain calibration of the channel 2 input (docs/12 new 11.14 and the chip notes).
Every replacement must match once. Run from the gaincal folder."""
import os, sys, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mk12
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../..'))
d = mk12.d; dac = mk12.dac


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
            raise SystemExit(f'{path}:{i}: {len(line)} columns')
    open(p, 'w').write(s); print(path, 'edited')


vd = mk12.frag.vd
T = d['table']
path = lambda t: f'÷{t["att"]}' + (f' ×{t["step"]}' if t['step'] != 1 else '')
codes = '\n'.join(['    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[:6]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[:6]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[:6]) + ' |', '',
                   '    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[6:]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[6:]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[6:]) + ' |'])
assert len(T) == 12

NOISE = '- **Noise:** about 1 count rms in every record, at ÷1 and at ÷10, with or without a signal. A 32 kHz ripple of'
FE_NEW = f'''- **Gain calibration of channel 2 with the CAL signal [measured 2026-12-14]** (docs/12 §11.14). Steps between
  the two steady levels of the CAL BNC, most of them 160 counts high; 32 counts are one division.
  - Attenuators: ÷10 = 9.853 and ÷100 = 97.05 (÷100 against ÷10: 9.850). Each is good to about 0.03 %.
  - Gain steps: ×2 = 1.984 and ×5 = 5.125 of ×1, the same at every gain code.
  - Gain DAC at ×1: 8.15 divisions per volt at 0x0000 to 117.4 at 0x3FFF, at the input of the hybrid. It acts
    between 0x0C00 and 0x3400 (precision_dac.md §6).
  - Offset DAC: −61.9 µV per step at the input of the hybrid, so ±0.507 V. That is the nominal low range
    (0.511 V), with ctrl0 = 0 in our words. §3.1 reads ctrl0 = 1 as the low range; the sense of the bit is
    [open].
  - The amplifier has 33 mV of its own offset. So the offset code for 0 V on 0 counts is 8754 to 9126, not
    0x1FFF.
  - **Gain codes for 32 counts per division**, with the paths of §3.3:

{codes}

  - Each code was tuned on a step of about 160 counts, read at four places. A second pass through every usable
    attenuator position and CAL level agrees within 0.1 % (rms 0.04 %, 20 readings).
  - **The ÷10 path has a tail:** a step is 0.5 % short from 5 to 20 µs after the edge, 0.1 % short up to 50 µs
    and right after that. Through ÷1 there is none. So the compensation of the ÷10 divider is a little off
    [inferred].
  - Noise at the highest gain (×5, gain DAC 0x3000): 4.4 counts rms at ÷1 with the CAL cable on (0.25 mV),
    with lines at 12, 20, 24, 28 and 40 MHz from the cable. At ÷10 it is 3.1 counts: about 0.17 mV at the
    input of the hybrid, the amplifier alone.
  - The gain is 0.4 % high 5 minutes after power-on and settles in about 22 minutes.
  - Channels 1, 3 and 4 are not measured yet [open].
'''

edit('docs/chips/lc584/front_end.md', [
    ('  - Gain steps: ×2 gives 2.07 and ×5 gives 5.21. The idle level moves with the step: −5.7, −11.8, −38.9 counts.',
     '  - Gain steps: ×2 gives 2.07 and ×5 gives 5.21. The idle level moves with the step: −5.7, −11.8, −38.9 counts.\n'
     '    - These ratios are from a step of 11 counts, so they are good to a few percent. Channel 2 gives 1.984 and\n'
     '      5.125 with steps of 160 counts (below).'),
    ('  - The gains differ by up to 10 % between the channels; nothing calibrates them yet.',
     '  - The gains differ by up to 10 % between the channels. Channel 2 has measured gain codes (below); the other\n'
     '    three have none yet.'),
    (NOISE, FE_NEW + NOISE),
    ('- Gain calibration: the channels differ by up to 10 % at the same gain code (§3.4) [open].',
     '- Gain calibration: channel 2 is measured (§3.4, docs/12 §11.14). Channels 1, 3 and 4, and a table in the\n'
     '  firmware, are [open].\n'
     '- The sense of ctrl0 (offset range) on the instrument [open].\n'
     '- The EEPROM attenuator factors against the measured 9.853 and 97.05 [open].\n'
     '- The compensation of the ÷10 divider of channel 2: a tail of 0.5 % over 50 µs (§3.4) [open].'),
], guard='Gain calibration of channel 2 with the CAL signal')

c1 = d['curves']['1']; fr = mk12.frag
import io, contextlib
rows = [ln for ln in fr.curve(d).split('\n') if ln.startswith('  | 0x')]
cur = {r.split('|')[1].strip(): r.split('|')[2].strip() for r in rows}
zero = {r.split('|')[1].strip(): r.split('|')[7].strip() for r in rows}
pick = ['0x0000', '0x1000', '0x1400', '0x1800', '0x1C00', '0x2000', '0x2400', '0x2800', '0x2C00', '0x3000', '0x3FFF']
gt = '\n'.join(['    | Code | ' + ' | '.join(pick) + ' |', '    |' + '---|' * (len(pick) + 1),
                '    | Div/V | ' + ' | '.join(cur[k] for k in pick) + ' |',
                '    | Zero code | ' + ' | '.join(zero[k] for k in pick) + ' |'])
C0 = fr.C0
lv = [(c, v) for c, v in sorted((int(k, 16), v) for k, v in dac['volts'].items()) if c != 0x3fff]
mv = lambda v: f'{v * 1e3:.3f}' if v < 0.2 else f'{v * 1e3:.2f}'
lt = '\n'.join(['    | Code | ' + ' | '.join(f'0x{c:04X}' for c, v in lv) + ' |', '    |' + '---|' * (len(lv) + 1),
                '    | Level, mV | ' + ' | '.join(mv(v) for c, v in lv) + ' |',
                '    | Against the line, % | ' + ' | '.join(f'{(v / ((c - C0) / (0x3fff - C0)) - 1) * 100:+.2f}' for c, v in lv) + ' |'])

OFF10 = '- **FE offset at ÷10:** −0.0228 counts per step, the same as at ÷1.'
DAC_NEW = f'''
- **FE offset and FE gain in volts** (front end B, the channel 2 BNC, with the CAL signal; docs/12 §11.14)
  [measured 2026-12-14]:
  - Offset: −61.9 µV per step at the input of the hybrid, the same at every gain code and gain step. So
    ±0.507 V over the 14 bits. The counts per step follow the gain.
  - Gain at ×1, in divisions per volt at the input of the hybrid (32 counts are one division), and the offset
    code that puts 0 V on 0 counts:

{gt}

  - The gain is flat below 0x0C00 and above 0x3400. Between 0x1000 and 0x3000 one code is 0.03 % of gain.
  - The curve of the original firmware (docs/03 §1.1) is 9 to 14 % higher from 0x2000 to 0x2C00, and within
    5.5 % elsewhere.'''
BELOW = '  - Codes below 0x2000 give 0 V, not the negative level of the nominal curve.'
LEV_NEW = f'''
  - **Levels against the 1.000 V of 0x3FFF** (ratios of steps, docs/12 §11.14) [measured 2026-12-14]:

{lt}

    - The line runs from zero at code 8191.8 to 1.000 V at 0x3FFF: 0.12208 mV per code.
    - So the slope is 0.2 % over that line below 0.5 V, and under it by as much from 0.5 V to 1 V. The step
      into 0x3000 is normal, so it is not the weight of bit 12. The cause is [open].
    - Bit 9 weighs about 1.3 codes too much.
    - After a change of the code the level creeps: the step is 0.1 % off after 1 s, 0.05 % after 2 s and
      settled after 4 s.
    - The low level of the BNC is 0.36 mV lower while the code is above 0x2000.'''
edit('docs/chips/lc584/precision_dac.md', [
    (OFF10, OFF10 + DAC_NEW),
    (BELOW, BELOW + LEV_NEW),
    ('- Role of "DI cal signal" [open].',
     '- Role of "DI cal signal" [open].\n'
     '- Why the CAL level (DAC E address 1) bends by 0.2 % between 0.5 V and 1 V (§6) [open].'),
], guard='FE offset and FE gain in volts')

di = d['di']; g = d['di_gain']; o = d['di_offset']
hx = lambda x: ', '.join(f'0x{x[k]:03X}' for k in 'abcd')
sp = lambda r: (max(r['steps'].values()) - min(r['steps'].values())) / (sum(r['steps'].values()) / 4) * 100
ms = lambda r: max(r['mid'].values()) - min(r['mid'].values())
OLD = ('- With the calibration square wave and all fields at 0x200, the four ADCs of a channel agree within 1 to 3.5\n'
       '  counts on a swing of 100 to 120 (docs/12 §11.4). The calibration has that much to trim.')
HAM_NEW = f'''
- **Trims found for record 3 at 100 MS/s** [measured 2026-12-14], on a step of 157 counts from the CAL BNC
  (docs/12 §11.14): gain a, b, c, d = {hx(g)}; offset = {hx(o)}.
  - Before, with all fields at 0x200: the four steps {sp(di[0]):.1f} % apart, the middles of the step {ms(di[0]):.2f} counts apart.
    After: {sp(di[-1]):.2f} % and {ms(di[-1]):.2f} counts.
  - Three passes with the slopes above. A second run gave the same codes within one step.
- **The ADCs have a pattern that repeats every 8 counts** [measured 2026-12-14]. A step of 160 to 200 counts
  reads up to ±0.1 % differently when its two ends move by a few counts. Places 8 counts apart read alike.
  - Each of the four ADCs has its own pattern: ADC d of record 3 moves from +0.15 to −0.19 %.
  - The mean over four places 2 counts apart is within 0.01 % of the mean over 16 places.
  - Along the range a step of 20 counts changes by −2.3 to +1.6 % (0.4 counts) with its place.'''
edit('docs/chips/lc584/ham435_digitizer.md', [(OLD, OLD + HAM_NEW)], guard='Trims found for record 3')

edit('docs/log/gain_calibration.md', [], append=mk12.build(), guard='## 11.14')
