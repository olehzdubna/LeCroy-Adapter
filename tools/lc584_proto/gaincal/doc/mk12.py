"""Builds the text of docs/12 section 11.14 (gain calibration of one input) from the JSON files of the run.
usage: mk12.py  (run from the gaincal folder; prints the section)"""
import sys, json, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import frag

K = 1
d = json.load(open(f'cal_frame{K}.json')); cl = json.load(open(f'closure_frame{K}.json')); dac = json.load(open('caldac.json'))
assert d['version'] == 4 and d['ok'] and d['errors'] == 0 and dac['ok']


def body(t, indent='  '):
    """table text from frag: unicode minus in the cells, the wanted indent"""
    out = []
    for i, line in enumerate(t.split('\n')):
        if not line.startswith('  |'): continue
        cell = line[2:]
        if i >= 2: cell = cell.replace('-', '−').replace('+0.00 ', '0.00 ').replace('−0.00 ', '0.00 ')
        out.append(indent + cell)
    return '\n'.join(out)


def codes():
    out = ['  | V/div | Path | Wanted | Gain code | Reached, % | Tuned through | Check in the setting | Error, % | Zero | Per step |',
           '  |---|---|---|---|---|---|---|---|---|---|']
    for t in d['table']:
        chk = f'{t["direct_step"]:.1f} at 0x{t["direct_amp"]:04X} | {t["direct_err"]:+.2f}' if 'direct_step' in t else '– | –'
        z = f'{t["zero"]:.0f} | {t["k"]:.4f}' if t.get('zero') else '– | –'
        out.append(f'  | {frag.vd(t["vdiv"])} | ÷{t["att"]}, ×{t["step"]} | {t["Sh_target"]:.1f} | 0x{t["code"]:04X} | {t["err"]:+.2f} | '
                   f'÷{t["through"]}, {t["through_step"]:.1f} at 0x{t["through_amp"]:04X} | {chk} | {z} |')
    return body('\n'.join(out))


def closure():
    by = {}
    for v, m, c, s, n, e in cl: by.setdefault(v, {}).setdefault(m, []).append(f'0x{c:04X}: {s:.2f}, {e:+.2f}')
    out = ['  | V/div | Gain code | Through ÷1 | Through ÷10 | Through ÷100 |', '  |---|---|---|---|---|']
    for t in d['table']:
        r = by.get(t['vdiv'], {})
        out.append(f'  | {frag.vd(t["vdiv"])} | 0x{t["code"]:04X} | ' + ' | '.join('; '.join(r.get(m, ['–'])) for m in (1, 10, 100)) + ' |')
    return body('\n'.join(out))


def stats():
    e = [x[5] for x in cl]; g = {}; a = {}
    for x in cl: g.setdefault(x[2], []).append(x[5]); a.setdefault(x[1], []).append(x[5])
    f = lambda v: f'{sum(v) / len(v):+.2f}'.replace('-', '−').replace('+0.00', '0.00').replace('−0.00', '0.00')
    return dict(n=len(e), lo=f'{min(e):+.2f}'.replace('-', '−'), hi=f'{max(e):+.2f}', mean=f([*e]),
                rms=f'{(sum(x * x for x in e) / len(e)) ** 0.5:.2f}',
                lev=', '.join(f'0x{k:04X} {f(v)}' for k, v in sorted(g.items())),
                att=', '.join(f'÷{k} {f(v)} ({len(v)})' for k, v in sorted(a.items())))


