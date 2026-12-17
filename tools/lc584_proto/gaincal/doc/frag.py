"""Markdown fragments (tables) for the calibration notes, from the JSON files of a run.
usage: frag.py <frame> [cal json] [closure json] [caldac json]"""
import sys, json, statistics as st
NOM = [8.4, 8.45, 8.55, 8.8, 10, 13.33, 18.45, 25.53, 35.33, 48.89, 67.66, 93.64, 110, 117, 117.5, 117.8, 118]
C0 = 8191.79

def vd(v):
    return f'{v * 1000:g} mV' if v < 1 else f'{v:g} V'

def mv(v):
    return f'{v * 1000:.3f}' if v < 0.2 else f'{v * 1000:.2f}'

def levels(dac):
    """the CAL level table: code, level, against the line, ratio, range of the single ratios"""
    out = ['  | Code | Level, mV | Against the line, % | Measured as | Single runs |', '  |---|---|---|---|---|',
           '  | 0x3FFF | 1000.00 | (reference) | | |']
    V = {int(c, 16): v for c, v in dac['volts'].items()}
    for c in sorted(dac['detail'], key=lambda x: -int(x, 16)):
        x = dac['detail'][c]; code = int(c, 16); line = (code - C0) / (0x3fff - C0)
        f = x['f']; m = sum(f) / len(f)
        thru = '÷10' if x['against'] == '3fff' else '÷1'
        out.append(f'  | 0x{c.upper()} | {mv(V[code])} | {(V[code] / line - 1) * 100:+.2f} | 0x{x["against"].upper()} / {m:.4f}, '
                   f'{x["n"]} tiles through {thru} | {min(f):.4f} to {max(f):.4f} ({len(f)}) |')
    return '\n'.join(out)

def adcs(d):
    di = d.get('di') or []
    if not di: return '  (no data)'
    a, b = di[0], di[-1]; X = 'abcd'
    sp = lambda r: max(r['steps'].values()) - min(r['steps'].values())
    mean = lambda r: sum(r['steps'].values()) / 4
    out = ['  | | ADC a | b | c | d | Spread |', '  |---|---|---|---|---|---|',
           '  | Step, all trims 0x200 | ' + ' | '.join(f'{a["steps"][x]:.2f}' for x in X) + f' | {sp(a):.2f} ({sp(a) / mean(a) * 100:.1f} %) |',
           '  | Gain code found | ' + ' | '.join(f'0x{b["gain"][x]:03X}' for x in X) + ' | |',
           '  | Offset code found | ' + ' | '.join(f'0x{b["offset"][x]:03X}' for x in X) + ' | |',
           '  | Step with these codes | ' + ' | '.join(f'{b["steps"][x]:.2f}' for x in X) + f' | {sp(b):.2f} ({sp(b) / mean(b) * 100:.2f} %) |']
    msp = lambda r: max(r['mid'].values()) - min(r['mid'].values())
    return '\n'.join(out) + f'\n  mid levels: {msp(a):.2f} counts apart before, {msp(b):.2f} after'

def att(d):
    out = []
    for key, name in (('10', '÷10 against ÷1'), ('100', '÷100 against ÷10')):
        rows = d['att_tiles'][key]; cfg = {}
        for r in rows: cfg.setdefault((r['step'], r['gain'], r['amp']), []).append(r)
        for (s_, g, a), rr in cfg.items():
            f = [x for r in rr for x in r['f']]
            lows = ', '.join('%.1f' % r['low'] for r in rr)
            out.append(f'  {name}: x{s_}, gain 0x{g:04X}, CAL 0x{a:04X}, big step {rr[0]["S"][0]:.0f}: '
                       + ', '.join(f'{sum(r["f"]) / 2:.4f}' for r in rr) + f' (lows {lows}); mean {sum(f) / len(f):.4f}')
        fs = d['att10_f' if key == '10' else 'att100_f']
        out.append(f'  {name}: mean {sum(fs) / len(fs):.4f} of {len(fs)} runs, {min(fs):.4f} to {max(fs):.4f}, sd {st.stdev(fs):.4f} '
                   f'({st.stdev(fs) / (sum(fs) / len(fs)) * 100:.3f} %), standard error {st.stdev(fs) / len(fs) ** 0.5 / (sum(fs) / len(fs)) * 100:.3f} %')
    out.append(f'  factors: {d["att"]}')
    return '\n'.join(out)

