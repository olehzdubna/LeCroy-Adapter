#!/usr/bin/env python3
"""use584.py HOST: Channel Use of the LC584 (tb584 ... exact <post> <inputs>, docs/20 §7). The CAL output on BNC 1, the
others open.
  1. every choice of inputs: the square wave is on input 1 only, the others are flat at an offset of their own
  2. 4 and 8 GS/s: where the trigger lies against the edge, and the rise time
  3. records of 1 M to 8 M: every edge against an even grid (record584.py)
  4. the frame of 1024 points and its time
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default."""
import itertools, os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402
import record584 as rec  # noqa: E402

LEVEL = {2: 32, 3: -32, 4: -64}         # counts of the open inputs
USES = [''.join(c) for n in (1, 2) for c in itertools.combinations('1234', n)] + ['1234']


def main():
    bad = 0
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        cmd('vert 1 200m dc -2.5 full')
        for k, v in LEVEL.items():
            cmd(f'vert {k} 200m dc {v / 32} full')
        cmd('calbnc cal square 1000000 1000')
        cmd('trig584 1 pos 0')
        print('1. routing')
        for u in USES:
            for ns in (0.125, 0.25, 0.5, 10):
                if ns * (4 / len(u)) < 0.5 and not (ns == 0.25 and len(u) < 4) and not (ns == 0.125 and len(u) == 1):
                    continue
                cmd(f'tb584 {ns} 4096 exact 0 {u}')
                h = frame(s, 4096, 0xf, 500, 1, 50)
                ok = h['status'] & 1 and h['ch_mask'] == sum(1 << (int(c) - 1) for c in u) and h['sample_ns'] == ns
                txt = []
                for k, d in h['data'].items():
                    lo, hi = min(d), max(d)
                    ok = ok and (lo < -50 and hi > 50 if k == 1 else abs(st.mean(d) - LEVEL[k]) < 5 and hi - lo < 16)
                    txt.append(f'{k}: {lo}..{hi}')
                bad += not ok
                print(f'  {u:4} {ns:6} ns: {", ".join(txt)}{"" if ok else f"  <-- BAD {h}"[:200]}', flush=True)
        print('2. the trigger against the edge')
        for u in ('1234', '12', '14', '1'):
            for ns in (0.125, 0.25, 0.5, 1, 2, 10):
                if ns * (4 / len(u)) < 0.5 and not (ns == 0.25 and len(u) < 4) and not (ns == 0.125 and len(u) == 1):
                    continue
                cmd(f'tb584 {ns} 1024 exact 0 {u}')
                d, rise = [], []
                for _ in range(30):
                    h = frame(s, 1024, 1, 500, 0, 50)
                    if not h['status'] & 1:
                        continue
                    x = h['data'][1]
                    up = [i for i, r in rec.edges(x) if r]
                    if up:
                        e = min(up, key=lambda i: abs(i - h['trig_pos']))
                        d.append((e - h['trig_pos']) * ns * 1000)
                    lo, hi = st.median(sorted(x)[:100]), st.median(sorted(x)[-100:])
                    if up and hi - lo > 80:
                        i = int(e)
                        while i > 0 and x[i] > lo + 0.1 * (hi - lo):
                            i -= 1
                        j = i
                        while j < 1023 and x[j] < lo + 0.9 * (hi - lo):
                            j += 1
                        rise.append((j - i) * ns)
                if len(d) < 20:
                    bad += 1
                    print(f'  {u:4} {ns:6} ns: {len(d)} of 30 with an edge  <-- BAD')
                    continue
                print(f'  {u:4} {ns:6} ns: edge at {st.mean(d):7.0f} ps of the trigger, sd {st.stdev(d):4.0f}, '
                      f'rise {st.median(rise) if rise else 0:.2f} ns', flush=True)
        print('3. long records')
        cmd('calbnc cal square 10000 1000')
        for u, ns, n in (('12', 0.25, 1000000), ('12', 0.25, 4000000), ('14', 0.5, 4080000), ('1', 0.25, 4000000),
                         ('1', 0.125, 8000000), ('1', 0.25, 8000000), ('1', 0.5, 8160000)):
            cmd(f'tb584 {ns} {n} exact 0 {u}')
            for pct in (10, 50, 90):
                h = frame(s, n // -(-n // 65535), 1, 1000, 0, pct)
                print('  ' + rec.check(h, n, f'{u} {ns} ns {n} at {pct} %', ns), flush=True)
        print('4. a screen frame of 1024 points')
        for u, ns, n in (('1234', 0.5, 2048000), ('12', 0.5, 4096000), ('1', 0.5, 8192000), ('1', 0.125, 10240)):
            cmd(f'tb584 {ns} {n if n < 8160000 else 8000 * 1024 - 1024 * 40} exact 0 {u}')
            t = time.monotonic()
            for _ in range(4):
                h = frame(s, 1024, 0xf, 1000, 1, 50)
            print(f'  {u:4} {n}: {(time.monotonic() - t) / 4:.3f} s, status {h["status"]:#x}')
        print('end:', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    bad += rec.bad
    print(f'{bad} bad')
    sys.exit(bad != 0)


if __name__ == '__main__':
    main()
