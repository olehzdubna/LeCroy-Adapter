#!/usr/bin/env python3
"""var584.py HOST: VAR (any V/div, lc584_vert_var, docs/12 §11.20) on BNC 1 with the CAL square wave. For V/div
values between the 1-2-5 steps it compares the square wave's step in counts with the one at a neighbouring 1-2-5
setting (tuned to 0.05 %), so the CAL amplitude drops out: error = (step / step_ref) x (V/div / V/div_ref) - 1.
The low level against the offset asked for (-2.5 div) gives the zero error. The CAL amplitude is about 5 divisions
of the reference, at most 1 V. Only the x1 gain step: the CAL BNC's 50 mV at least is off the screen below 10 mV/div.
--high: the /100 path (1 V/div and up) against 1 V/div with 1 V, the 1-2-5 values 2 V and 5 V among them as the
control: the step is 1 V / (V/div) x 32 counts, 3 to 16 counts there, so the ADC's code widths show.
100 kHz at 20 ns a point (the hardware at 100 MS/s). Needs the CAL BNC cabled to BNC 1, lc584 init with the VAR
data (vcal584.py), and the wave port free (stop the screen first). Ends with calbnc default, BNC 1 at 200 mV/div
and tb584 10 1072."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

OFF = -2.5
# (VAR V/div, the 1-2-5 reference): off the knots, in each gap of the x1 step's three attenuator paths
CASES = [(0.014, 0.01), (0.031, 0.02), (0.042, 0.05), (0.07, 0.05), (0.088, 0.1),
         (0.14, 0.1), (0.31, 0.2), (0.42, 0.5), (0.7, 0.5), (0.88, 1.0),
         (1.4, 1.0), (3.1, 2.0), (0.5, 0.5), (1.0, 1.0)]
HIGH = [(1.2, 1.0), (1.4, 1.0), (1.6, 1.0), (2.0, 1.0), (2.5, 1.0), (3.1, 1.0), (4.0, 1.0), (5.0, 1.0),
        (7.0, 1.0), (10.0, 1.0)]


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


def plateaus(d, w=15, guard=15):
    """the samples of the low and of the high half-periods, guard samples off each edge: the edges where a running
    mean of w samples crosses the middle (so noise does not make edges, and no noise tail is cut off by a level)"""
    sm = [sum(d[i:i + w]) / w for i in range(len(d) - w + 1)]
    m = (min(sm) + max(sm)) / 2
    for _ in range(5):
        lo_ = [v for v in sm if v < m]
        hi_ = [v for v in sm if v >= m]
        if not lo_ or not hi_:
            return [], []
        m = (st.mean(lo_) + st.mean(hi_)) / 2
    cut = [0] + [i + w // 2 for i in range(1, len(sm)) if (sm[i - 1] < m) != (sm[i] < m)] + [len(d)]
    lo, hi = [], []
    for a, b in zip(cut, cut[1:]):
        seg = d[a + guard:b - guard] if a > 0 and b < len(d) else []
        if seg:
            (hi if st.mean(seg) >= m else lo).extend(seg)
    return lo, hi


def levels(s, n=6 if '--high' not in sys.argv else 24):
    """the low and high plateau of BNC 1 in counts, means over n frames"""
    lo, hi = [], []
    for _ in range(n):
        h = frame(s, 1072, 0x1, 300, 1, 50)
        if not h['status'] & 3:
            continue
        a, b = plateaus(h['data'][1])
        lo += a
        hi += b
    return (st.mean(lo), st.mean(hi)) if lo and hi else (None, None)


def setting(a, s, vdiv, mv):
    name = f'{vdiv * 1000:g}m' if vdiv < 1 else f'{vdiv:g}'
    out = cmd(a, f'vert 1 {name} dc {OFF} full')
    cmd(a, f'trig584 1 pos {OFF + mv / 1000 / vdiv / 2:.3f}')
    time.sleep(0.3)
    lo, hi = levels(s)
    return out, lo, hi


with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=10)
    cmd(a, 'tb584 20 1072')
    print('V/div (ref): gain code | step counts, ref step | error % | low level div (zero error)')
    for vdiv, ref in (HIGH if '--high' in sys.argv else CASES):
        mv = min(1000, max(50, round(ref * 5 * 1000 / 10) * 10))
        cmd(a, f'calbnc cal square 100000 {mv}')
        o_ref, lo_r, hi_r = setting(a, s, ref, mv)
        o_var, lo_v, hi_v = setting(a, s, vdiv, mv)
        if lo_r is None or lo_v is None:
            print(f'  {vdiv:g} ({ref:g}): no frame', flush=True)
            continue
        step_r, step_v = hi_r - lo_r, hi_v - lo_v
        err = step_v / step_r * vdiv / ref - 1
        gain = o_var.split('gain ')[1].split()[0] if 'gain ' in o_var else '?'
        print(f'  {vdiv:g} V/div ({ref:g}, CAL {mv} mV): gain {gain} | {step_v:.2f}, {step_r:.2f} | '
              f'{100 * err:+.2f} % | {lo_v / 32:+.3f} div ({lo_v / 32 - OFF:+.3f}; ref {lo_r / 32 - OFF:+.3f})',
              flush=True)
    s.close()
    print('end:', cmd(a, 'calbnc default'), '|', cmd(a, 'vert 1 200m dc -2.5 full'), '|', cmd(a, 'tb584 10 1072'))
