"""Gain calibration of one input of the LC584 with the CAL BNC cabled to its BNC (fourth version).
usage: fecal.py <front-end frame 0..3> [--reuse [--curves]] [--trim160] [--zero] [--dacmap]
Stimulus: the two steady levels of the CAL BNC (ground and the level of DAC E/1, 1.000 V at 0x3FFF).
The amplitude DAC is not a straight line (bit 9 weighs about 1.3 codes too much). So the V/div table (stage 5) only
uses the codes whose level daccal.py measured against 0x3FFF (caldac.json), and reaches every hybrid sensitivity
through the attenuator that brings such a level to about 160 counts. The attenuator factors come from one CAL level
through both positions (stage 3, Cal.tile). The gain curves (stages 2, 4) still use the line: good to 0.2 .. 1 %.
Stages: 0 the zero of the amplitude DAC (--zero); 1 the four ADCs of the digitizer; 2 the gain DAC curve at x1;
3 the attenuators; 4 the curves at x1 (top part), x2, x5; 5 a gain code for each V/div; 6 the amplitude DAC at
small levels (--dacmap); 7 state left. --reuse takes stages 0 to 2 from cal_frame<k>.json, --curves stage 4 too.
--trim160 finds the trims of stage 1 on a step of 160 counts, the size of the step in the V/div settings: the trims
make the four ADCs equal only on the size of step that they are found on (docs/12 11.16). Without it the step is
what sens() settles on from 0.5 V at gain 1000 (152 to 166 counts on channels 2 to 4, 160.65 on channel 1).
Fourth version: every exact step is the mean over four places 2 counts apart (Cal.stepm), because the ADCs have a
pattern that repeats every 8 counts; the tile runs start at four such places too; 4 s pass after every change of
the amplitude DAC in the exact stages (its level creeps for 1 to 3 s).
Never: latch bits 0 and 4, the 50 ohm bit."""
import sys, time, json, math, os
import numpy as np
from gcal import *

args = sys.argv[1:]
K = int(args[0]); REUSE = '--reuse' in args; ZERO = '--zero' in args; DACMAP = '--dacmap' in args
CURVES = REUSE and '--curves' in args; TRIM160 = '--trim160' in args
C0 = 8191.8                                                     # code of the amplitude DAC for 0 V (frame 1, 2026-12-13)
VFS = 1.000                                                     # volts at 0x3FFF (the user's 12-bit scope)
SPAN = 160.0                                                    # counts wanted between the two levels
KV = -6.16e-5                                                   # volts at the hybrid input per offset step
CODES = [0x400 * i for i in range(16)] + [0x3fff]
ATTF = {1: 1.0, 10: 9.85, 100: 97.0}                            # attenuator factors, measured in stage 3
XST = {1: 1.0, 2: 1.985, 5: 5.13}                               # gain steps, first guess
DACV = {0x3fff: VFS}                                            # amplitude codes with a measured level (daccal.py)
if os.path.exists('caldac.json'):
    DACV.update({int(c, 16): v * VFS for c, v in json.load(open('caldac.json'))['volts'].items()})
volts = lambda code: DACV.get(code, (code - C0) * VFS / (0x3fff - C0))
acode = lambda v: int(round(C0 + v * (0x3fff - C0) / VFS))
t00 = time.time()
JS = f'cal_frame{K}.json'
old = json.load(open(JS)) if REUSE else {}
if REUSE: C0 = old['c0']
cal = Cal(K, n=100000)
PLACES = (-3.0, -1.0, 1.0, 3.0)                                 # counts; one period of the 8-count pattern of the ADCs
SETTLE = 4.0                                                    # s after a change of the amplitude DAC, exact stages
res = {'frame': K, 'record': cal.r + 1, 'vfs': VFS, 'date': time.strftime('%Y-%m-%d %H:%M'), 'version': 4, 'places': PLACES, 'settle': SETTLE,
       'dacv': {f'{c:04x}': v for c, v in sorted(DACV.items())}}