TEXT = '''### 11.14 Gain calibration with the CAL signal: the channel 2 input (2026-12-13/14)

- **Set-up:** the second BBB (192.168.1.43), firmware 1213-1523, no new build. Host scripts send the shell
  commands `lc584 fe`, `gain`, `offset`, `trim`, `dac`, `calosc` and `acq`.
  - The CAL BNC is cabled to the channel 2 BNC: front end 1, record channel 3 (§11.8). Four channels, 100 MS/s,
    records of 100,000 samples (1 ms). The CRT is off (§11.7).
  - Reference: the CAL level at code 0x3FFF of DAC E address 1 is 1.000 V within 0.2 % (§11.8). Every volt
    figure below is a ratio to it.
  - Scale: 32 ADC counts are one division, so a setting of v volts per division wants 32 / v counts per volt.
  - After a power-up: `ad init`, `ad reset 0`, `id`, `lc584 init`; then the front-end words 0x107E00, 0x407E00,
    0x107600, 0x407600, `lc584 calosc 0`, `wb 2343002c 3a` (DV = 1 kHz), `lc584 dac 2 2 2000` and
    `lc584 dac 2 1 3fff`.
  - **Warm-up:** the gain of the channel is 0.40 % high 5 minutes after power-on and 0.17 % high after 11
    minutes. After about 22 minutes it moves less than 0.005 % per minute. All figures are from a warm
    instrument.
- **Method:**
  - The signal is the pair of steady levels of the CAL BNC: latch 0x60 (ground) and 0x80 (the level of DAC E
    address 1). One record at each level; the step between the two means is the reading.
  - Before a step the offset DAC puts the ground level at minus half the step. So the step lies in the middle
    of the ADC range. Most steps are 160 counts high (5 divisions).
  - **A step is read at four places 2 counts apart** (ground level 3 and 1 counts under and over that place)
    and the four are averaged. The reason is the pattern of the ADCs (below).
  - **After a change of the amplitude DAC the script waits 4 s.** The reason is the creep of the level (below).
  - **Ratio of two steps by tiles:** the offset DAC puts the small step n times end to end over the span of
    the big one. The big step is read before and after. The ratio is n plus the sum of the gaps between the
    tiles, divided by the mean small step.
    - Both steps use the same part of the ADC range, so the curve of the ADCs drops out. The size of the offset
      steps does not count either: every level is measured.
    - Each ratio is run from four starting places 2 counts apart.
  - "Hybrid sensitivity" below is counts per volt at the input of the hybrid: the value at the BNC times the
    attenuator factor.
- **How good a reading is [measured]:**
  - The same step read again at once: within 0.01 counts.
  - **The ADCs have a pattern that repeats every 8 counts.** A step of 160 to 200 counts changes by up to
    ±0.1 % when its two ends move by a few counts (scans in steps of 1 count over 16 counts, gain codes 0x251F
    and 0x28A8). Places 8 counts apart read alike.
    - The four ADCs of the record move differently with the place: ADC d from +0.15 to −0.19 %.
    - Four places 2 counts apart give the mean of all 16 places within 0.01 %.
    - A test with places 8 counts apart showed nothing: it met the same phase of the pattern each time.
  - Along the range a step of 20 counts changes by −2.3 to +1.6 % (0.4 counts) with its place. The tiles
    take that out.
  - Noise in a record at the highest gain (×5, gain 0x3000, 17,600 counts/V), ground level on the BNC: 4.4
    counts rms at ÷1 (0.25 mV), with single peaks up to 42 counts, and 3.1 counts rms at ÷10.
    - At ÷1 there are lines at 12.000 MHz (0.11 mV amplitude), 24, 20, 40 and 28 MHz. At ÷10 they are gone.
      So they come in on the cable, as the rare peaks do. The amplifier alone has about 0.17 mV rms.
    - At ×1 and gain 0x1000 the record has 0.97 counts rms: the floor of the digitizer.
- **The CAL source: DAC E address 1 and the DV output [measured]:**
  - Zero: steps at codes 0x2010 to 0x2100 lie on a line that crosses zero at code 8191.8. With 1.000 V at
    0x3FFF one code is 0.12208 mV. Codes up to 0x2000 give the ground level.
  - The ground level itself is 0.36 mV lower while the code is above 0x2000.
  - **Levels**, each as a ratio to a larger one (tiles, 4 starting places, 2 readings each, gain 0x28A8):

@LEVELS@

    - "Against the line": the line from zero at code 8191.8 to 1.000 V at 0x3FFF.
    - So the levels from 25 mV to 0.5 V are 0.2 % above that line, and the 10 mV level 0.9 % (0.76 code). The
      scripts use the measured levels, not the line.
    - 0x2199 is on the line. Bit 9 of the DAC weighs about 1.3 codes too much: the steps of one code into
      0x2200, 0x2600, 0x2A00 and 0x2E00 measure 2.2 to 2.35 codes, the other carries 0.4 to 1.5.
    - The step into 0x3000 is 1.2 ± 0.4 codes. So the bend between 0.5 V and 1 V is not the weight of bit 12.
      Its cause is [open].
  - **The level creeps after a change of the code:**

    | Change, after 20 s at the first code | 1 s | 2 s | 4 s |
    |---|---|---|---|
    | 0x3FFF to 0x2333: step against the settled one, % | +0.10 | +0.05 | +0.005 |
    | 0x2333 to 0x3FFF | −0.065 | −0.04 | −0.015 |

    - A change of the attenuator relay alone leaves nothing (within ±0.02 %).
    - Without the wait the second big step of a level run read 0.045 to 0.05 % under the first. With 4 s the
      two ratios of a run agree within 0.03 %, with no order.
  - **The square wave against the steady levels:** the plateaus of the 1 kHz square wave, from 50 µs after an
    edge, give the steady step within 0.1 % (+0.03 to +0.07 % through ÷10, +0.02 to +0.10 % through ÷1). So
    the steady levels stand for the square wave.
- **The four ADCs of the digitizer (record 3)**, ÷1, ×1, gain 0x1000, a step of 157 counts [measured]:

@ADCS@

  - The middle of the step: @MID0@ counts apart before, @MID1@ after.
  - Three passes with the measured trim slopes (ham435_digitizer.md §2.3). The mean gain and the mean level of
    the four stay as they were.
  - A run with single-place readings gave the same codes within one step (gain b 0x22E, offset c 0x204).
  - With these codes the four ADCs agree within 0.02 to 0.04 % in the settings from 5 mV to 200 mV/div. The
    codes are for 100 MS/s (§11.11).
- **Attenuators [measured]:** one CAL level through both positions at one gain code, 10 tiles.

  | Run | ÷10 | ÷100 against ÷10 | ÷100 |
  |---|---|---|---|
  | 2026-12-13: 8 and 6 runs, single-place readings, no wait | 9.8511 | 9.8484 | 97.02 |
  | 2026-12-14 morning: 6 and 6 runs, the same way | 9.8555 | 9.8482 | 97.06 |
  | 2026-12-14: 8 and 8 runs, four starting places, 4 s wait | **@A10@** | **@A1000@** | **@A100@** |

  - The last run has two set-ups for each ratio: gain 0x1017 with level 0x3333 and gain 0x27F2 with 0x2333
    for ÷10; gain 0x27C4 with 0x3FFF at ×1 and gain 0x18D3 with 0x3333 at ×5 for ÷100 against ÷10.
  - Its 8 runs lie within @R10@ for ÷10 and within @R100@ for the second ratio.
    There is no order by place or set-up (sd 0.05 %). So each mean is good to about 0.02 %, and ÷100 to
    0.03 %.
  - **Check without tiles:** the step of 0x2333 through ÷1 over the step of 0x3FFF through ÷10, at one gain
    code, each averaged over 16 places: 0.98690 at gain 0x251F and 0.98722 at 0x28A8. With the level ratio
    @L2333@ of the table above that is ÷10 = @PAIR@, @PAIRD@ % from the tile figure.
    - With single-place readings and no wait the same check stood 0.08 to 0.11 % off.
  - Both factors are under the nominal 10 and 100, by 1.5 % and 2.9 %. The instrument keeps its own factors for
    each channel in the EEPROM (front_end.md §3.3). They were not read [open].
  - **The ÷10 path has a slow tail.** On the square wave through ÷10 the step is 0.5 % short from 5 to 20 µs
    after the edges and 0.1 % short from 20 to 50 µs. From 50 µs on it is within 0.07 % of the steady step.
    Through ÷1 there is no tail (within 0.1 % from 5 µs on). So it is the frequency compensation of the ÷10
    divider of this channel [inferred].
- **The gain DAC and the gain steps [measured]**, hybrid sensitivity in divisions per volt:

@CURVE@

  - ×1 runs from 261 to 3757 counts per volt, a factor of 14.4. The DAC acts between 0x0C00 and 0x3400; outside
    that the gain is flat.
  - The nominal curve is the one in the original firmware (docs/03 §1.1; its points are one code lower). The
    hybrid is within 5.5 % of it up to 0x1C00 and within 2 % from 0x3000 up. From 0x2000 to 0x2C00 it is 9 to
    14 % under it.
  - **×2 = 1.984** (1.979 to 1.988) and **×5 = 5.125** (5.106 to 5.136), the same at all 17 codes. The 2.07
    and 5.21 of §11.5 are from a step of 11 counts on channel 1; a step that small is good to a few percent.
  - The levels of this table have codes between the measured ones and are taken from the line. So the table
    is good to about 0.3 %. The eight top points of ×1, taken through ÷1 as well, agree within 0.35 %.
  - Between two points one gain code is 0.03 % (0.016 % under 0x1000). The curve is not a straight line in the
    logarithm there: a code taken that way is up to 3 % off. The codes of the next table were tuned by
    measurement.
- **The offset DAC [measured]:** −61.9 µV per step at the input of the hybrid, the same at every gain code
  (−62.4 to −61.7) and gain step (×2 −61.8, ×5 −61.4). So ±0.507 V in all, times the attenuator factor at
  the BNC.
  - The firmware's nominal ranges are ±1.3 V and ±0.511 V (1.3 V × 0.392857, the low range; docs/03 §1.1).
    The measured range is the low one. But our words have ctrl0 = 0, and the bit map reads ctrl0 = 1 as the
    low range (front_end.md §3.1). ctrl0 = 1 was not tried, so the sense of the bit is [open].
  - "Zero-offset code" is the offset code that puts 0 V at the BNC on 0 counts. It moves with the gain code,
    from 9126 to 8754 at ×1 and from 8922 to 8734 at ×5.
  - With the offset DAC at 0x1FFF the level is 7.1 counts + 32.6 mV × the hybrid sensitivity (within 1 count
    over the ×1 curve). So the amplifier has 33 mV of its own offset, and the digitizer 7 counts.
- **A gain code for each setting [measured]:**

@CODES@

  - "Path": attenuator and gain step of the firmware's range table (front_end.md §3.3).
  - "Wanted": the hybrid sensitivity, 32 / (V/div) times the attenuator factor, in counts per volt.
  - "Tuned through": the attenuator position and CAL level used for the tuning, and the step they give. The
    gain code was changed until the step, averaged over the four places, was right. "Reached" is the error of
    the code that was kept. The tuning took 2 to 6 codes.
  - "Check in the setting": a step with the attenuator and gain step of the setting itself.
    - 5 mV to 200 mV/div: within 0.05 %.
    - From 500 mV/div up the largest level gives 64 counts or less. The errors are 0.12 counts at most.
    - 2 mV/div: the 10 mV level would give 162 counts there, but the record touches the end of the scale
      (noise peaks). This code rests on the ÷10 and ÷100 factors (closure test below).
  - "Zero": the zero-offset code. "Per step": counts per step of the offset DAC.
  - The table of the morning (single-place readings) differs by 0 to 7 gain codes, 0.15 % at most.
- **Closure test [measured]:** every gain code of the table, measured again through each attenuator position
  and CAL level that gives 100 to 200 counts. Level code: step in counts, error in % against the table:

@CLOSURE@

  - All @N@ readings: @LO@ to @HI@ %, mean @MEAN@ %, rms @RMS@ %.
  - Mean by level: @LEV@.
  - Mean by attenuator: @ATT@.
  - The levels up to 0x2333 through ÷1 read 0.04 to 0.07 % under the larger levels through ÷10 at the same
    gain code. The check without tiles above shows the same gap (0.03 %). The two tile ratios in it are each
    good to about 0.02 %, so the gap is at the edge of their errors. Its source is [open].
  - 50 mV, 500 mV and 5 V/div were tuned with the reading that the test repeats. So their lines show only how
    well a reading repeats: 0.02 %.
  - With single-place readings and no wait the same test gave −0.16 to +0.06 %, rms 0.09 %.
- **How exact [inferred]:**
  - Against the CAL level of 1.000 V: about 0.1 % for every setting. The closure test shows that for 2 mV to
    2 V/div; 5 and 10 V/div rest on the same factors.
  - The CAL level itself is known to 0.2 % (§11.8). So about 0.3 % in volts. Not checked against a calibrated
    instrument yet.
  - Valid for a warm instrument, 100 MS/s, four channels, DC 1 MΩ, and for the plateau of a slow signal. The
    ÷10 tail above is not corrected.
- **State left:** channel 2 at 200 mV/div: front end 1 = 0x407E00, gain 0x251F, offset 0x2593 (0 V at −2.5
  divisions). Record 3 trims as above. The CAL BNC gives the 1 kHz square wave of 1.00 V: record 3 reads −84
  to 84. Front ends 0, 2, 3 are untouched (0x107E00, 0x107600, 0x407600).
  - `lc584 init` puts the trims back to 0x200, the gain to 0x1000 and the offset to 0x1FFF.
- **Software:** host scripts in `tools/lc584_proto/gaincal/`. The firmware has no table of codes and no
  calibration command yet.
  - `gcal.py`: steps, centring, place averaging, tiles. `daccal.py <frame> <gain>`: the CAL levels
    (`caldac.json`). `fecal.py <frame>`: the whole run for one input (`cal_frame<k>.json`), 26 minutes.
    `closure.py <frame>`: the closure test. `sqcheck.py`: square wave against steady levels. `warm.py`: waits
    for the warm-up.
  - Tests: `phase.py` (scan by place), `relax.py` (creep), `dnl.py` (DAC carries), `span.py`, `gdep.py`.
- **Open:**
  - The other three inputs. Each needs the CAL cable on its BNC.
  - Which part of the CAL level bends by 0.2 % between 0.5 V and 1 V. A DC reading of the BNC at 0x3FFF and
    0x2333 on a second instrument would tell, and would check the 1.000 V.
  - The EEPROM factors for ÷10 and ÷100, as a check of @A10S@ and @A100@.
  - The compensation of the ÷10 and ÷100 dividers (the 50 µs tail), per channel.
  - The settings from 500 mV/div up have a check with a small step only: the CAL BNC gives 1 V at most.
  - The calibration in the firmware (a new build). Trims and codes at the other sample rates and in the two-
    and one-channel modes. Drift with temperature. The 50 Ω path (not used: it needs the overload watch).
  - The source of the 12 MHz lines on the cable.'''


