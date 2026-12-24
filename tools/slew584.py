#!/usr/bin/env python3
"""slew584.py HOST: the slew rate trigger of the LC584 (trig584 slew, upper; docs/12 §11.32), the CAL output on BNC 1.
Its edges take some ns, so what can be tried is times below about 30 ns.
  1. triggers or not, both slopes: with the levels within the signal and beyond it, with limits far off the edge's time
  2. where: the time from the edge crosses the second level to the trigger
  3. the edge's time as the chip finds it (where >= and <= change over, by halving) against the records, for several
     pairs of levels, also at 200 and 25 MHz bandwidth
Beyond a division from the centre the edges are flat, and a small error of a level is some ns: times shown only, as is
the reduced bandwidth.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with the edge trigger and
calbnc default."""
import os, socket, statistics as st, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402
from smart584 import edge  # noqa: E402

CPD = 32	# counts a division
bad = 0


def verdict(ok, text):
    global bad
    bad += not ok
    print(f'  {text}{"" if ok else "  <-- BAD"}', flush=True)


def main():
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def shots(n):
            r = [frame(s, 1000, 1, 60, 0, 50) for _ in range(n)]
            return [h for h in r if h['status'] & 1]

        def levels(neg, lo, hi):
            cmd(f'trig584 upper {hi}')
            cmd(f'trig584 1 {"neg" if neg else "pos"} {lo}')

        def took(got, neg, lo, hi):
            """the edge's times between the levels in the records, ns"""
            r = []
            for h in got:
                x, y = edge(h, neg, lo * CPD), edge(h, neg, hi * CPD)
                if x is not None and y is not None:
                    r.append(abs(x - y))
            return r

        try:
            cmd('vert 1 200m dc -2.5 full')
            cmd('tb584 0.5 1000 exact 0 1234')
            cmd('calbnc cal square 1000000 1000')
            cmd('trig584 edge')
            cmd('trig584 1 pos 0')
            if not shots(3):
                raise SystemExit('no trigger on channel 1: is the CAL cable on BNC 1?')
            print('1. triggers or not, 1 MHz square wave of 5 divisions')
            for neg in (False, True):
                name = 'falling' if neg else 'rising'
                res = []
                for lo, hi, inside in ((-1.5, 1.5, True), (-1.5, 4, False), (-4, 1.5, False)):
                    levels(neg, lo, hi)
                    for lim, passes in (('', True), ('gt 0.6', True), ('gt 40', False), ('lt 40', True), ('lt 0.6', False),
                                        ('gt 200', False), ('lt 200', True), ('lt 40 gt 0.6', True), ('lt 200 gt 0.6', True),
                                        ('lt 200 gt 40', False), ('lt 0.6 gt 40', False), ('lt 40 gt 200', True)):
                        cmd(f'trig584 slew {lim}'.strip())
                        res.append((lo, hi, lim, 3 if inside and passes else 0, len(shots(3))))
                wrong = [x for x in res if x[3] != x[4]]
                verdict(not wrong, f'{name}: {len(res) - len(wrong)} of {len(res)} as they should'
                        f'{", not (levels, limits, wanted, got of 3): " + str(wrong) if wrong else ""}')

            print('2. the trigger, after the edge crosses the second level')
            for neg in (False, True):
                for lo, hi in ((-1.5, 1.5), (-1, 0), (0, 1)):
                    levels(neg, lo, hi)
                    for lim in ('', 'lt 40'):
                        cmd(f'trig584 slew {lim}'.strip())
                        e = [x for x in (edge(h, neg, (lo if neg else hi) * CPD) for h in shots(12)) if x is not None]
                        verdict(len(e) == 12 and (abs(st.mean(e)) < 1.5 or max(-lo, hi) > 1), f'{"falling" if neg else "rising"} {lo} .. {hi} div, '
                                f'{lim or "any time"}: {len(e)} of 12' +
                                (f', {st.mean(e):+.2f} ns, sd {st.pstdev(e):.2f}' if e else ''))

            print('3. the edge\'s time')
            for bw in ('full', '200m', '25m'):
                cmd(f'vert 1 200m dc -2.5 {bw}')
                for neg in (False, True):
                    for lo, hi in ((-0.5, 0.5), (-1, 1), (-1.5, 1.5), (-1.8, 1.8)) if bw == 'full' else ((-1.5, 1.5),):
                        levels(neg, lo, hi)
                        cmd('trig584 slew')
                        w = took(shots(12), neg, lo, hi)
                        text = f'{bw}, {"falling" if neg else "rising"} {lo} .. {hi} div: '
                        if len(w) < 12:
                            verdict(bw != 'full', text + f'{len(w)} of 12 records with it')
                            continue
                        out = []
                        for test in ('gt', 'lt'):
                            x, y = 0.6, 40
                            while y - x > 0.1:
                                mid = (x + y) / 2
                                cmd(f'trig584 slew {test} {mid:.2f}')
                                if (len(shots(3)) > 1) == (test == 'gt'):
                                    x = mid
                                else:
                                    y = mid
                            out.append((x + y) / 2)
                        true = st.mean(w)
                        mid = st.mean(out)	# one odd edge of the many in a shot's time is enough for either limit
                        verdict(bw != 'full' or hi > 1 or abs(mid - true) < 2, text + f'{true:.2f} ns in the records (sd '
                                f'{st.pstdev(w):.2f}), >= changes at {out[0]:.2f}, <= at {out[1]:.2f}: {mid - true:+.2f}')
        finally:
            print('end:', cmd('trig584 edge').splitlines()[0], '|', cmd('trig584 1 pos 0').splitlines()[0], '|',
                  cmd('vert 1 200m dc -2.5 full').splitlines()[0], '|', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
        h = frame(s, 1000, 1, 300, 0, 50)
        verdict(h['status'] & 1, 'and the edge trigger again')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