def sens(att, st, s_est, span=SPAN, reps=None, slope=False, v=None, a=None, places=None):
    """counts per volt at the BNC with the present gain code and front-end word; s_est is a first guess,
    v a fixed level in volts, a a fixed amplitude code, places the places of Cal.stepm (else one step).
    Returns dict(S, amp, step, low, o, k, adc, pp) or None."""
    sh = s_est * att                                # counts per volt at the hybrid input
    pp = 10.0; fixed = v is not None or a is not None
    if sh > 2500:                                   # the noise takes part of the scale: measure it at mid scale
        cal.centre(0, tol=8, kest=KV * sh); x = cal.m(); pp = x[3] - x[2]      # a 1 ms record has the rare peaks
        span = max(40.0, min(span, 236 - 1.1 * pp))
    if reps is None: reps = 2 if sh > 2500 else 1
    for attempt in range(7):
        ac = a if a is not None else acode(v) if v is not None else acode(min(VFS, span / s_est))
        if ac - C0 < 6:
            return None
        cal.ampl(ac); va = volts(ac)
        want = min(200.0, s_est * va)
        ke = KV * s_est * att
        if places:
            s = cal.stepm(want, places, reps, tol=max(0.3, 0.6 * abs(ke)), kest=ke)
        else:
            cal.centre(-want / 2, kest=ke)
            s = cal.step(reps)
        if s is None:                               # off the scale: the gain is higher than the guess, or a noise peak
            if fixed: return None
            s_est *= 1.4; span *= 0.92; continue
        S = s[0] / va
        if fixed or 0.55 * span <= s[0] <= 1.12 * span or (ac == 0x3fff and s[0] < span) or attempt == 6:
            out = {'S': S, 'amp': ac, 'step': s[0], 'low': s[2], 'o': cal.o, 'adc': s[1], 'k': None, 'pp': pp}
            if slope:                               # counts per offset step, from a move of about 40 counts
                d = int(round(40 / abs(KV * S * att))) or 1
                o0 = cal.o; cal.latch(GND); g0 = cal.m(20000)[0]
                cal.offset(o0 - d); g1 = cal.m(20000); cal.offset(o0)
                if not cal.sat(g1): out['k'] = (g1[0] - g0) / -d
                out['low'] = g0                     # the level that belongs to the offset code o
            return out
        s_est = S
    return None

def path(sh):
    """the attenuator through which a hybrid sensitivity is measured: /10 as soon as 1 V fills the step"""
    return 10 if sh >= 1400 else 1

def shm(st, sh_est, **kw):
    """counts per volt at the hybrid input (x step included) with the present gain code"""
    a = path(sh_est); cal.fe(a, st)
    r = sens(a, st, sh_est / ATTF[a], **kw)
    if r is not None: r['att'] = a; r['Sh'] = r['S'] * ATTF[a]
    return r

def interp(curve, s_target):
    """gain code for a sensitivity, on a measured curve [(code, S)]: straight lines in log S"""
    pts = [(c, math.log(s)) for c, s in curve if s]
    t = math.log(s_target)
    for (c0, l0), (c1, l1) in zip(pts, pts[1:]):
        if l1 > l0 and l0 <= t <= l1:
            return c0 + (t - l0) * (c1 - c0) / (l1 - l0), (l1 - l0) / (c1 - c0)
    return None, None

def local_slope(code):
    pts = [(c, math.log(s)) for c, s, _ in curves[1] if s]
    for (c0, l0), (c1, l1) in zip(pts, pts[1:]):
        if c0 <= code <= c1: return max((l1 - l0) / (c1 - c0), 3e-5)
    return 3e-5

