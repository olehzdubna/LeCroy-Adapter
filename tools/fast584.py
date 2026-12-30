#!/usr/bin/env python3
"""fast584.py HOST [CH] [--x10]: the LC584's time bases below 1 ns/div (docs/20 §3, docs/12 §11.26), with the frames the screen
asks for: 200 ps/div with one input at 8 GS/s, 500 ps/div with two at 4 GS/s, 100 ps/div in RIS. The CAL output, a square
wave of 1 V, on input CH (default 1); hardware trigger on its rising edge.
  1. each frame has its points, the trigger in its middle, and the edge crosses the level there; how much that moves
  2. the mean edge of each against long records of the same rate
  3. both slopes: the time from the trigger's mark to where the record crosses the level; half their sum is the input's
     fixed time (docs/12 §11.36), half their difference what is left of the hysteresis
--x10: input CH has the signal through a 1:10 probe.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default. 15 s."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

N = 60


def at(h, ch, t):
    """the trace at t ns after the trigger, linear between points; None outside the frame"""
    x = h['trig_pos'] + t / (h['sample_ns'] * h['decim'])
    i = int(x // 1)
    d = h['data'][ch]
    return d[i] + (d[i + 1] - d[i]) * (x - i) if 0 <= i < len(d) - 1 else None


def cross(h, ch, sign):
    """ns from the trigger to where the trace crosses 0 nearest to it, upwards (sign 1) or downwards"""
    d, p = h['data'][ch], h['trig_pos']
    x = [i + d[i] / (d[i] - d[i + 1]) for i in range(len(d) - 1) if d[i] * sign < 0 <= d[i + 1] * sign]
    return min((v - p for v in x), key=abs) * h['sample_ns'] * h['decim'] if x else None


def main():
    args = [x for x in sys.argv[1:] if x != '--x10']
    ch = int(args[1]) if len(args) > 1 else 1
    vdiv = '20m' if '--x10' in sys.argv else '200m'
    two = '14' if ch in (1, 4) else '23'
    bad = 0
    with Adapter(args[0]) as a, socket.create_connection((args[0], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def frames(ns, pts, inputs, n=N):
            cmd(f'tb584 {ns} {pts} exact 0 {inputs}')
            out, t = [], time.monotonic()
            while len(out) < n and time.monotonic() - t < 6:
                h = frame(s, pts, 1 << (ch - 1), 500, 0, 50)
                if h['status'] & 1 and not h['status'] & 4:
                    out.append(h)
            return out

        cmd(f'vert {ch} {vdiv} dc -2.5 full')
        cmd('calbnc cal square 100000 1000')
        cmd(f'trig584 {ch} pos 0')
        try:
            for name, div, ns, inputs, pts in (('8 GS/s, 200 ps/div', 0.2, 0.125, str(ch), 49),
                                               ('4 GS/s, 500 ps/div', 0.5, 0.25, two, 53),
                                               ('2 GS/s, 1 ns/div', 1.0, 0.5, '1234', 53),
                                               ('RIS, 100 ps/div', 0.1, 0.02, '1234 ris', 83)):
                t0 = time.monotonic()
                short = frames(ns, pts, inputs)
                ms = (time.monotonic() - t0) * 1000 / max(1, len(short))
                long = frames(ns, 542, inputs, 20 if 'ris' in inputs else N)
                if len(short) < N or not long:
                    print(f'{name}: {len(short)} frames  <-- BAD')
                    bad += 1
                    continue
                grid = [div * x / 5 for x in range(-25, 26)]
                whole = all(h['points'] == pts and at(h, ch, t) is not None for h in short for t in (grid[0], grid[-1]))
                m = [st.mean(at(h, ch, t) for h in short if at(h, ch, t) is not None) for t in grid] if whole else None
                ref = [st.mean(at(h, ch, t) for h in long) for t in grid]
                slope = (at(long[0], ch, 0.25) - at(long[0], ch, -0.25)) / 0.5
                v0 = [at(h, ch, 0) for h in short]
                off = max(abs(x - y) for x, y in zip(m, ref)) if whole else 99
                ok = whole and off < 6
                bad += not ok
                print(f'{name}: {len(short)} frames of {pts}, {ms:.0f} ms each, trigger at {short[-1]["trig_pos"]:.2f}, there '
                      f'{st.mean(v0):+.1f} counts (sd {st.pstdev(v0):.1f} = {st.pstdev(v0) / max(slope, 1) * 1000:.0f} ps), at most '
                      f'{off:.1f} counts from the long records{"" if ok else "  <-- BAD"}', flush=True)
                if whole:
                    print('   ', ' '.join(f'{v:.0f}' for v in m[::5]))
                up = [t for t in (cross(h, ch, 1) for h in short) if t is not None]
                cmd(f'trig584 {ch} neg 0')
                down = [t for t in (cross(h, ch, -1) for h in frames(ns, pts, inputs)) if t is not None]
                cmd(f'trig584 {ch} pos 0')
                if len(up) > N / 2 and len(down) > N / 2:
                    u, d = st.mean(up), st.mean(down)
                    print(f'    the level after the mark: rising {u:+.3f} ns (sd {st.pstdev(up):.3f}), falling {d:+.3f} '
                          f'({st.pstdev(down):.3f}): fixed {(u + d) / 2:+.3f}, hysteresis {(u - d) / 2:+.3f}', flush=True)
                else:
                    print(f'    level crossings in {len(up)} and {len(down)} frames  <-- BAD')
                    bad += 1
        finally:
            print('end:', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
