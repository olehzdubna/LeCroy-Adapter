#!/usr/bin/env python3
"""cross584.py HOST [TRACEFILE]: level crossings by the MNX427s of the LC584 (cross584, docs/12 §11.35). The CAL output on BNC 1, the
trigger; the other inputs with any signals, or none: noise fills the lists soonest.
  1. every crossing against a look at each sample of the record, for several records, parts of them, hystereses and every
     Channel Use, the CAL signal from one period in the record to one in some samples; and its period
     Then many short records: the noise of open inputs fills their lists anywhere in a count, also with its last sample
  2. what it costs: the transfer and the search in ms, by the length of the record, for slow and fast signals
  3. frames that carry them (WAVE_REQ_CROSS): against the points of the frame, the period, and the time a frame takes
  4. the times of the edges in such frames: against a look at every sample, in frames that have them all (of the CAL signal,
     with the full bandwidth and with 25 MHz), and what they cost
If a search fails, its bus accesses go to TRACEFILE, and the scope is set up from the start (ad init, ad reset 0, lc584
init). Needs lc584 init and the screen stopped. Changes the time base; ends with calbnc default."""
import os, re, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter, CommandError  # noqa: E402
from wavecat import frame, PORT, REQ_AUTO, ST_CROSS, ST_EDGES  # noqa: E402
import record584 as rec  # noqa: E402

# sample ns, samples, inputs, CAL Hz, arguments
RUNS = [(10, 10000, '1234', 100000, '20'), (10, 10000, '1234', 1000000, '20 10 90'), (10, 10000, '1234', 50000, '0'),
        (0.5, 10000, '1234', 2000000, '20'), (100, 10000, '1234', 1000, '20 33 77'), (1000, 50000, '1234', 1000, '20'),
        (500, 100000, '1234', 500, '20'), (100, 100000, '1234', 10000, '10 5 95'), (100, 100000, '1234', 200000, '50'),
        (0.25, 10000, '12', 2000000, '20'), (10, 100000, '12', 100000, '20 25 75'), (10, 20000, '13', 200000, '0'),
        (0.125, 100000, '1', 2000000, '20'), (10, 100000, '1', 20000, '20 1 99'), (10, 40000, '1', 100000, '5')]
ENDS = 200      # short records
COST = [(100, 10000), (100, 100000), (100, 500000)]
# frames: ns, points, samples a point (whole turns of the digitizers), inputs, CAL frequency
FRAMES = [(10, 1024, 10, '1234', 100000), (10, 1024, 10, '1234', 2000000), (10, 1024, 100, '1234', 50000),
          (0.25, 1024, 8, '12', 2000000), (0.125, 4096, 24, '1', 2000000), (100, 1024, 488, '1234', 1000)]
# edges: ns, samples a point, inputs, CAL frequency, bandwidth
EDGES = [(0.5, 10, '1234', 1000000, 'full'), (0.5, 40, '1234', 1000000, '25m'), (0.25, 8, '12', 2000000, '25m'),
         (0.125, 24, '1', 2000000, '25m'), (2, 25, '1234', 1000000, '25m')]
HYST = 0.2      # of the amplitude: WP_HYST in sw/math/wmeas.h
bad = 0


class Stopped(Exception):
    pass