def plan(sh, own=None, top=200.0, least=0):
    """the measured CAL level and the attenuator that give the largest step up to top counts for a hybrid
    sensitivity sh: (attenuator, amplitude code, counts) or None"""
    best = None
    for m in ((own,) if own else (1, 10, 100)):
        for c, v in DACV.items():
            n = sh * v / ATTF[m]
            if c >= least and n <= top and (best is None or n > best[2]): best = (m, c, n)
    return best

def tune(st, target, code):
    """gain code that gives the hybrid sensitivity target at step st, measured with a CAL level that is one
    comparison away from 0x3FFF (codes from 0x2800 up); returns (measurement, history)"""
    m, a, _ = plan(target, top=170.0 if target > 2500 else 200.0, least=0x2800)
    hist = []; best = None
    for n in range(6):
        cal.gain(code); cal.fe(m, st)
        r = sens(m, st, target / ATTF[m], reps=1, a=a, places=PLACES)
        if r is None: break
        r['att'] = m; r['Sh'] = r['S'] * ATTF[m]
        e = math.log(r['Sh'] / target); hist.append((cal.g, e))
        if best is None or abs(e) < abs(best[1]): best = (cal.g, e, r)
        if abs(e) < 0.0003: break
        sl = local_slope(cal.g)
        if len(hist) >= 2 and hist[-1][0] != hist[-2][0] and abs(hist[-1][1] - hist[-2][1]) > 0.004:
            s2 = (hist[-1][1] - hist[-2][1]) / (hist[-1][0] - hist[-2][0])
            if s2 > 0: sl = s2
        nxt = int(round(cal.g - e / sl))
        if nxt == cal.g or any(h[0] == nxt for h in hist): break    # closer than one step of the gain DAC
        code = nxt
    if best is None: return None, hist
    cal.gain(best[0])
    return best[2], hist

def curve_line(code, r, sh):
    zero = r['o'] - r['low'] / r['k'] if r['k'] else None
    say(f'   {code:04x}: {sh:9.1f}  {sh / 32:7.2f}  /{r.get("att", 1):<3} {r["step"]:6.2f} at {r["amp"]:04x}  {r["pp"]:4.0f}  '
        + (f'{zero:7.0f}  {r["k"]:.4f}' if zero is not None else '      -'))
    return (code, sh, {'att': r.get('att', 1), 'amp': r['amp'], 'step': r['step'], 'zero': zero, 'k': r['k'], 'adc': r['adc'], 'pp': r['pp']})

