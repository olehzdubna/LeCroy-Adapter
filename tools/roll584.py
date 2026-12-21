#!/usr/bin/env python3
"""roll584.py HOST: roll on the wave port (WAVE_REQ_ROLL, docs/12 §11.22) at 100 ms/div: 1 ms a point, 100 us a
sample. Needs lc584 init, the CAL BNC cabled to BNC 1 and the wave port free (stop the screen first).
1. The CAL square wave at 500 Hz: it runs off the sampling clock, so the points alternate high and low; a lost or
   doubled sample breaks the alternation. Also the points against the time (1000 a second), the gaps in the
   numbering, and the adapter's count of blocks and lost blocks (roll584).
2. The CAL output as a DC level stepped between 200 and 800 mV every 0.25 s by command: the steps in the points,
   their spacing (250 points less the command's own jitter).
Ends with calbnc default and tb584 10 1072."""
import os, socket, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

ROLL, START, ST_ROLL = 4, 0x40, 0x20


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


def run(s, secs, step=None):
    """roll requests for secs: the points of BNC 1 by number, the replies, and step(t) called between them. A
    first request gives the position (its points are older than the run and not kept)."""
    pts, replies, starts, gaps = {}, 0, 0, 0
    h = frame(s, 1072, 0x1, 200, ROLL, 50, 0)
    pos = h['roll_first'] + h['points']
    t0 = time.monotonic()
    while time.monotonic() - t0 < secs:
        h = frame(s, 1072, 0x1, 200, ROLL, 50, pos)
        if not h['status'] & ST_ROLL:
            raise SystemExit(f'not a roll reply: status {h["status"]:#x}')
        replies += 1
        if h['status'] & START:
            starts += 1
        elif h['roll_first'] != pos:
            gaps += 1
        for i, v in enumerate(h['data'].get(1, ())):
            pts[h['roll_first'] + i] = v
        pos = h['roll_first'] + h['points']
        if step:
            step(time.monotonic() - t0)
    return pts, replies, starts, gaps, time.monotonic() - t0, h


with Adapter(sys.argv[1]) as a:
    s = socket.create_connection((sys.argv[1], PORT), timeout=10)
    print(cmd(a, 'tb584 1000000 1072'))
    print(cmd(a, 'vert 1 200m dc -2.5 full'))
    print(cmd(a, 'calbnc cal square 500 1000'))
    pts, replies, starts, gaps, secs, h = run(s, 6.0)
    first, last = min(pts), max(pts)
    v = [pts[i] for i in range(first, last + 1) if i in pts]
    breaks = sum(1 for x, y in zip(v, v[1:]) if not ((x > 40 and y < -40) or (x < -40 and y > 40)))
    print(f'square 500 Hz: {len(v)} points in {secs:.2f} s ({len(v) / secs:.0f} a second; 1000 expected), '
          f'{replies} replies, {starts} start, {gaps} gaps in the numbering; decim {h["decim"]}, '
          f'{h["sample_ns"] / 1000:.0f} us a sample')
    print(f'  high {sum(1 for x in v if x > 40)}, low {sum(1 for x in v if x < -40)}, '
          f'alternation broken {breaks} times; first points {v[:12]}')
    print(' ', cmd(a, 'roll584').splitlines()[-1])
    # 2. DC steps by command
    state = {'next': 0.25, 'hi': False, 'sent': []}

    def step(t):
        if t >= state['next']:
            state['hi'] = not state['hi']
            cmd(a, f'calbnc dc 1000 {800 if state["hi"] else 200}')
            state['sent'].append(t)
            state['next'] += 0.25

    cmd(a, 'calbnc dc 1000 200')
    pts, replies, starts, gaps, secs, h = run(s, 3.0, step)
    first, last = min(pts), max(pts)
    v = [pts.get(i) for i in range(first, last + 1)]
    edges = [i for i in range(1, len(v)) if v[i] is not None and v[i - 1] is not None and
             (v[i] > 0) != (v[i - 1] > 0)]
    sp = [b - a_ for a_, b in zip(edges, edges[1:])]
    lo = [x for x in v if x is not None and x < 0]
    hi = [x for x in v if x is not None and x > 0]
    print(f'DC steps: {len(edges)} edges ({len(state["sent"])} commands), spacing {sp} points; levels '
          f'{sum(lo) / max(1, len(lo)):.1f} and {sum(hi) / max(1, len(hi)):.1f} counts '
          f'(200 and 800 mV at 200 mV/div, -2.5 div: -48 and +48); {gaps} gaps')
    print(' ', cmd(a, 'roll584').splitlines()[-1])
    s.close()
    print('end:', cmd(a, 'calbnc default'), '|', cmd(a, 'tb584 10 1072'))
