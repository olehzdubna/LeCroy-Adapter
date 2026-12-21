#!/usr/bin/env python3
"""slowtb584.py HOST: the LC584's slow time bases (tb584 with the MCG426 dividers 80 and 160 and the MTB411 divider,
docs/12 §11.19) through BNC 1. For each time/div from 10 us to 100 ms, as the screen asks for it (100 points a
division, 1072 points): the rate tb584 picks, the frame's sample period, decimation and record, the time a frame
takes, and the CAL square wave's frequency from the edges (about five periods on the screen; up to 10 ms/div, where
there are still five points in a half period). A frequency off by a factor means the hardware ran at another rate
than the header says. Needs the CAL BNC cabled to BNC 1, lc584 init with the V/div table, and the wave port free
(one client: stop the screen first). Ends with calbnc default, BNC 1 at 200 mV/div and tb584 10 1072."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402


HZ = (500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000, 1000000, 2000000)
TDIV = (10e-6, 20e-6, 50e-6, 100e-6, 200e-6, 500e-6, 1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3)


def edges(h):
    """the times (ns) BNC 1 crosses its middle, with 25 % / 75 % hysteresis (as in calbnc584.py)"""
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


def eng(v, unit):
    for f, p in ((1e9, 'G'), (1e6, 'M'), (1e3, 'k'), (1, ''), (1e-3, 'm'), (1e-6, 'u'), (1e-9, 'n')):
        if abs(v) >= f:
            return f'{v / f:g} {p}{unit}'
    return f'{v:g} {unit}'


with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=20)
    cmd(a, 'trig584 1 pos 0')
    cmd(a, 'vert 1 200m dc -2.5 full')
    for tdiv in TDIV:
        ns = tdiv * 1e9 / 100
        hz = max([f for f in HZ if f <= 5 / (10 * tdiv)] or [HZ[0]])
        cmd(a, f'calbnc cal square {hz} 1000')
        tb = cmd(a, f'tb584 {ns:g} 1072')
        rec_s = 1072 * ns * 1e-9
        tmo = int(min(max(4 * rec_s * 1000, 200), 30000))
        frame(s, 1072, 0x1, tmo, 1, 50)                 # one to settle
        halves, times, hs = [], [], []
        for _ in range(3 if tdiv < 20e-3 else 1):
            t0 = time.monotonic()
            h = frame(s, 1072, 0x1, tmo, 1, 50)
            times.append(time.monotonic() - t0)
            if not h['status'] & 3:
                continue
            hs.append(h)
            if tdiv <= 10e-3:
                e = edges(h)
                halves += [e[i + 1] - e[i] for i in range(len(e) - 1)]
        print(f'{eng(tdiv, "s")}/div: {tb}', flush=True)
        if not hs:
            print(f'  no frame (status {h["status"]}) in {max(times):.2f} s', flush=True)
            continue
        h = hs[-1]
        line = (f'  frame: {eng(1e9 / h["sample_ns"], "S/s")}, decim {h["decim"]}, record {h["rec_points"]}, '
                f'{h["points"]} points = {h["points"] * h["sample_ns"] * h["decim"] / 1e3 / (tdiv * 1e6):.2f} div; '
                f'status {h["status"]}, {st.mean(times):.3f} s a frame')
        if halves:
            f = 1e9 / (2 * st.mean(halves))
            line += f'; CAL {eng(hz, "Hz")}: {len(halves)} half periods, {f:.5g} Hz ({100 * (f / hz - 1):+.3f} %)'
        elif tdiv <= 10e-3:
            line += f'; CAL {eng(hz, "Hz")}: fewer than two edges'
        print(line, flush=True)
    s.close()
    print('end:', cmd(a, 'calbnc default'), '|', cmd(a, 'vert 1 200m dc -2.5 full'), '|', cmd(a, 'tb584 10 1072'))
