#!/usr/bin/env python3
"""smart584.py HOST: triggers on pulse width, interval and dropout on the LC584 (trig584 width, interval, dropout; docs/12 §11.27).
The CAL output on BNC 1: square waves (positive and negative pulses of half a period) and the 25 ns pulse, whose
pauses are the period less 25 ns.
  1. the delay lines' factory curves from the board's EEPROM
  2. every test (>=, <=, inside, outside) well inside and outside its limits: triggers or not, and where: the time from
     the end of the pulse or period to the trigger
  3. dropouts: with the period above and below the time, and the time from the edge to the trigger
  4. below 100 ns: dropouts by the time from the edge to the trigger, the 25 ns pulse's width against its record
  5. the limits themselves: where >= and <= change over, by halving, against the known width or period
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the edge trigger and
calbnc default."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def edge(h, falling, level=0):
    """ns from the nearest edge of that kind to the trigger, None without one"""
    d, p, best = h['data'][1], h['trig_pos'], None
    for i in range(1, len(d)):
        a, b = d[i - 1], d[i]
        if (a > level >= b) if falling else (a < level <= b):
            x = i - 1 + (level - a) / (b - a)
            if best is None or abs(p - x) < abs(best):
                best = p - x
    return None if best is None else best * h['sample_ns'] * h['decim']


def last_edge(h, falling, level=0):
    """ns from the last edge of that kind before the trigger to it, None without one"""
    d, p = h['data'][1], h['trig_pos']
    for i in range(min(len(d) - 1, int(p) + 1), 0, -1):
        a, b = d[i - 1], d[i]
        if (a > level >= b) if falling else (a < level <= b):
            x = i - 1 + (level - a) / (b - a)
            if x < p:
                return (p - x) * h['sample_ns'] * h['decim']
    return None


def width(h, level):
    """ns the pulse at the trigger is over the level, None without one"""
    d, p, up = h['data'][1], h['trig_pos'], None
    best = None
    for i in range(1, len(d)):
        a, b = d[i - 1], d[i]
        if a < level <= b:
            up = i - 1 + (level - a) / (b - a)
        elif a > level >= b and up is not None:
            x = i - 1 + (level - a) / (b - a)
            if best is None or abs(x - p) < abs(best[1] - p):
                best = up, x
    return None if best is None else (best[1] - best[0]) * h['sample_ns'] * h['decim']


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n, wait=60):
            """frames as NORMAL gets them: those that triggered, and how many did"""
            r = [frame(s, 1000, 1, wait, 0, 50) for _ in range(n)]
            return [h for h in r if h['status'] & 1]

        def fires(kind, lim, n=3):
            cmd(f'trig584 {kind} {lim}')
            k = len(shots(n))
            return k if k in (0, n) else -k

        print('1. factory curves')
        rc, out = a.cmd('trig584 std')[:2]
        verdict(not rc, out.strip())
        cmd('vert 1 200m dc -2.5 full')
        cmd('tb584 1 1000 exact 0 1234')
        try:
            print('2. the tests')
            # shape, Hz, slope, kind, the true width or period in ns
            for shape, hz, slope, kind, true in (
                    ('square', 1000000, 'pos', 'width', 500), ('square', 1000000, 'neg', 'width', 500),
                    ('square', 1000000, 'pos', 'interval', 1000), ('square', 1000000, 'neg', 'interval', 1000),
                    ('pulse', 1000000, 'neg', 'width', 975), ('pulse', 1000000, 'pos', 'width', 25),
                    ('pulse', 2000000, 'pos', 'interval', 500), ('square', 10000, 'pos', 'width', 50000),
                    ('square', 1000, 'pos', 'interval', 1000000)):
                cmd(f'calbnc cal {shape} {hz} 1000')
                cmd(f'trig584 1 {slope} 0')
                lo, hi = true * 0.8, true * 1.2
                res = []
                for lim, want in ((f'gt {lo}', 1), (f'gt {hi}', 0), (f'lt {hi}', 1), (f'lt {lo}', 0),
                                  (f'lt {hi} gt {lo}', 1), (f'lt {hi * 2} gt {hi}', 0),
                                  (f'lt {lo} gt {hi}', 0), (f'lt {hi} gt {hi * 2}', 1)):
                    if any(float(x) < 100 for x in lim.split()[1::2]):
                        continue
                    res.append((lim, want, fires(kind, lim)))
                if true < 100:
                    res += [('lt 100', 1, fires(kind, 'lt 100')), ('gt 100', 0, fires(kind, 'gt 100'))]
                wrong = [x for x in res if (x[2] == 3) != (x[1] == 1) or x[2] < 0]
                verdict(not wrong, f'{shape} {hz} Hz, {slope} {kind} of {true} ns: {len(res) - len(wrong)} of {len(res)} as '
                        f'they should{", not: " + str(wrong) if wrong else ""}')
                for lim in (f'gt {max(lo, 100)}', f'lt {max(hi, 100)}'):
                    if lim.startswith('gt') and true < 100:
                        continue
                    cmd(f'trig584 {kind} {lim}')
                    got = shots(12)
                    # the end of a positive pulse and a negative period is a falling edge
                    e = [x for x in (edge(h, (slope == 'neg') != (kind == 'width')) for h in got) if x is not None]
                    if e:
                        print(f'      {lim}: {len(e)} of 12, the trigger {st.mean(e):+.2f} ns after the end, sd '
                              f'{st.pstdev(e):.2f}')
                    else:
                        print(f'      {lim}: {len(got)} of 12 triggered, no end of it in the record')

            print('3. dropout: a time after an edge that no other one follows')
            for shape, hz, slope, period, times in (
                    ('square', 1000000, 'pos', 1000, (150, 300, 480)), ('square', 1000000, 'neg', 1000, (150, 300, 480)),
                    ('pulse', 2000000, 'pos', 500, (150, 400)), ('square', 1000, 'pos', 1000000, (100, 300, 480))):
                cmd(f'calbnc cal {shape} {hz} 1000')
                cmd(f'trig584 1 {slope} 0')
                res = [fires('dropout', f'gt {period * x}') for x in (0.8, 1.2)]
                verdict(res == [3, 0], f'{shape} {hz} Hz, {slope}: at 0.8 and 1.2 periods {res[0]} and {res[1]} of 3')
                for t in times:
                    cmd(f'trig584 dropout gt {t}')
                    # the last edge of that sign before the trigger
                    e = [x for x in (last_edge(h, slope == 'neg') for h in shots(12)) if x is not None]
                    verdict(len(e) == 12 and abs(st.mean(e) - t) < 10, f'    {t} ns: {len(e)} of 12, ' +
                            (f'{st.mean(e):.2f} ns after the edge, sd {st.pstdev(e):.2f}' if e else 'no edge'))

            print('4. below 100 ns')
            cmd('tb584 0.5 1000 exact 0 1234')
            for slope in ('pos', 'neg'):
                cmd('calbnc cal square 1000000 1000')
                cmd(f'trig584 1 {slope} 0')
                off = []
                for t in (2, 3, 5, 8, 9.9, 10, 12, 20, 40, 60, 80, 99):
                    cmd(f'trig584 dropout gt {t}')
                    e = [x for x in (last_edge(h, slope == 'neg') for h in shots(12)) if x is not None]
                    off.append((t, len(e), st.mean(e) - t if e else 999, st.pstdev(e) if e else 0))
                verdict(all(n == 12 and abs(d) < 2 for _, n, d, _ in off), f'dropout, {slope}: the trigger less the time, ns: ' +
                        ', '.join(f'{t}: {d:+.2f} (sd {s:.2f})' + ('' if n == 12 else f' {n} of 12') for t, n, d, s in off))
            cmd('calbnc cal pulse 1000000 1000')
            # beyond a division from the centre its edges are flat, and a small error of the level is some ns: shown only
            for div in (-1.5, -0.5, 0, 0.5, 1.5):
                cmd('trig584 edge')
                cmd(f'trig584 1 pos {div}')
                w = [x for x in (width(h, 32 * div) for h in shots(12)) if x is not None]
                if len(w) < 12:
                    verdict(False, f'pulse at {div} div: {len(w)} of 12 records with it')
                    continue
                true, out = st.mean(w), []
                for test in ('gt', 'lt'):
                    lo, hi = true - 12, true + 12
                    while hi - lo > 0.1:
                        mid = (lo + hi) / 2
                        if (abs(fires('width', f'{test} {mid:.2f}', 3)) > 1) == (test == 'gt'):
                            lo = mid
                        else:
                            hi = mid
                    out.append((lo + hi) / 2 - true)
                verdict(abs(div) > 1 or all(abs(x) < 1.5 for x in out), f'pulse at {div} div, {true:.2f} ns in the records: '
                        f'>= changes at {out[0]:+.2f} ns, <= at {out[1]:+.2f} ns')
            cmd('trig584 1 pos 0')
            res = [(k, lim, want, fires(k, lim)) for k, lim, want in (
                ('width', 'lt 35 gt 15', 3), ('width', 'lt 60 gt 35', 0), ('width', 'lt 15 gt 5', 0), ('width', 'lt 15 gt 35', 0),
                ('width', 'lt 40 gt 60', 3), ('width', 'lt 5 gt 15', 3), ('width', 'lt 500 gt 15', 3), ('width', 'lt 500 gt 40', 0),
                ('width', 'gt 0.6', 3), ('width', 'gt 5', 3), ('width', 'lt 5', 0), ('width', 'lt 0.6', 0),
                ('interval', 'gt 2', 3), ('interval', 'gt 50', 3), ('interval', 'lt 2', 0), ('interval', 'lt 50', 0),
                ('interval', 'lt 1200 gt 50', 3), ('interval', 'lt 50 gt 1200', 0))]
            wrong = [x for x in res if x[2] != x[3]]
            verdict(not wrong, f'the pulse and its 1000 ns: {len(res) - len(wrong)} of {len(res)} as they should'
                    f'{", not: " + str(wrong) if wrong else ""}')
            cmd('tb584 1 1000 exact 0 1234')

            print('5. the limits')
            for shape, hz, slope, kind, true in (
                    ('square', 2000000, 'pos', 'width', 250), ('square', 1000000, 'neg', 'width', 500),
                    ('pulse', 2000000, 'pos', 'interval', 500), ('square', 200000, 'pos', 'interval', 5000),
                    ('square', 20000, 'pos', 'width', 25000)):
                cmd(f'calbnc cal {shape} {hz} 1000')
                cmd(f'trig584 1 {slope} 0')
                out = []
                for test in ('gt', 'lt'):
                    lo, hi = max(100, true * 0.8), true * 1.2
                    while hi - lo > max(0.5, true * 1e-4):
                        mid = (lo + hi) / 2
                        n = abs(fires(kind, f'{test} {mid:.2f}', 2))
                        if (n > 0) == (test == 'gt'):
                            lo = mid
                        else:
                            hi = mid
                    out.append((lo + hi) / 2 - true)
                verdict(all(abs(x) < 8 + true * 1e-3 for x in out),
                        f'{shape} {hz} Hz, {slope} {kind} of {true} ns: >= changes at {out[0]:+.1f} ns, <= at {out[1]:+.1f} ns')
        finally:
            print('end:', cmd('trig584 edge').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('calbnc default'), '|', cmd('tb584 10 1072'))
        h = frame(s, 1000, 1, 300, 0, 50)
        verdict(h['status'] & 1, 'and the edge trigger again')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