def curve(d):
    c = d['curves']; out = ['  | Gain code | ×1 | Nominal ×1 | ×2 | ×5 | Level through | Zero-offset code, ×1 |', '  |---|---|---|---|---|---|---|']
    r2 = []; r5 = []
    for i, (code, s1, i1) in enumerate(c['1']):
        s2, i2 = c['2'][i][1], c['2'][i][2]; s5, i5 = c['5'][i][1], c['5'][i][2]
        f = lambda s: f'{s / 32:.2f}' if s else '–'
        th = [(x or {}).get('att', 1) for x in (i1, i2, i5)]
        thru = f'÷{th[0]}' if len(set(th)) == 1 else '; '.join(f'×{n} ÷{t}' for n, t in zip((1, 2, 5), th))
        z = c['1d'][i][2].get('zero') if c['1d'][i][2] else None
        if z is None and i1: z = i1.get('zero')
        out.append(f'  | 0x{code:04X} | {f(s1)} | {NOM[i]:g} | {f(s2)} | {f(s5)} | {thru} | {z:.0f} |' if z else
                   f'  | 0x{code:04X} | {f(s1)} | {NOM[i]:g} | {f(s2)} | {f(s5)} | {thru} | – |')
        if s1 and s2: r2.append(s2 / s1)
        if s1 and s5: r5.append(s5 / s1)
    s = [x[1] for x in c['1'] if x[1]]
    out.append(f'  x1: {min(s):.0f} to {max(s):.0f} counts per volt, factor {max(s) / min(s):.2f}')
    out.append(f'  x2/x1: mean {sum(r2) / len(r2):.4f} ({min(r2):.4f} to {max(r2):.4f}); x5/x1: mean {sum(r5) / len(r5):.4f} ({min(r5):.4f} to {max(r5):.4f})')
    d1 = [(a[0], a[1] / b[1]) for a, b in zip(c['1'], c['1d']) if a[1] and b[1] and (a[2] or {}).get('att') == 10]
    out.append('  top of x1, through /10 against through /1: ' + ', '.join(f'{k:04x} {v:.4f}' for k, v in d1))
    z5 = [x[2].get('zero') for x in c['5'] if x[2] and x[2].get('zero')]
    k1 = [x[2]['k'] / x[1] * 1e6 for x in c['1d'] if x[2] and x[2].get('k')]
    k2 = [x[2]['k'] / x[1] * 1e6 for x in c['2'] if x[2] and x[2].get('k')]
    k5 = [x[2]['k'] / x[1] * 1e6 for x in c['5'] if x[2] and x[2].get('k')]
    out.append(f'  zero-offset code at x5: {z5[0]:.0f} to {z5[-1]:.0f}; offset step uV at the hybrid input: x1 {sum(k1) / len(k1):.2f} '
               f'({min(k1):.2f} to {max(k1):.2f}), x2 {sum(k2) / len(k2):.2f}, x5 {sum(k5) / len(k5):.2f}')
    return '\n'.join(out)

def table(d):
    out = ['  | V/div | Attenuator, step | Wanted, counts/V | Gain code | Reached, % | Tuned through | Check in the setting | Error, % '
           '| Zero-offset code | Counts per offset step |', '  |---|---|---|---|---|---|---|---|---|---|']
    for t in d['table']:
        if not t.get('code'):
            out.append(f'  | {vd(t["vdiv"])} | ÷{t["att"]}, ×{t["step"]} | {t["Sh_target"]:.1f} | – | | | | | | |'); continue
        chk = f'{t["direct_step"]:.1f} at 0x{t["direct_amp"]:04X} | {t["direct_err"]:+.2f}' if 'direct_step' in t else '– | –'
        z = f'{t["zero"]:.0f} | {t["k"]:.4f}' if t.get('zero') else '– | –'
        out.append(f'  | {vd(t["vdiv"])} | ÷{t["att"]}, ×{t["step"]} | {t["Sh_target"]:.1f} | 0x{t["code"]:04X} | {t["err"]:+.2f} | '
                   f'÷{t["through"]}, {t["through_step"]:.1f} at 0x{t["through_amp"]:04X} | {chk} | {z} |')
    out.append('  ADC spread %: ' + ', '.join(f'{vd(t["vdiv"])} {t["adc_spread"]:.2f}' for t in d['table'] if 'adc_spread' in t))
    out.append('  tuning steps: ' + ', '.join(f'{vd(t["vdiv"])} {len(t["hist"])}' for t in d['table'] if 'hist' in t))
    return '\n'.join(out)

def closure(cl):
    out = []; by = {}
    for v, m, c, s, n, e in cl: by.setdefault(v, []).append(f'÷{m} 0x{c:04X} {s:.2f} {e:+.3f}')
    for v, r in by.items(): out.append(f'  {vd(v)}: ' + '; '.join(r))
    for key, name in ((2, 'by level'), (1, 'by attenuator')):
        g = {}
        for x in cl: g.setdefault(x[key], []).append(x[5])
        out.append(f'  {name}: ' + '; '.join((f'0x{k:04X}' if key == 2 else f'÷{k}') + f' {sum(v) / len(v):+.3f} ({len(v)})' for k, v in sorted(g.items())))
    e = [x[5] for x in cl]
    out.append(f'  all {len(e)}: {min(e):+.3f} to {max(e):+.3f}, mean {sum(e) / len(e):+.3f}, rms {(sum(x * x for x in e) / len(e)) ** 0.5:.3f}')
    return '\n'.join(out)

if __name__ == '__main__':
    K = sys.argv[1]
    d = json.load(open(sys.argv[2] if len(sys.argv) > 2 else f'cal_frame{K}.json'))
    cl = json.load(open(sys.argv[3] if len(sys.argv) > 3 else f'closure_frame{K}.json'))
    dac = json.load(open(sys.argv[4] if len(sys.argv) > 4 else 'caldac.json'))
    print(f'frame {K}, record {d["record"]}, version {d["version"]}, {d["date"]}, ok {d["ok"]}, errors {d["errors"]}; levels {dac["date"]}')
    for name, s in (('LEVELS', levels(dac)), ('ADCS', adcs(d)), ('ATT', att(d)), ('CURVE', curve(d)), ('TABLE', table(d)), ('CLOSURE', closure(cl))):
        print(f'--- {name}'); print(s)