ok = False
curves = {}
try:
    say(f'== frame {K} (record ch{cal.r + 1})' + (', stages 0 to 2 from the earlier run' if REUSE else ''))
    cal.c('lc584 fe', show=True)
    cal.latch(GND); cal.ampl(0x3fff); cal.offset(0x1fff, wait=0.5); cal.gain(0x1000); cal.fe(1, 1)

    if ZERO:
        say('== 0  the zero of the amplitude DAC: /1 x5, gain 2000; step against the code, ground level at -95 and at -75')
        cal.fe(1, 5); cal.gain(0x2000); pts = []
        for low in (-95, -75):
            cal.ampl(0x2080); cal.centre(low, kest=-0.32); row = []
            for d in (16, 32, 48, 64, 96, 128, 160, 192, 224, 256):
                cal.ampl(0x2000 + d); s = cal.step()
                if s is not None: pts.append((d, s[0])); row.append(f'{d} {s[0]:.2f}')
            say(f'   ground at {low}: ' + ', '.join(row))
        kk, bb = np.polyfit([p[0] for p in pts], [p[1] for p in pts], 1)
        C0 = 0x2000 - bb / kk
        rs = [p[1] - (kk * p[0] + bb) for p in pts]
        say(f'   line: {kk:.4f} counts per code, zero at code {C0:.2f} (0x2000 {-bb / kk:+.2f}); residuals {min(rs):+.2f} .. {max(rs):+.2f} counts')
        cal.gain(0x1000); cal.fe(1, 1)
    res['c0'] = C0
    LSB = VFS / (0x3fff - C0)
    say(f'   amplitude DAC: 0 V at code {C0:.2f}, {LSB * 1e3:.5f} mV per code')

    PH = {'a': 3, 'b': 0, 'c': 1, 'd': 2}           # ADC -> sample of every four in the record
    if REUSE:
        tg, to = old['di_gain'], old['di_offset']; res['di'] = old['di']
        cal.c(f'lc584 trim {cal.r + 1} ' + ' '.join(f'{tg[x]:x} {to[x]:x}' for x in 'abcd'))
        say('== 1  the four ADCs: trims a b c d as found: gain ' + ' '.join(f'{tg[x]:03x}' for x in 'abcd') + ', offset ' + ' '.join(f'{to[x]:03x}' for x in 'abcd'))
    else:
        cal.c(f'lc584 trim {cal.r + 1} 200 200')
        say('== 1  the four ADCs: /1 x1, gain 1000, step of 160 counts, mean of four places; trims a b c d')
        cal.settle = SETTLE
        tg = {x: 0x200 for x in 'abcd'}; to = {x: 0x200 for x in 'abcd'}
        inv = lambda code: 1.2121 - 0.00039457 * code
        r0 = sens(1, 1, 320.0); n0 = r0['step']
        if TRIM160:
            cal.ampl(acode(volts(r0['amp']) * SPAN / n0)); n0 = SPAN
            say(f'   trim step of {SPAN:.0f} counts: amplitude code {cal.amp:04x} (code {r0["amp"]:04x} gave {r0["step"]:.2f} counts)')
        want_step = None; di = []
        for it in range(4):
            s = cal.stepm(n0, PLACES)
            if s is None: raise RuntimeError('stage 1: step off scale')
            st = {x: s[1][PH[x]] for x in 'abcd'}; lo = {x: s[4][PH[x]] for x in 'abcd'}; hi = {x: s[5][PH[x]] for x in 'abcd'}
            if want_step is None: want_step = sum(st.values()) / 4
            mid = {x: (lo[x] + hi[x]) / 2 for x in 'abcd'}
            say(f'   pass {it}: gain codes ' + ' '.join(f'{tg[x]:03x}' for x in 'abcd') + ' offset codes ' + ' '.join(f'{to[x]:03x}' for x in 'abcd'))
            say('           steps ' + ' '.join(f'{st[x]:.2f}' for x in 'abcd') + f' (spread {max(st.values()) - min(st.values()):.2f})'
                + '; mid levels ' + ' '.join(f'{mid[x]:.2f}' for x in 'abcd') + f' (spread {max(mid.values()) - min(mid.values()):.2f})')
            di.append({'gain': dict(tg), 'offset': dict(to), 'steps': st, 'mid': mid})
            if it == 3: break
            for x in 'abcd':
                tg[x] = max(0, min(0x3ff, int(round((1.2121 - inv(tg[x]) * st[x] / want_step) / 0.00039457))))
            cal.c(f'lc584 trim {cal.r + 1} ' + ' '.join(f'{tg[x]:x} {to[x]:x}' for x in 'abcd')); time.sleep(0.1)
            s = cal.stepm(n0, PLACES)
            if s is None: raise RuntimeError('stage 1: step off scale')
            mid = {x: (s[4][PH[x]] + s[5][PH[x]]) / 2 for x in 'abcd'}; mmid = sum(mid.values()) / 4
            for x in 'abcd':
                to[x] = max(0, min(0x3ff, int(round(to[x] + (mmid - mid[x]) / 0.0615))))
            cal.c(f'lc584 trim {cal.r + 1} ' + ' '.join(f'{tg[x]:x} {to[x]:x}' for x in 'abcd')); time.sleep(0.1)
        res['di'] = di
    res['di_gain'] = dict(tg); res['di_offset'] = dict(to); res['trim160'] = TRIM160

    HEAD = 'code, counts per volt at the hybrid input, div/V, measured through, step at amplitude code, noise p-p, zero-offset code, counts per offset step'
    if REUSE:
        curves[1] = [tuple(x) for x in old['curves'].get('1d', old['curves']['1'])]
        say('== 2  the gain DAC at /1 x1: from the earlier run')
    else:
        say(f'== 2  the gain DAC at x1, all through /1: {HEAD}')
        cal.settle = 0.1                            # the curves use line levels: good to 0.2 .. 1 % anyway
        cal.fe(1, 1); cur = []; s_est = 270.0
        for code in CODES:
            cal.gain(code)
            r = sens(1, 1, s_est, slope=True)
            if r is None:
                say(f'   {code:04x}: no measurement'); cur.append((code, None, None)); continue
            cur.append(curve_line(code, r, r['S'])); s_est = r['S'] * 1.25
        curves[1] = cur

    say('== 3  the attenuators: one CAL level through both positions at one gain code; the small step is put ten times')
    say('      end to end over the span of the big one with the offset DAC, so neither the DAC line nor the ADC line counts')
    c1 = [(c, s) for c, s, _ in curves[1] if s]
    cal.settle = SETTLE
    def ratio(big, small, cfgs, shifts=PLACES):
        fs = []; rows = []
        for st, a, cnt in cfgs:
            sh = cnt * ATTF[big] / volts(a)         # hybrid sensitivity for a big step of cnt counts
            code, _ = interp([(c, s * XST[st]) for c, s in c1], sh)
            if code is None:
                say(f'   /{small} against /{big}, x{st}, CAL {a:04x}: {sh:.0f} counts per volt is outside the curve'); continue
            cal.gain(code)
            for shift in shifts:
                try:
                    r = cal.tile((big, st, a), (small, st, a), 10, KV * sh, shift)
                except RuntimeError as e:
                    say(f'   /{small} against /{big}, x{st}, gain {cal.g:04x}, CAL {a:04x}: {e}'); continue
                fs.append(sum(r['f']) / 2); r.update(step=st, gain=cal.g, amp=a); rows.append(r)
                say(f'   /{small} against /{big}, x{st}, gain {cal.g:04x}, CAL {a:04x}: big {r["S"][0]:.2f} and {r["S"][1]:.2f} from '
                    f'{r["low"]:.1f}; small {r["s"]:.3f} ({r["lo"]:.3f} .. {r["hi"]:.3f}) -> {r["f"][0]:.4f}, {r["f"][1]:.4f}')
        if len(fs) < 3: raise RuntimeError(f'/{small} against /{big}: only {len(fs)} measurements')
        sd = float(np.std(fs, ddof=1))
        return sum(fs) / len(fs), sd, fs, rows
    f10, sd10, a10, t10 = ratio(1, 10, ((1, 0x3333, 190.0), (1, 0x2333, 190.0)))
    ATTF[10] = f10
    say(f'   /10 = {f10:.4f} (mean of {len(a10)}, {min(a10):.4f} .. {max(a10):.4f}, scatter {sd10 / f10 * 100:.3f} %)')
    f100, sd100, a100, t100 = ratio(10, 100, ((1, 0x3fff, 190.0), (5, 0x3333, 190.0)))
    ATTF[100] = f10 * f100
    say(f'   /100 against /10 = {f100:.4f} (mean of {len(a100)}, {min(a100):.4f} .. {max(a100):.4f}, scatter {sd100 / f100 * 100:.3f} %); '
        f'/100 = {ATTF[100]:.3f}')
    res['att'] = {str(k): v for k, v in ATTF.items()}; res['att10_f'] = a10; res['att100_f'] = a100
    res['att_tiles'] = {'10': t10, '100': t100}

    if CURVES:
        k10 = ATTF[10] / float(old['att']['10'])
        say(f'== 4  the gain DAC at x1, x2, x5: from the earlier run, the points measured through /10 times {k10:.5f}')
        for st in (1, 2, 5):
            curves[st] = [(c, s * k10 if s and i and i.get('att') == 10 else s, i) for c, s, i in old['curves'][str(st)]]
        curves['1d'] = [tuple(x) for x in old['curves'].get('1d', old['curves']['1'])]
    cal.settle = 0.1
    for st in (() if CURVES else (1, 2, 5)):
        say(f'== 4  the gain DAC at x{st}' + (', top part again through /10' if st == 1 else '') + f': {HEAD}')
        cur = []
        for i, code in enumerate(CODES):
            s1 = curves[1][i][1]
            if not s1: cur.append((code, None, None)); continue
            sh_est = s1 * XST[st]
            if st == 1 and path(sh_est) == 1:
                cur.append(curves[1][i]); continue          # measured through /1 already
            if REUSE and path(sh_est) == 1:
                o = old['curves'][str(st)][i]
                say(f'   {code:04x}: {o[1]:9.1f}  {o[1] / 32:7.2f}  /1   (earlier run, step {o[2]["step"]:.2f} at {o[2]["amp"]:04x})')
                o[2]['att'] = 1; cur.append(tuple(o)); continue
            cal.gain(code)
            try:
                r = shm(st, sh_est, slope=True)
            except RuntimeError as e:
                say(f'   {code:04x}: {e}'); r = None
            if r is None:
                say(f'   {code:04x}: no measurement'); cur.append((code, None, None)); continue
            cur.append(curve_line(code, r, r['Sh']))
        if st == 1:
            say('   through /10 against through /1 at the same code: ' + ', '.join(
                f'{c:04x} {a / b:.4f}' for (c, a, ia), (_, b, _) in zip(cur, curves[1]) if a and b and ia.get('att') == 10))
            curves['1d'] = curves[1]
        curves[st] = cur
    res['curves'] = {str(k): v for k, v in curves.items()}
    say('   code, x2/x1, x5/x1: ' + ' '.join(
        f'{c:04x} {(b / a if a and b else float("nan")):.3f} {(d / a if a and d else float("nan")):.3f};'
        for (c, a, _), (_, b, _), (_, d, _) in zip(curves[1], curves[2], curves[5])))

    cal.settle = SETTLE
    say('== 5  a gain code for each V/div (32 counts per division); CAL levels used, volts: '
        + ', '.join(f'{c:04x} {v:.5f}' for c, v in sorted(DACV.items())))
    say('      V/div, attenuator, step: wanted counts per volt at the hybrid input; gain code; reached within %, measured through;')
    say('      then a measured CAL level in the setting itself: step read at amplitude code, error %; spread of the four ADCs %;')
    say('      zero-offset code; counts per offset step')
    if len([c for c in DACV if c >= 0x2800]) < 3:
        say('   ** no caldac.json: the levels at 2fff and 2800 are taken from the straight line')
        for c in (0x2fff, 0x2800): DACV.setdefault(c, volts(c))
    table = []
    guess = {t['vdiv']: t.get('code') for t in old.get('table', [])}
    for vdiv in (0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10):
        a = 1 if vdiv < 0.1 else 10 if vdiv < 1 else 100
        st = 5 if vdiv < 0.005 else 2 if vdiv < 0.01 else 1
        target = 32.0 / vdiv                        # counts per volt at the BNC
        sh = target * ATTF[a]
        row = {'vdiv': vdiv, 'att': a, 'step': st, 'Sh_target': sh, 'code': None}; table.append(row)
        code = guess.get(vdiv)
        if code is None: code, _ = interp([(c, s) for c, s, _ in curves[st] if s], sh)
        if code is None:
            say(f'   {vdiv:g} V: /{a} x{st}: {sh / 32 / st:.1f} div/V at x1 is outside the curve'); continue
        r, hist = tune(st, sh, code)
        if r is None:
            say(f'   {vdiv:g} V: /{a} x{st}: no measurement'); continue
        e = (r['Sh'] / sh - 1) * 100
        row.update(code=cal.g, Sh=r['Sh'], err=e, through=r['att'], through_amp=r['amp'], through_step=r['step'], hist=hist)
        line = (f'   {vdiv:g} V: /{a} x{st}: {sh:8.1f}  {cal.g:04x}  {e:+.2f} through /{r["att"]} ({r["step"]:.1f} at {r["amp"]:04x}, '
                f'{len(hist)} settings);  ')
        own = plan(sh, own=a, top=170.0 if sh > 2500 else 200.0)
        cal.fe(a, st); d = sens(a, st, target, slope=True, a=own[1], places=PLACES) if own else None
        if d is None:
            say(line + 'no measurement in the setting itself'); continue
        ed = (d['S'] / target - 1) * 100
        zero = d['o'] - d['low'] / d['k'] if d['k'] else None
        sp = (max(d['adc']) - min(d['adc'])) / d['step'] * 100
        say(line + f'{d["step"]:.1f} at {d["amp"]:04x} {ed:+.2f};  {sp:.2f};  ' + (f'{zero:.0f}  {d["k"]:.4f}' if zero is not None else '-'))
        row.update(direct_step=d['step'], direct_amp=d['amp'], direct_err=ed, adc_spread=sp, zero=zero, k=d['k'], adc=d['adc'])
    res['table'] = table

    if DACMAP:
        say('== 6  the amplitude DAC at small levels: level in codes above the line through its zero and 0x3FFF')
        dm = []
        for st, vd, ds in ((5, 0.002, (8, 12, 16, 24, 32, 40, 48, 56, 64, 72)), (2, 0.005, (32, 48, 64, 96, 128, 160, 192))):
            t = [x for x in table if x['vdiv'] == vd][0]
            if not t.get('code'): continue
            cal.gain(t['code']); cpc = t['Sh'] * LSB; row = []
            for low in (-0.5, -0.4):
                cal.fe(1, st); cal.ampl(0x2000 + ds[-1]); cal.centre(low * ds[-1] * cpc, kest=KV * t['Sh'])
                for dd in ds:
                    cal.ampl(0x2000 + dd); s = cal.step(2)
                    if s is None: continue
                    dev = s[0] / cpc - (dd + 0x2000 - C0); dm.append((st, dd, low, s[0], dev)); row.append(f'{dd} {dev:+.2f}')
                say(f'   x{st}, gain {cal.g:04x}, {cpc:.3f} counts per code, ground at {low * ds[-1] * cpc:.0f}: ' + ', '.join(row)); row = []
        res['dacmap'] = dm

    say('== 7  left: 200 mV/div, 0 V at -2.5 divisions, the 1 kHz square wave of 1.00 V')
    t = [x for x in table if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    res['left'] = {'vdiv': 0.2, 'gain': cal.g, 'offset': cal.o, 'word': cal.word}
    ok = True
except Exception as e:
    say(f'** stopped: {type(e).__name__}: {e}')
    import traceback; traceback.print_exc(file=sys.stdout)
finally:
    if not ok:
        say('== end after a fault: gain 1000, offset 1fff, front end /10 DC')
        cal.gain(0x1000); cal.offset(0x1fff); cal.fe(10, 1)
    cal.ampl(0x3fff); cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4)))
    say(f'   this channel: gain {cal.g:04x}, offset {cal.o:04x}')
    res['errors'] = cal.errors + cal.lc.errors; res['ok'] = ok
    json.dump(res, open(JS if ok else f'cal_frame{K}_fault.json', 'w'), indent=1)
    say(f'errors: {cal.errors + cal.lc.errors}; {time.time() - t00:.0f} s'); cal.close()
sys.exit(0 if ok else 1)
