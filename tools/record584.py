#!/usr/bin/env python3
"""record584.py HOST: long records and delays of the LC584 (tb584 ... exact, docs/20 §7) through BNC 1. The CAL output,
a 10 kHz square wave of 1 V, on BNC 1; hardware trigger on BNC 1. Every edge of a record is compared with an even grid
of half periods: a block of memory that is missing, doubled or out of place, on one MAM chip or where the ring goes
from one to the other, moves the edges behind it.
  1. triggered records of 100 k to 2 M, trigger at 10, 50 and 90 %: the grid also has to pass through trig_pos
  2. records without a trigger, stopped after times that put the stop all round the ring
  3. records that start after the trigger
  4. the frame the screen asks for (four channels, 1024 points) and its time
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

NS = 10                         # 100 MS/s
HALF_NS = 50000                 # half a period of 10 kHz
ratio = 1.0                     # the CAL output's periods by the sampling clock, against those set (cal_clock)
bad = 0


def cmd(a, line):
    return a.cmd(line, check=True)[1].strip()


def edges(d):
    out, state = [], d[0] > 0
    for i in range(1, len(d)):
        if state != (d[i] > 0) and abs(d[i]) > 10:
            j = i
            while j > 0 and (d[j - 1] > 0) != state:
                j -= 1
            p, q = d[j - 1], d[j]
            out.append((j - 1 + p / (p - q) if p != q else j, not state))
            state = not state
    return out


def cal_clock(cmd, s):
    """measures ratio, good to 0.1 ppm: where the edges of 10 kHz are 10 ms and then 1 s after the trigger. It was about 1 ppm off until
    2026-12-28 and is some 35 since the bus clock comes from the breakout, so the CAL output seems to be made from that (docs/12 §11.38). A line to print"""
    global ratio, bad
    cmd('calbnc cal square 10000 1000')
    cmd('trig584 1 pos 0')
    ratio, half = 1.0, HALF_NS / NS
    for post in (10**6, 10**8):
        cmd(f'tb584 {NS} 20000 exact {post}')
        h = frame(s, 20000, 1, 5000, 0, 50)
        far = [(x - h['trig_pos'], r) for x, r in edges(h['data'].get(1) or (0,))]
        k = [round(x / half / ratio) for x, _ in far]
        if not h['status'] & 1 or len(far) < 3 or any((i % 2 == 0) != r for i, (_, r) in zip(k, far)):
            bad += 1
            return f'the CAL clock: {len(far)} edges {post} samples after the trigger, not where they belong  <-- BAD'
        ratio = st.mean(x / i for (x, _), i in zip(far, k)) / half
    ok = abs(ratio - 1) < 1e-4
    bad += not ok
    return f'the CAL output\'s clock against the sampling clock: {(1 / ratio - 1) * 1e6:+.1f} ppm{"" if ok else "  <-- BAD"}'


def check(h, n, what, ns=NS, ch=1):
    """worst distance of an edge from the grid, in samples; with a trigger the grid starts at trig_pos"""
    global bad
    HALF = HALF_NS * ratio / ns         # in samples
    dec, want = h['decim'], round(n / HALF)
    if not h['status'] & 3 or h['status'] & 0xc:
        bad += 1
        return f'{what}: status {h["status"]:#x}  <-- BAD'
    e = [(x * dec, r) for x, r in edges(h['data'][ch])]
    trig = h['status'] & 1
    if not e:
        bad += 1
        return f'{what}: no edges  <-- BAD'
    # triggered on a rising edge: that is an even place of the grid
    t0 = h['trig_pos'] * dec if trig else e[0][0]
    up0 = True if trig else e[0][1]
    worst, wrong, last = 0, 0, None
    for x, r in e:
        k = round((x - t0) / HALF)
        worst = max(worst, abs(x - t0 - k * HALF))
        wrong += (k % 2 == 0) != (r == up0) or (last is not None and k != last + 1)
        last = k
    far = abs(h['trig_pos']) * dec if trig else 0
    ok = worst <= 2 * dec + 8 + 0.5e-6 * far and wrong == 0 and abs(len(e) - want) <= 1
    bad += not ok
    return (f'{what}: {len(e)} edges, worst {worst:.1f} samples off (a point is {dec}), {wrong} out of order'
            f'{"" if ok else "  <-- BAD"}')


def main():
    with Adapter(sys.argv[1]) as a:
        s = socket.create_connection((sys.argv[1], PORT), timeout=30)
        print(cmd(a, 'vert 1 200m dc -2.5 full'))
        print(cmd(a, 'calbnc cal square 10000 1000'))
        print(cmd(a, 'trig584 1 pos 0'))
        print(cal_clock(lambda line: cmd(a, line), s))

        def get(n, pct, tmo=1000, auto=0):
            return frame(s, n // -(-n // 65535), 0x1, tmo, auto, pct)

        print('1. triggered')
        for n in (100000, 500000, 1000000, 1048000, 1100000, 1500000, 2000000, 2040000):
            cmd(a, f'tb584 {NS} {n} exact')
            for pct in (10, 50, 90):
                t = time.monotonic()
                h = get(n, pct)
                t = time.monotonic() - t
                print('  ' + check(h, n, f'{n} at {pct} % ({t:.2f} s)'), flush=True)
        print('2. no trigger, stopped at different places of the ring')
        print('  ' + cmd(a, 'trig584 1 pos 3.6').splitlines()[0])
        for n in (1500000, 2000000):
            cmd(a, f'tb584 {NS} {n} exact')
            for tmo in range(22, 46, 2):
                print('  ' + check(get(n, 50, tmo, 1), n, f'{n}, {tmo} ms'), flush=True)
        print('3. delay after the trigger')
        cmd(a, 'trig584 1 pos 0')
        for n, post in ((100000, 1234), (100000, 1000000), (100000, 100001234), (2000000, 777), (2000000, 50003333)):
            cmd(a, f'tb584 {NS} {n} exact {post}')
            h = get(n, 50, 5000)
            print('  ' + check(h, n, f'{n} from {post} on (trig_pos {h["trig_pos"] * h["decim"]:.1f})'), flush=True)
        print('4. a screen frame, four channels, 1024 points')
        for n in (10240, 102400, 1024000, 2048000):
            cmd(a, f'tb584 {NS} {n} exact')
            ts = []
            for _ in range(4):
                t = time.monotonic()
                h = frame(s, 1024, 0xf, 1000, 1, 50)
                ts.append(time.monotonic() - t)
            print(f'  {n}: {st.median(ts):.3f} s (record alone {n * NS / 1e9:.3f} s), status {h["status"]:#x}, '
                  f'mask {h["ch_mask"]:#x}')
        s.close()
        print('end:', cmd(a, 'calbnc default'), '|', cmd(a, 'tb584 10 1072'))
    print(f'{bad} bad')
    sys.exit(bad != 0)


if __name__ == '__main__':
    main()
