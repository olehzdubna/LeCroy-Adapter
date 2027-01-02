"""Doc edits for the gain calibration of the channel 3 input (docs/12 new 11.15, the chip notes, the tools README).
Every replacement must match once. Run from the gaincal folder."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mk15
R = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../..'))
d, d1, oc = mk15.d, mk15.d1, mk15.oc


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


vd = mk15.frag.vd
T = d['table']; assert len(T) == 12
path = lambda t: f'÷{t["att"]}' + (f' ×{t["step"]}' if t['step'] != 1 else '')
codes = '\n'.join(['    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[:6]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[:6]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[:6]) + ' |', '',
                   '    | V/div | ' + ' | '.join(vd(t['vdiv']) for t in T[6:]) + ' |', '    |' + '---|' * 7,
                   '    | Path | ' + ' | '.join(path(t) for t in T[6:]) + ' |',
                   '    | Gain code | ' + ' | '.join(f'0x{t["code"]:04X}' for t in T[6:]) + ' |'])
# the figures that the fixed text below states
a = d['att']; c = d['curves']; di = d['di'][-1]
assert f'{a["10"]:.3f}' == '9.848' and f'{a["100"]:.2f}' == '97.17' and f'{a["100"] / a["10"]:.3f}' == '9.867'
assert f'{c["1"][0][1] / 32:.2f}' == '8.68' and f'{c["1"][-1][1] / 32:.1f}' == '119.3'
assert [di['gain'][x] for x in 'abcd'] == [0x1fc, 0x222, 0x1fb, 0x1ec]
assert [di['offset'][x] for x in 'abcd'] == [0x211, 0x1ec, 0x201, 0x201]
assert f'{oc["carry"]:.2f}' == '-1.87' and f'{oc["plain"]:.2f}' == '-0.98' and f'{oc["plain_sd"]:.2f}' == '0.16'
assert [t['code'] for t in T if t['vdiv'] == 0.002] == [0x2d66]

# ---- docs/chips/lc584/front_end.md
FE_NEW = f'''- **Gain calibration of channel 3 with the CAL signal [measured 2026-12-14]** (docs/12 §11.15). The same
  method.
  - Attenuators: ÷10 = 9.848 and ÷100 = 97.17 (÷100 against ÷10: 9.867). Against channel 2: −0.05 % and
    +0.12 %.
  - Gain steps: ×2 = 2.039 and ×5 = 5.291 of ×1. That is 2.8 and 3.2 % more than on channel 2.
  - Gain DAC at ×1: 8.68 divisions per volt at 0x0000 to 119.3 at 0x3FFF. Against channel 2 the curve runs
    from −5.4 % (0x1400) to +6.6 % (0x0400).
  - Offset DAC: −61.8 µV per step. The amplifier has −5 mV of its own offset. So the offset code for 0 V on 0
    counts is 8112 to 8205, next to 0x1FFF.
    - The step of that DAC from 0x1FFF to 0x2000 is 1.9 plain steps (precision_dac.md §6).
  - **Gain codes for 32 counts per division:**

{codes}

  - The second pass agrees within 0.12 % (rms 0.06 %, 20 readings). The codes of 2 mV and 1 V/div are about 3
    codes off (0.1 %). They were not tuned again.
  - The codes differ from those of channel 2 by −241 to +154. One code is 0.03 %, so that is up to 7 % in
    gain.
  - **This ÷10 path has no tail.** ÷1 and ÷10 both show a small excess instead: 0.15 to 0.28 % from 5 to 20 µs
    after the edge.
  - Noise at 2 mV/div (×5, gain DAC 0x2D66): 4.6 counts rms at ÷1 with the CAL cable on (0.29 mV), with lines
    at 12 and 40 MHz from the cable. At ÷10 it is 3.0 counts (0.19 mV).
  - The ÷1 and ÷10 readings of one gain code agree within 0.01 % on average here. On channel 2 they are
    0.05 % apart. That points at the ÷10 factor of channel 2: 9.848, not 9.853 [inferred].
  - Channels 1 and 4 are not measured yet [open].'''
edit('docs/chips/lc584/front_end.md', [
    ('''  - The gains differ by up to 10 % between the channels. Channel 2 has measured gain codes (below); the other
    three have none yet.''',
     '''  - The gains differ by up to 10 % between the channels. Channels 2 and 3 have measured gain codes (below);
    channels 1 and 4 have none yet.'''),
    ('  - Channels 1, 3 and 4 are not measured yet [open].', FE_NEW),
    ('''- Gain calibration: channel 2 is measured (§3.4, docs/12 §11.14). Channels 1, 3 and 4, and a table in the
  firmware, are [open].''',
     '''- Gain calibration: channels 2 and 3 are measured (§3.4, docs/12 §11.14, §11.15). Channels 1 and 4, and a
  table in the firmware, are [open].'''),
    ('- The EEPROM attenuator factors against the measured 9.853 and 97.05 [open].',
     '''- The EEPROM attenuator factors against the measured 9.853 and 97.05 (channel 2) and 9.848 and 97.17
  (channel 3) [open].'''),
    ('- The compensation of the ÷10 divider of channel 2: a tail of 0.5 % over 50 µs (§3.4) [open].',
     '''- The compensation of the ÷10 divider of channel 2: a tail of 0.5 % over 50 µs (§3.4) [open].
- The excess of 0.15 to 0.28 % in the first 20 µs after an edge on channel 3, at ÷1 and ÷10 (§3.4) [open].'''),
], guard='Gain calibration of channel 3')

# ---- docs/chips/lc584/ham435_digitizer.md
OLD = '  - Three passes with the slopes above. A second run gave the same codes within one step.'
HAM_NEW = '''
- **Trims found for record 2 at 100 MS/s** [measured 2026-12-14], on a step of 152 counts (docs/12 §11.15):
  gain a, b, c, d = 0x1FC, 0x222, 0x1FB, 0x1EC; offset = 0x211, 0x1EC, 0x201, 0x201.
  - Before, with all fields at 0x200: the four steps 1.8 % apart, the middles of the step 2.41 counts apart.
    After: 0.02 % and 0.16 counts.
  - On the steps of 156 to 163 counts of the volt settings the four are 0.08 to 0.13 % apart: ADCs a and c
    about 0.05 % over the mean, b and d as much under it. Record 3 has 0.02 to 0.04 % there. The cause is
    [open].'''
edit('docs/chips/lc584/ham435_digitizer.md', [(OLD, OLD + HAM_NEW)], guard='Trims found for record 2')

# ---- docs/chips/lc584/precision_dac.md
PICK = [0x0000, 0x1000, 0x1400, 0x1800, 0x1C00, 0x2000, 0x2400, 0x2800, 0x2C00, 0x3000, 0x3FFF]
z = dict(zip([r[0] for r in c['1']], mk15.zeros(d))); s1 = {r[0]: r[1] for r in c['1']}
row = lambda name, f: f'    | {name} | ' + ' | '.join(f(k) for k in PICK) + ' |'
DAC_TAB = '\n'.join([row('Code', lambda k: f'0x{k:04X}'), '    |' + '---|' * 12,
                     row('Div/V', lambda k: f'{s1[k] / 32:.2f}'), row('Zero code', lambda k: f'{z[k]:.0f}')])
OLD = '''  - The curve of the original firmware (docs/03 §1.1) is 9 to 14 % higher from 0x2000 to 0x2C00, and within
    5.5 % elsewhere.'''
DAC_NEW = f'''
- **The same for front end C, the channel 3 BNC** (docs/12 §11.15) [measured 2026-12-14]:
  - Offset: −61.8 µV per step at the input of the hybrid.
  - **The step from 0x1FFF to 0x2000 is 1.9 plain steps:** −1.87 counts against −0.98, at 16,000 counts per
    volt. So the top bit weighs about 0.9 step (56 µV) too much.
    - The 14 other steps from 0x1FF8 to 0x2007 are alike within the noise (sd 0.16 counts).
    - The zero of this channel lies at that carry (zero codes below). The other carries and the other
      channels are not measured [open].
  - Gain at ×1 and the offset code that puts 0 V on 0 counts:

{DAC_TAB}

  - Against front end B the gain is 6.4 % higher at 0x0000, 5.4 % lower at 0x1400 and 1.7 % higher at 0x3FFF.
    So each channel needs its own curve.'''
edit('docs/chips/lc584/precision_dac.md', [
    (OLD, OLD + DAC_NEW),
    ('- Why the CAL level (DAC E address 1) bends by 0.2 % between 0.5 V and 1 V (§6) [open].',
     '''- Why the CAL level (DAC E address 1) bends by 0.2 % between 0.5 V and 1 V (§6) [open].
- The FE offset DAC of front end C: the step into 0x2000 is 1.9 steps (§6). The other carries and the other
  channels [open].'''),
], guard='The same for front end C')

# ---- tools/lc584_proto/README.md
edit('tools/lc584_proto/README.md', [
    ('''Host scripts for the gain calibration of one input with the CAL BNC cabled to that input; the method and the results
are in docs/12 §11.14. They use the firmware's `lc584` commands over the command port (BBB at 192.168.1.43, `HOST`
in `gcal.py`) and need `lc584 init` and the set-up of §11.14 first. They write to the front end, the DACs and the
calibrator latch of the acquisition board. Run them from the folder, one at a time.''',
     '''Host scripts for the gain calibration of one input with the CAL BNC cabled to that input; the method and the results
are in docs/12 §11.14 (channel 2 input) and §11.15 (channel 3 input). They use the firmware's `lc584` commands over
the command port (BBB at 192.168.1.43, `HOST` in `gcal.py`) and need `lc584 init` and the set-up of §11.14 first.
They write to the front end, the DACs and the calibrator latch of the acquisition board. Run them from the folder,
one at a time.'''),
    ('''| `att.py`, `att2.py`, `dnl.py`, `relax.py`, `span.py`, `gdep.py`, `phase.py` | the single tests behind §11.14 |''',
     '''| `att.py`, `att2.py`, `dnl.py`, `relax.py`, `span.py`, `gdep.py`, `phase.py` | the single tests behind §11.14 |
| `oscan.py`, `orelax.py`, `odrive.py` | §11.15: level and noise at 2 mV/div; after an offset jump; after an overdrive |
| `ocarry.py <frame>` | §11.15: the steps of the offset DAC round 0x2000; writes `ocarry_frame<k>.json` |'''),
    ('''| `doc/` | `frag.py` prints the tables of the docs from the JSON files; `mk12.py`, `docs_v4.py` built the text |
| `*.json`, `*.log` | results of 2026-12-13/14 for the channel 2 input (front-end frame 1, record 3) |''',
     '''| `doc/` | `frag.py` prints the tables of the docs from the JSON files; `mk12.py`, `docs_v4.py` built the text |
| `doc/mk15.py`, `doc/docs_ch3.py` | the same for §11.15 (channel 3 input) |
| `*.json`, `*.log` | results of 2026-12-13/14 for the channel 2 input (front-end frame 1, record 3) |
| `*_frame2*.json`, `*2_v4.log`, `sqcheck2*.log`, `o*2.log` | results for the channel 3 input (frame 2, record 2) |'''),
], guard='§11.15')

# ---- docs/log/gain_calibration.md (docs/12 until 2027-01-01)
edit('docs/log/gain_calibration.md', [
    ('''    good to about 0.02 %, so the gap is at the edge of their errors. Its source is [open].''',
     '''    good to about 0.02 %, so the gap is at the edge of their errors. Channel 3 does not show it. That points
    at the ÷10 factor of this channel: 9.848, not 9.853 (§11.15) [inferred].'''),
    ('  - The other three inputs. Each needs the CAL cable on its BNC.',
     '  - The channel 4 and channel 1 inputs (channel 3: §11.15). Each needs the CAL cable on its BNC.'),
], append=mk15.build(), guard='## 11.15')
