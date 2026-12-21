#!/usr/bin/env python3
"""calbnc584.py HOST: the CAL BNC set-up (firmware calbnc, docs/22 §4) through BNC 1: each mode's levels, the square
wave's amplitude on four ranges, its frequency from the edges, and the 25 ns pulse. Needs the CAL BNC cabled to
BNC 1, lc584 init with the V/div table, and the wave port free (one client: stop the screen first). Ends with
calbnc default and BNC 1 at 200 mV/div."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

OFF_DIV = -2.5      # 0 V at -2.5 div, so 0..1 V is -80..+80 counts at 200 mV/div


def volts(c, vdiv):
    return (c / 32 + -OFF_DIV) * vdiv


def frames(s, n=3, tmo=300):
    """n frames of BNC 1, AUTO (a trigger if there is one)"""
    out = []
    for _ in range(n):
        h = frame(s, 1072, 0x1, tmo, 1, 50)
        if h['status'] & 3:
            out.append(h)
    return out


def split(d):
    """the low and high levels of a two-level trace: the means below and above the middle"""
    lo_, hi_ = min(d), max(d)
    mid = (lo_ + hi_) / 2
    lo = [v for v in d if v <= mid]
    hi = [v for v in d if v > mid]
    return (st.mean(lo) if lo else None), (st.mean(hi) if hi else None)


def edges(h):
    """the times (ns) the trace crosses its middle, with 25 % / 75 % hysteresis"""
    d = h['data'][1]
    lo_, hi_ = min(d), max(d)
    if hi_ - lo_ < 12:
        return []
    mid, t = (lo_ + hi_) / 2, h['sample_ns'] * h['decim']
    l25, l75 = lo_ + (hi_ - lo_) / 4, lo_ + 3 * (hi_ - lo_) / 4
    state, out = d[0] > mid, []
    for i in range(1, len(d)):
        if (not state and d[i] > l75) or (state and d[i] < l25):
            j = i
            while j > 0 and (d[j - 1] > mid) != state:   # back to the middle crossing
                j -= 1
            a, b = d[j - 1], d[j]
            out.append(((j - 1 + (mid - a) / (b - a if b != a else 1)) * t))
            state = not state
    return out


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=10)
    cmd(a, 'trig584 1 pos 0')
    print('1. modes at 200 mV/div, 1 ms on screen (V: min, max, mean; low and high level of two-level traces)')
    cmd(a, 'vert 1 200m dc -2.5 full')
    cmd(a, 'tb584 1000 1072')
    for args in ('cal square 1000 1000', 'off', 'passfail', 'trigout', 'trigrdy', 'dc 1000 1000', 'dc 1000 500',
                 'dc 1000 50', 'cal pulse 1000 1000', 'default'):
        print(f'  calbnc {args}: {cmd(a, "calbnc " + args)}')
        time.sleep(0.5)
        fs = frames(s)
        d = [v for h in fs for v in h['data'][1]]
        lo, hi = split(d)
        print(f'    {volts(min(d), .2):+.3f} {volts(max(d), .2):+.3f} mean {volts(st.mean(d), .2):+.3f}'
              + (f'; levels {volts(lo, .2):+.3f} / {volts(hi, .2):+.3f}' if max(d) - min(d) > 20 else '')
              + f'; {len(fs)} frames, status {[h["status"] for h in fs]}', flush=True)

    print('2. square wave amplitude, 1 kHz (high - low, V)')
    for mv, rng, vdiv in ((1000, '200m', .2), (500, '100m', .1), (200, '50m', .05), (50, '10m', .01)):
        cmd(a, f'vert 1 {rng} dc {OFF_DIV} full')
        cmd(a, f'calbnc cal square 1000 {mv}')
        time.sleep(0.5)
        d = [v for h in frames(s) for v in h['data'][1]]
        lo, hi = split(d)
        amp = (hi - lo) / 32 * vdiv
        print(f'  {mv} mV at {rng}/div: low {volts(lo, vdiv) * 1000:+.1f} mV, high {volts(hi, vdiv) * 1000:+.1f} mV, '
              f'amplitude {amp * 1000:.1f} mV ({100 * (amp * 1000 / mv - 1):+.1f} %)', flush=True)

    print('3. square wave frequency, 1 V at 200 mV/div (from the times between edges)')
    cmd(a, 'vert 1 200m dc -2.5 full')
    for hz, ns in ((500, 1000), (1000, 1000), (2000, 500), (5000, 200), (10000, 100), (20000, 50), (50000, 20),
                   (100000, 10), (200000, 5), (500000, 2), (1000000, 1), (2000000, 0.5)):
        cmd(a, f'calbnc cal square {hz} 1000')
        cmd(a, f'tb584 {ns} 1072')
        time.sleep(0.3)
        halves = []
        for h in frames(s, 4):
            e = edges(h)
            halves += [e[i + 1] - e[i] for i in range(len(e) - 1)]
        if halves:
            f = 1e9 / (2 * st.mean(halves))
            print(f'  {hz} Hz: {len(halves)} half periods, {st.mean(halves):.1f} ns (spread {max(halves) - min(halves):.1f}), '
                  f'{f:.4g} Hz ({100 * (f / hz - 1):+.2f} %)', flush=True)
        else:
            print(f'  {hz} Hz: fewer than two edges in {1072 * ns / 1000:g} us', flush=True)

    print('4. the 25 ns pulse, 1 V, at 2 MHz and 1 MHz (0.5 and 1 ns per point)')
    for hz, ns in ((2000000, 0.5), (1000000, 1)):
        cmd(a, f'calbnc cal pulse {hz} 1000')
        cmd(a, f'tb584 {ns} 1072')
        time.sleep(0.3)
        for h in frames(s, 3):
            d = h['data'][1]
            e = edges(h)
            lo, hi = split(d)
            w = [e[i + 1] - e[i] for i in range(len(e) - 1)]
            print(f'  {hz} Hz: levels {volts(lo, .2):+.3f} / {volts(hi, .2):+.3f} V, peak {volts(max(d), .2):+.3f} V, '
                  f'edges at {[round(x) for x in e]} ns, between them {[round(x) for x in w]} ns', flush=True)

    print('5. refused')
    for args in ('cal square 3000 1000', 'cal square 1000 1001', 'cal square 1000 40', 'noise'):
        rc, out = a.cmd('calbnc ' + args)
        print(f'  calbnc {args}: rc {rc}: {out.strip()}')
    s.close()
    print('end:', cmd(a, 'calbnc default'), '|', cmd(a, 'vert 1 200m dc -2.5 full'), '|', cmd(a, 'tb584 10 1072'))
