#!/usr/bin/env python3
"""wavetrig584.py HOST: the software trigger of wave_frame_lc584 on the CAL BNC's 1 kHz square wave at BNC 1
(200 mV/div, 0 V at -2.5 div, so the wave runs -80..+80 counts). Per case: trigger settings, time base, frames in
NORM mode; counts TRIGGERED/TIMEOUT, checks the trace through the level at trig_pos with the right slope, and the
spread of the trace at fixed times from the trigger across frames (a still trace has none). Needs the CAL BNC at
1 kHz on BNC 1 (docs/12 §11.18) and the wave port free (one client: stop the screen first)."""
import os, socket, statistics as st, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

CASES = [  # (label, tb584 args, trig584 args, frames, timeout ms)
    ('50 us/div, rising, 0 div', '500 1072', '1 pos 0', 20, 2000),
    ('20 us/div, rising, 0 div', '200 1072', '1 pos 0', 20, 2000),
    ('20 us/div, falling, 0 div', '200 1072', '1 neg 0', 20, 2000),
    ('20 us/div, rising, +1.5 div', '200 1072', '1 pos 1.5', 20, 2000),
    ('20 us/div, rising, -1.5 div', '200 1072', '1 pos -1.5', 20, 2000),
    ('1 us/div, rising, 0 div', '10 1072', '1 pos 0', 10, 3000),
    ('100 us/div, rising, 0 div', '1000 1072', '1 pos 0', 5, 3000),
    ('20 us/div, rising, +3 div (above the wave)', '200 1072', '1 pos 3', 3, 1000),
]

def at(d, x):
    i = int(x)
    return d[i] + (x - i) * (d[i + 1] - d[i]) if 0 <= i < len(d) - 1 else None

with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=10)
    for label, tb, tr, n, tmo in CASES:
        a.cmd(f'tb584 {tb}'); a.cmd(f'trig584 {tr}')
        lvl = float(tr.split()[2]) * 32
        falling = 'neg' in tr
        t0 = time.time(); stat = {}; cross = []; slope_ok = 0; marks = {k: [] for k in (-200, -20, -3, 3, 20, 200)}
        for _ in range(n):
            h = frame(s, 1072, 0x1, tmo, 0, 50)
            stat[h['status']] = stat.get(h['status'], 0) + 1
            if h['status'] != 1:
                continue
            d, p = h['data'][1], h['trig_pos']
            cross.append(at(d, p) - lvl)
            before, after = at(d, p - 3), at(d, p + 3)
            if before is not None and after is not None and ((after < before) if falling else (after > before)):
                slope_ok += 1
            for k in marks:
                v = at(d, p + k)
                if v is not None:
                    marks[k].append(v)
        dt = time.time() - t0
        tg = stat.get(1, 0)
        print(f'{label}: {n} frames in {dt:.1f} s, triggered {tg}, timeout {stat.get(4, 0)}, other '
              f'{sum(v for k, v in stat.items() if k not in (1, 4))}; decim {h["decim"]}, '
              f'{h["sample_ns"] * h["decim"]:g} ns per point')
        if tg:
            print(f'   trace at trig_pos minus level: mean {st.mean(cross):+.2f}, '
                  f'max |{max(abs(c) for c in cross):.2f}| counts; slope right in {slope_ok} of {tg}')
            print('   at points from the trigger (mean / spread p-p, counts): ' + ', '.join(
                f'{k:+d}: {st.mean(v):+.1f}/{max(v) - min(v):.1f}' for k, v in marks.items() if v))
        sys.stdout.flush()
    s.close()
    a.cmd('tb584 10 1072'); a.cmd('trig584 1 pos 0')