def frames(s, cmd, ns, pts, dec, use, hz):
    """frames without and with the crossings of all inputs; every point has to lie on the side the crossings say"""
    cmd(f'calbnc cal square {hz} 1000')
    cmd(f'tb584 {ns} {pts * dec} exact 0 {use}')
    gate, res, t = (pts // 10, pts - pts // 10), [], ([], [])
    for i in range(12):
        t0 = time.monotonic()
        h = frame(s, pts, 0xf, 100, REQ_AUTO, 50, hist=gate, cross=0xf if i & 1 else 0)
        t[i & 1].append(time.monotonic() - t0)
        if i & 1:
            res.append(h)
    wrong, seen, per, ok = 0, 0, [], True
    for h in res:
        # an input with one code all the way, such as one overdriven between its edges, has no level to cross
        ok = ok and h['status'] & 3 and h['status'] & ST_CROSS and list(h['cross']) == [
            c for c in map(int, use) if sum(map(bool, h['hist'][c])) > 1]
        for c, (level, hyst, at) in h.get('cross', {}).items():
            ok = ok and all(a[0] < b[0] and a[1] != b[1] for a, b in zip(at, at[1:]))
            # between two crossings, a sample from each
            for (a, up), (b, _) in zip(at, at[1:]):
                for i in range(int((a + 1) // dec) + 1, int(-((1 - b) // dec))):
                    y = h['data'][c][i]
                    wrong += y < level - hyst / 2 if up else y >= level + hyst / 2
                    seen += 1
            if c == 1 and len(at) > 2:
                k = (len(at) - 1) // 2
                per.append(((at[2 * k][0] - at[0][0]) / k * ns, max(ns, 1) / k))
    off = max((abs(p - 1e9 / hz * rec.ratio) / one for p, one in per), default=99)
    ok = ok and wrong == 0 and off <= 1.5
    print(f'  {ns:6} ns x {pts:4} x {dec:3} on {use:4}, {hz:7} Hz: {len(res[-1].get("cross", {}).get(1, (0, 0, []))[2])} on ch1, '
          f'period off by {off:.2f} samples (1 ns at least) over the record at most; {wrong} of {seen} points on the wrong side; '
          f'{st.median(t[0]) * 1000:.1f} ms a frame, with them {st.median(t[1]) * 1000:.1f}{"" if ok else "  <-- BAD"}', flush=True)
    return not ok


def look(y, level, ampl):
    """the edges of samples y: [times of rise 10-90 %, fall, rise 20-80 %, fall], from the middle out, sample by sample"""
    at, side = [], 0
    for i, v in enumerate(y):
        if i and (v >= level) != (y[i - 1] >= level):
            last = i - 1
        s = 1 if v >= level + HYST / 2 * ampl else -1 if v < level - HYST / 2 * ampl else 0
        if s and s != side:
            if side:
                at.append((last, s))
            side = s

    def first(i, end, step, lv):
        while i != end:
            a, b = y[i] - lv, y[i + step] - lv
            if a == 0 or (a < 0) != (b < 0):
                return i + step * a / (a - b) if a else i
            i += step
        return None

    res = [[], [], [], []]
    for k, (m, up) in enumerate(at):        # no further than the edges beside it
        lo = at[k - 1][0] if k else 0
        hi = at[k + 1][0] + 1 if k + 1 < len(at) else len(y) - 1
        for j, part in enumerate((0.4, 0.3)):
            a = first(m + 1, lo, -1, level - up * part * ampl)
            b = first(m, hi, 1, level + up * part * ampl)
            if a is not None and b is not None:
                res[2 * j + (up < 0)].append(b - a)
    return res


def edges(s, cmd, ns, dec, use, hz, bwl):
    """the times of ch1's edges in frames of many samples a point, and by look() in frames of one"""
    cmd(f'vert 1 200m dc -2.5 {bwl}')
    cmd(f'calbnc cal square {hz} 1000')
    pts, got, want, t, ok = 4000, [[], [], [], []], [[], [], [], []], ([], []), True
    cmd(f'tb584 {ns} {pts * dec} exact 0 {use}')
    for i in range(16):
        t0 = time.monotonic()
        h = frame(s, pts, 0xf, 100, REQ_AUTO, 50, hist=(0, pts), cross=0xf, edges=0xf if i & 1 else 0)
        t[i & 1].append(time.monotonic() - t0)
        if i & 1:
            ok = ok and h['status'] & ST_EDGES and 1 in h.get('edges', {}) and not any(e[2] for e in h['edges'][1])
            for k, e in enumerate(h.get('edges', {}).get(1, [])):
                got[k] += [e[0]] if e[1] else []
            level, hyst, at = h['cross'][1]
    cmd(f'tb584 {ns} {2 * pts} exact 0 {use}')       # two periods at least: the falling edges as well
    for i in range(12):
        h = frame(s, 2 * pts, 1, 100, REQ_AUTO, 50)
        for k, e in enumerate(look(h['data'][1], level, hyst / HYST)):
            want[k] += e
    text = []
    for g, w in zip(got, want):
        if not g or len(w) < 4:
            text.append(f'{len(g)} frames, {len(w)} edges')
            ok = False
            continue
        a, b = st.mean(g), st.mean(w)
        ok = ok and abs(a - b) < 0.2 + 0.03 * b + 3 * st.stdev(w) / len(w) ** 0.5
        text.append(f'{a * ns:.2f} ({b * ns:.2f})')
    print(f'  {ns:6} ns x {pts} x {dec:2} on {use:4}, {hz} Hz, {bwl:4}: rise, fall, 20-80 %, 80-20 % {", ".join(text)} ns; '
          f'{st.median(t[0]) * 1000:.1f} ms a frame, with them {st.median(t[1]) * 1000:.1f}{"" if ok else "  <-- BAD"}', flush=True)
    return not ok


def main():
    with Adapter(sys.argv[1]) as a:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def again(args):
            try:
                return cmd(f'cross584 {args}').splitlines(), True
            except CommandError as e:
                if 'cross584: WRONG' not in e.out:
                    raise Stopped(f'{args}: {e.out.strip()}')
                return e.out.strip().splitlines(), False

        def cross(ns, n, use, hz, args, trace=True):
            cmd(f'calbnc cal square {hz} 1000')
            cmd(f'tb584 {ns} {n} exact 0 {use}')
            if trace:               # it takes some time an access
                cmd('trace on')
            try:
                return again(args)
            except Stopped as e:
                raise Stopped(f'** {ns} ns x {n} on {use}, {hz} Hz, {e}')
            finally:
                cmd('trace off')

        def state():
            """what the search did last and where the chips are; then a set-up from the start"""
            t = cmd('trace show fff')
            if len(sys.argv) > 2:
                with open(sys.argv[2], 'w') as f:
                    f.write(t + '\n')
            print('  the last bus accesses:\n    ' + '\n    '.join(t.splitlines()[-40:]))
            for ad, k in [('23490000', '10')] + [(f'2348{8 >> ch:x}000', '20') for ch in range(4)]:
                print('   ', a.cmd(f'rb {ad} {k}')[1].strip().replace('\n', '\n    '))
            for line in ('ad init', 'ad reset 0', 'lc584 init'):
                rc, out = a.cmd(line)
                print(f'  {line}: rc {rc}', out.strip().splitlines()[-1:])

        global bad
        cmd('vert 1 200m dc -2.5 full')
        cmd('trig584 1 pos 0')
        try:
            print('1. the crossings against the samples')
            for ns, n, use, hz, args in RUNS:
                out, ok = cross(ns, n, use, hz, args)
                text = '\n'.join(out)
                ok = ok and 'cross584: exact' in text
                per = 1e6 / hz          # the MTB411 divides it, no DDS step
                m = re.search(r'^ch1: .*every other ([\d.]+) us', text, re.M)
                off = f'{float(m[1]) - per:+.5f} us off {per:.4f}' if m else 'fewer than 3 crossings'
                n1 = re.search(r'^ch1: .*?: (\d+) crossings', text, re.M)
                # with the hysteresis the edges are all there is; without, or a sample or less an edge, noise can add some
                fits = m is None or args.split()[0] in ('0', '5') or abs(float(m[1]) - per) < 2 * ns * 1e-3
                bad += not (ok and fits)
                print(f'  {ns:6} ns x {n:6} on {use:4}, {hz:7} Hz, {args}: {n1[1] if n1 else "?"} on ch1, period {off}'
                      f'{"" if ok and fits else "  <-- BAD"}')
                for line in out[:1] + ([] if ok else out[1:]):
                    print('      ' + line, flush=True)
            ends = 0
            for i in range(ENDS):
                out, ok = cross(10, 3000, '1234', 1000000, '20', False) if i == 0 else again('20')
                if i == 0:
                    cmd('trace on')
                bad += not ok
                ends += int(re.search(r'at an end (\d+)', out[0])[1])
            cmd('trace off')
            print(f'  {ENDS} records of 3000 samples: {ends} lists full with the last sample of a count'
                  f'{"" if ends else "  (too few records to tell)"}', flush=True)
            print('2. the cost: transfer, search')
            for ns, n in COST:
                for hz, args in ((500, '30'), (100000, '30')):
                    out, ok = cross(ns, n, '1234', hz, args, False)
                    bad += not ok
                    print(f'  {n:6} samples, {hz:6} Hz: {out[0].split(": ", 1)[1] if ok else out}', flush=True)
            print('3. frames')
            with socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
                print('  ' + rec.cal_clock(cmd, s))
                for ns, pts, dec, use, hz in FRAMES:
                    bad += frames(s, cmd, ns, pts, dec, use, hz)
                print('4. the edges, and by a look at every sample')
                for e in EDGES:
                    bad += edges(s, cmd, *e)
        except Stopped as e:
            bad += 1
            print(e)
            state()
        finally:
            cmd('trace off')
            cmd('vert 1 200m dc -2.5 full')
            print('end:', cmd('calbnc default'), '|', cmd('tb584 10 1072 exact 0 1234').splitlines()[-1])
            print('records still come in:', a.cmd('lc584 acq 10000')[1].splitlines()[0])
    bad += rec.bad
    print('0 bad' if bad == 0 else f'{bad} BAD')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