def build():
    s = stats(); a = d['att']; f10 = d['att10_f']; f100 = d['att100_f']
    l2333 = sum(dac['detail']['2333']['f']) / len(dac['detail']['2333']['f'])
    pair = (0.98690 + 0.98722) / 2 * l2333
    di = d['di']; msp = lambda r: max(r['mid'].values()) - min(r['mid'].values())
    rep = {'@LEVELS@': body(frag.levels(dac), '    '), '@ADCS@': body(frag.adcs(d)), '@CURVE@': body(frag.curve(d)),
           '@CODES@': codes(), '@CLOSURE@': closure(),
           '@MID0@': f'{msp(di[0]):.2f}', '@MID1@': f'{msp(di[-1]):.2f}',
           '@A10@': f'{a["10"]:.4f}', '@A10S@': f'{a["10"]:.3f}', '@A1000@': f'{a["100"] / a["10"]:.4f}', '@A100@': f'{a["100"]:.2f}',
           '@R10@': f'{min(f10):.3f} to {max(f10):.3f}', '@R100@': f'{min(f100):.3f} to {max(f100):.3f}',
           '@L2333@': f'{l2333:.4f}', '@PAIR@': f'{pair:.3f}', '@PAIRD@': f'{(pair / a["10"] - 1) * 100:+.2f}'.replace('-', '−'),
           '@N@': str(s['n']), '@LO@': s['lo'], '@HI@': s['hi'], '@MEAN@': s['mean'], '@RMS@': s['rms'], '@LEV@': s['lev'], '@ATT@': s['att']}
    t = TEXT
    for k, v in rep.items():
        assert k in t, k
        t = t.replace(k, v)
    assert '@' not in t, [x for x in t.split('\n') if '@' in x]
    return t


if __name__ == '__main__':
    t = build(); print(t)
    bad = [(i, len(x)) for i, x in enumerate(t.split('\n'), 1) if len(x) > 120]
    if bad: print('** over 120 columns:', bad, file=sys.stderr)
