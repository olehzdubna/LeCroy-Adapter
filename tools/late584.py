#!/usr/bin/env python3
"""late584.py HOST CH [--x10] [--set]: how far a record's edge is from the LC584's trigger mark with the trigger on input CH,
for every channel use (docs/12 §11.44). The CAL output, a square wave of 1 V, on BNC CH, or with --x10 at the tip of a 1:10
probe there. Rising and falling edges: half their sum is the input's own time, half their difference what is left of the
hysteresis (§11.36). With --set it goes to the adapter on top of what is there (late584) and is measured again; cal save
keeps it. Also, as a check, other V/div at 2 GS/s.
Needs lc584 init with the V/div table and the wave port free (stop the screen first). Ends with calbnc default. 20 s."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

N = 60                  # frames a slope
LIMIT = 0.03            # ns, after --set


def cross(h, ch, sign):
    """ns from the trigger to where the trace crosses 0 nearest to it, upwards (sign 1) or downwards"""
    d, p = h['data'][ch], h['trig_pos']
    x = [i + d[i] / (d[i] - d[i + 1]) for i in range(len(d) - 1) if d[i] * sign < 0 <= d[i + 1] * sign]
    return min((v - p for v in x), key=abs) * h['sample_ns'] * h['decim'] if x else None


def main():
    args = [x for x in sys.argv[1:] if not x.startswith('--')]
    ch, probe = int(args[1]), 10 if '--x10' in sys.argv else 1
    pairs = [''.join(sorted(f'{ch}{o}')) for o in range(1, 5) if o != ch]
    # by set: the sample period and the inputs in use
    sets = (('4f', 0.5, ['1234']), ('4', 1, ['1234']), ('2f', 0.25, pairs), ('2', 0.5, pairs), ('1ff', 0.125, [str(ch)]),
            ('1f', 0.25, [str(ch)]), ('1', 0.5, [str(ch)]))
    bad = 0
    with Adapter(args[0]) as a, socket.create_connection((args[0], PORT), timeout=30) as s:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()

        def scale(mv):
            """mv, the CAL signal's, over 5 divisions with its middle at 0"""
            cmd(f'vert {ch} {mv / 5000 / probe:g} dc -2.5 full')
            cmd(f'calbnc cal square 100000 {mv}')

        def edges(ns, inputs, sign):
            cmd(f'trig584 {ch} {"pos" if sign > 0 else "neg"} 0')
            cmd(f'tb584 {ns} 100 exact 0 {inputs}')
            out, t = [], time.monotonic()
            while len(out) < N and time.monotonic() - t < 3:
                h = frame(s, 100, 1 << (ch - 1), 300, 0, 50)
                if h['status'] & 1:
                    v = cross(h, ch, sign)
                    if v is not None and abs(v) < 3:
                        out.append(v)
            if len(out) < N:
                sys.exit(f'{ns} ns, inputs {inputs}: {len(out)} edges only: is the CAL signal on channel {ch}?')
            return st.mean(out), st.pstdev(out)

        def one(name, ns, inputs):
            (u, su), (d, sd) = edges(ns, inputs, 1), edges(ns, inputs, -1)
            print(f'  {name:3} {ns:5} ns, inputs {inputs:4}: rising {u:+.3f} (sd {su:.3f}), falling {d:+.3f} ({sd:.3f}): '
                  f'time {(u + d) / 2:+.3f}, hysteresis {(u - d) / 2:+.3f} ns', flush=True)
            return (u + d) / 2

        def everything():
            return {name: [one(name, ns, i) for i in use] for name, ns, use in sets}

        def there():
            """the adapter's times of this input, ps"""
            w = next(x for x in cmd('late584').splitlines() if x.startswith(f'ch{ch}:')).split()[1:-1]
            return dict(zip(w[::2], map(int, w[1::2])))

        try:
            scale(1000)
            old = there()
            print(f'channel {ch}, now set (ps): {old}')
            got = everything()
            if '--set' in sys.argv:
                for name, v in got.items():
                    cmd(f'late584 {ch} {name} {old[name] + round(st.mean(v) * 1000)}')
                print(f'set (ps): {there()}')
                for name, v in everything().items():
                    if abs(st.mean(v)) > LIMIT:
                        print(f'  {name}: {st.mean(v):+.3f} ns left  <-- BAD')
                        bad += 1
            print('other V/div, four inputs at 2 GS/s:')
            for mv in (100, 250, 500) if probe > 1 else (50, 100, 250, 500):       # from 2 mV/div on
                scale(mv)
                print(f'  {mv / 5} mV/div:', end='')
                one('', 0.5, '1234')
        finally:
            print('end:', cmd(f'trig584 {ch} pos 0'), '|', cmd('calbnc default'), '|', cmd('tb584 10 1072'))
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
