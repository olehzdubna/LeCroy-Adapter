#!/usr/bin/env python3
"""hold584.py HOST [CHANNEL]: the hold-off of the LC584's edge trigger (trig584 holdoff; docs/12 §11.48), the CAL output on the
channel's BNC (default 1), about a minute. A sequence's time stamps show when the triggers come, in periods of the signal:
 1. events: with n of them left out all triggers are n + 1 periods apart, or a multiple where the acquisition was not ready
 2. times: likewise as many periods as the time takes, and one more if the chip starts its timer with the first edge after the
    trigger instead of with the trigger itself
 3. where the time goes over from k periods to k + 1: how exact it is
 4. marks: where the trigger is on the edge, against the plain edge trigger
 5. with the trigger coupled HF, and off again
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the trigger on the channel, DC,
level 0, without hold-off, and calbnc default."""
import functools, math, os, re, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT, REQ_SEQ, ST_RETRY  # noqa: E402

bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    if len(sys.argv) < 2 or ch not in (1, 2, 3, 4):
        sys.exit(__doc__)
    mask = 1 << (ch - 1)
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        scale = [1.0]                   # the CAL output's clock against the time stamps', some 35 ppm

        def gaps(count, hz, limit=8.0):
            """a sequence's times between triggers in periods; [] if it did not get complete"""
            cmd(f'seq584 {count}')
            end = time.monotonic() + limit
            while True:
                h = frame(s, 1000, mask, 200, REQ_SEQ, 50, 0)
                if h['status'] & 1:
                    break
                if not h['status'] & (4 | ST_RETRY) or time.monotonic() > end:
                    return []
            t = [float(x) for x in re.findall(r'^\d+ ([\d.]+) ms, adapter', cmd(f'seq584 times 1 {count}'), re.M)]
            per = scale[0] * 1e3 / (125e6 * int((2**32 - 1) * hz / 125e6) / 2**32)
            return [(y - x) / per for x, y in zip(t, t[1:])] if len(t) == count else []

        def every(hold, count, hz, recs=(1000, 13000)):
            """the largest number of periods all these times are multiples of, and the text of what came. Records of 1 and 13 us:
            the acquisition is ready again after some 32 and 44 us"""
            cmd(f'trig584 holdoff {hold}')
            g = []
            for n in recs:
                cmd(f'tb584 1 {n} exact 0 1234')
                x = gaps(min(count, 40) if n > 13000 else count, hz)        # as many as the memory holds
                if not x:
                    return 0, f'no complete sequence with {n} samples'
                g += x
            n = [round(x) for x in g]
            if max(abs(x - y) for x, y in zip(g, n)) > 0.1 or min(n) < 1:
                return 0, f'{len(g)} times, periods {[round(x, 2) for x in g[:8]]}'
            few = sorted(set(n))
            return functools.reduce(math.gcd, n), f'apart by {", ".join(map(str, few[:6]))}{" .." if len(few) > 6 else ""}'

        def lattice(hold, want, count, hz):
            got, text = every(hold, count, hz, (1000, 13000, 30000) if want / hz < 1e-3 else (1000,))
            verdict(got == want, f'{hold} at {hz / 1000:g} kHz: every {got} periods, {text}' + ('' if got == want else f'; {want} expected'))

        def signal(hz):
            cmd(f'calbnc cal square {hz} 1000')
            time.sleep(0.1)

        def mark(rising, n=20):
            got = []
            for _ in range(n):
                h = frame(s, 1000, mask, 100, 0, 50)
                if not h['status'] & 1:
                    continue
                d = [v if rising else -v for v in h['data'][ch]]
                x = [i + d[i] / (d[i] - d[i + 1]) for i in range(len(d) - 1) if d[i] < 0 <= d[i + 1]]
                if x:
                    got.append((h['trig_pos'] - min(x, key=lambda v: abs(v - h['trig_pos']))) * h['sample_ns'] * h['decim'])
            return got

        cmd('seq584 off')
        cmd(f'vert {ch} 200m dc -2.5 full')
        cmd('trig584 edge')
        cmd('trig584 holdoff off')
        cmd(f'trig584 {ch} pos 0 dc')
        cmd('tb584 1 1000 exact 0 1234')
        try:
            signal(1000000)
            if not mark(True, 3):
                print(f'no signal on channel {ch}: is the CAL cable on its BNC?')
                return 1
            cmd('trig584 holdoff events 1000')
            g = gaps(100, 1000000)
            if len(g) != 99 or max(g) - min(g) > 0.01 or abs(g[0] / 1001 - 1) > 2e-4:
                print(f'no even sequence at 1 MHz with every 1001st edge: {g[:5]}')
                return 1
            scale[0] = st.mean(g) / 1001
            print(f'channel {ch}, the CAL output against the scope\'s clock: {(scale[0] - 1) * 1e6:+.1f} ppm\n1. events')
            lattice('off', 1, 100, 1000000)
            for n in (1, 2, 3, 7, 15, 16, 17, 37, 100, 1000):
                lattice(f'events {n}', n + 1, 100, 1000000)
            lattice('events 20000', 20001, 20, 1000000)
            signal(2000000)
            lattice('events 1000000', 1000001, 5, 2000000)

            print('2. times')
            signal(1000000)
            got, text = every('time 1500', 100, 1000000)
            late = got - 2
            verdict(late in (0, 1), f'time 1500 at 1000 kHz: every {got} periods, {text}: the time counts from ' +
                    ('the trigger' if late == 0 else 'the first edge after the trigger' if late == 1 else '?'))
            late = late if late in (0, 1) else 0
            for t in (2, 9, 50, 99, 100, 500, 3300, 36500, 99500):
                lattice(f'time {t}', t // 1000 + 1 + late, 100, 1000000)
            for t, hz, n in ((1050000, 10000, 50), (99.5e6, 1000, 8), (999.5e6, 1000, 3)):
                signal(hz)
                lattice(f'time {t:.0f}', int(t * hz / 1e9) + 1 + late, n, hz)

            print('3. how exact')
            for hz, k in ((1000000, 1), (1000000, 2), (200000, 1), (20000, 1), (50000, 2), (1000000, 60), (1000, 1), (1000, 10)):
                signal(hz)
                true = k * 1e9 / hz
                lo, hi = true * (1 - min(0.1, 0.4 / k)), true * (1 + min(0.1, 0.4 / k))
                while hi - lo > max(0.4, true * 2e-6):
                    m = (lo + hi) / 2
                    slow = true > 40000             # ready for every one
                    got, text = every(f'time {m:.2f}', 12 if slow else 50, hz, (1000,) if slow else (1000, 13000))
                    if got == 0:
                        verdict(False, f'time {m:.2f} at {hz / 1000:g} kHz: {text}')
                        break
                    lo, hi = (lo, m) if got % (k + 1 + late) == 0 else (m, hi)
                e = (lo + hi) / 2 - true
                verdict(abs(e) < 10 + 1e-4 * true, f'{k} periods of {hz / 1000:g} kHz, {true:.0f} ns: left out from {e:+.1f} ns on')

            print('4. marks')
            cmd('seq584 off')
            cmd('tb584 0.5 1000 exact 0 1234')
            signal(1000000)
            for slope in ('pos', 'neg'):
                cmd(f'trig584 {ch} {slope} 0 dc')
                ref = None
                for hold in ('off', 'time 50', 'time 1500', 'time 40500', 'events 1', 'events 17', 'events 100'):
                    cmd(f'trig584 holdoff {hold}')
                    x = mark(slope == 'pos')
                    if len(x) < 20:
                        verdict(False, f'{slope}, {hold}: {len(x)} of 20 with an edge')
                        continue
                    ref = st.median(x) if ref is None else ref
                    verdict(abs(st.median(x) - ref) < 0.3 and st.pstdev(x) < 0.3, f'{slope}, {hold}: the trigger {st.median(x):+.2f} ns '
                            f'after the edge, sd {st.pstdev(x):.2f}')

            print('5. coupled HF, and off')
            cmd('tb584 1 1000 exact 0 1234')
            cmd(f'trig584 {ch} pos 0 hf')
            time.sleep(0.3)
            # HF takes every 4th edge: 32 and 61 us tell 28 periods from 56
            lattice('off', 4, 100, 1000000)
            lattice('time 9500', 12 + 4 * late, 100, 1000000)
            lattice('events 6', 28, 100, 1000000)
            cmd(f'trig584 {ch} pos 0 dc')
            lattice('off', 1, 100, 1000000)
        finally:
            for line in ('seq584 off', 'trig584 holdoff off', 'tb584 10 1072'):
                cmd(line)
            print('end:', cmd(f'trig584 {ch} pos 0 dc').splitlines()[0], '|', cmd(f'vert {ch} 200m dc 0 full').splitlines()[0], '|',
                  cmd('calbnc default'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
