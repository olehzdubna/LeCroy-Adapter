#!/usr/bin/env python3
"""lz584.py HOST [CH...] [--set] [--check] [--cal CH] [--noise]: the 50 ohm path of the LC584's inputs against the 1 Mohm
one that the VAR data describe (struct lc584_lz, docs/12 §11.41). Nothing need be connected, and nothing may drive an input:
the 50 ohm resistor itself holds it at 0 V.

For gain codes across the three gain steps it looks for the offset DAC code that puts 0 V in the middle of the screen, and for
the effect of a DAC step, with 50 ohm at /1 and /10 and with the input grounded. The sensitivity follows from the factory's
volts per DAC step in the EEPROM, which has both paths: a DAC step of V volts at the BNC that moves the trace by n counts means
n / V counts a volt. --set sends the result with the lz584 command (cal save keeps it). --check: the trace's place at V/div and
offsets as `vert` sets them, dc50 and gnd. --cal CH: with the CAL BNC cabled to input CH, its level in 1 Mohm, 50 ohm and
grounded. --noise: the noise at 2 mV/div, with its largest excursions. The wave port must be free (stop the screen first)."""
import os, re, socket, statistics as st, struct, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

OUT = [0x100000, 0x400000, 0x100000, 0x400000]
STEP = [0x000000, 0x040000, 0x080000]                   # x1, x2, x5
LZ1, LZ10, GND, GND_ORIG = 0x4d02, 0x2d02, 0x6c02, 0x6e02
# none of the 1-2-5 values: their 1 Mohm zeros are from another table than the VAR data's, which the 50 ohm path uses
VDIVS = [['0.0105', '0.021', '0.052', '0.095'], ['0.0052', '0.0095'], ['0.0021', '0.0048']]
N = 500


def cmd(a, line):
    rc, out = a.cmd(line)
    if rc != 0:
        raise SystemExit(f'{line}: rc {rc}: {out}')
    return out.strip()


def samples(s, ch, frames=2):
    """the points of input ch (1..4) of some acquisitions from now on"""
    frame(s, N, 1 << (ch - 1), 100, 2)                   # one may be from before the last command
    d = []
    for _ in range(frames):
        d += frame(s, N, 1 << (ch - 1), 100, 2)['data'][ch]
    return d


def codes(out):
    m = re.search(r'gain ([0-9a-f]+) offset ([0-9a-f]+)', out)
    return int(m[1], 16), int(m[2], 16)


def eeprom(a):
    """by input: volts per DAC step at 50 ohm over that at 1 Mohm (mean of the two gains it has), and the /10 factor at 50 ohm"""
    ee = bytearray(2048)
    for m in re.finditer(r'ee ([0-9a-f]{3}) ([0-9a-f]{64})', cmd(a, 'trig584 std')):
        ee[int(m[1], 16):int(m[1], 16) + 32] = bytes.fromhex(m[2])
    res = []
    for k in range(4):
        at = ee.index(b'9614-3 ' + b'ABCD'[k:k + 1])
        f = [struct.unpack_from('<If', ee, at + 0x20 + 8 * i) for i in range(20)]
        slope = [(f[i + 4][1] - f[i][1]) / (f[i + 4][0] - f[i][0]) for i in (0, 5, 10, 15)]
        res.append((-(slope[0] / slope[2] + slope[1] / slope[3]) / 2, struct.unpack_from('<f', ee, at + 0x14)[0], slope))
    return res


def zero(a, s, ch, word, gain, guess, per):
    """input ch with this front-end word and gain code: the offset code of 0 counts, and counts a code (per: about)"""
    k = ch - 1
    cmd(a, f'lc584 fe {k} {word:06x}')
    cmd(a, f'lc584 gain {k} {gain:x}')
    code, pts = guess, []
    for _ in range(12):
        code = min(max(code, 0), 0x3fff)
        cmd(a, f'lc584 offset {k} {round(code):x}')
        d = samples(s, ch)
        m = st.mean(d)
        if abs(m) < 40:
            break
        code -= m / per * (1.0 if abs(m) < 120 else 1.5)
    else:
        return None
    mid = code - m / per
    for side in (-1, 1):
        c = round(min(max(mid + side * 60 / abs(per), 0), 0x3fff))
        cmd(a, f'lc584 offset {k} {c:x}')
        pts.append((c, st.mean(samples(s, ch, 3))))
    slope = (pts[1][1] - pts[0][1]) / (pts[1][0] - pts[0][0])
    return pts[0][0] - pts[0][1] / slope, slope


def measure(a, s, ch, ee, send):
    ratio, att10, _ = ee[ch - 1]
    own, tab, gains = {}, {}, []                         # gains: step, V/div, gain code, 1 Mohm zero, counts a code there
    for step, vs in enumerate(VDIVS):
        for v in vs:
            out = cmd(a, f'vert {ch} {v} dc 0 full')
            g, z = codes(out)
            word = int(re.search(r'front end ([0-9a-f]+)', out)[1], 16)
            ends = [codes(cmd(a, f'vert {ch} {v} dc {off} full'))[1] for off in (-2.5, 2.5)]
            tab[step, v] = 160 / (ends[1] - ends[0])     # counts a code as the table has it: `vert` places the trace by it
            r = zero(a, s, ch, word, g, z, tab[step, v])
            if r is None:
                raise SystemExit(f'ch{ch}: no 1 Mohm zero at {v}: a signal on the input?')
            own[step, v] = r[0]                          # where 0 V is now: the table may be some codes old
            gains.append((step, v, g, z, r[1]))
    lz, kap, place = {}, [], []
    for name, word, use in (('50/1', LZ1, gains), ('50/10', LZ10, gains[:3]), ('gnd', GND, gains)):
        for step, v, g, z, c1 in use:
            r = zero(a, s, ch, OUT[ch - 1] | STEP[step] | word, g, 17100 - 1.06 * z if name == '50/1' or (step, v) not in lz
                     else lz[step, v][0], -0.95 * c1)
            if r is None:
                print(f'ch{ch} {name} {v}: no zero found', flush=True)
                continue
            if name == '50/1':
                lz[step, v] = r
                kap.append(r[1] / c1)
                place.append(r[1] / tab[step, v])
            sums = f'{r[0] + z:8.1f} {r[0] + own[step, v]:8.1f}'
            print(f'ch{ch} {name:5s} x{(1, 2, 5)[step]} {v:6s} gain {g:5d}: zero {r[0]:8.1f} (1M {z}), counts/code '
                  f'{r[1]:+.4f} (1M {c1:+.4f}, ratio {r[1] / c1:+.4f}), sum {sums}' +
                  ('' if name == '50/1' else f', shift {r[0] - lz[step, v][0]:+.1f}'), flush=True)
            if name != '50/1':
                lz.setdefault(name, []).append(r[0] - lz[step, v][0])
    kappa, kplace = st.mean(kap), st.mean(place)
    # zero(50 ohm) = K + zero(1 Mohm) / kappa: K by step, from the zeros the table has
    ks = [[lz[step, v][0] - z / kappa for st_, v, g, z, c in gains if st_ == step and (step, v) in lz] for step in range(3)]
    now = [r[0] - own[at] / kappa for at, r in lz.items() if isinstance(at, tuple)]
    fits = [(st.mean(x), 1 / kappa) for x in ks]
    att1 = ratio / -kappa
    print(f'ch{ch}: ratio {kappa:.4f} (spread {max(kap) - min(kap):.4f}), '
          f'over that of the table {kplace:.4f} ({max(place) - min(place):.4f}), EEPROM volts a step {ratio:.4f}: att {att1:.4f} '
          f'{att1 * att10:.4f}; K {[f"{min(x):.0f}..{max(x):.0f}" for x in ks]}, '
          f'with the 1 Mohm zeros of now {min(now):.0f}..{max(now):.0f}', flush=True)
    # what the original's Grounded position does
    step, v, g, z, c1 = gains[2]
    cmd(a, f'lc584 fe {ch - 1} {OUT[ch - 1] | GND_ORIG:06x}')
    cmd(a, f'lc584 gain {ch - 1} {g:x}')
    m = []
    for c in (z - 1000, z, z + 1000):
        cmd(a, f'lc584 offset {ch - 1} {c:x}')
        m.append(st.mean(samples(s, ch)))
    print(f'ch{ch}: 9.3.0\'s Grounded word at offset codes {z - 1000}, {z}, {z + 1000}: {[round(x, 1) for x in m]} counts', flush=True)
    text = f'lz584 {ch} {att1:.5f} {att1 * att10:.5f} {kplace:.5f} ' + ' '.join(f'{c:.2f}' for c, _ in fits) + ' ' + \
        ' '.join(f'{b:.5f}' for _, b in fits) + f' {st.mean(lz["50/10"]):.2f} {st.mean(lz["gnd"]):.2f}'
    print(text, flush=True)
    if send:
        cmd(a, text)
    cmd(a, f'vert {ch} 500m dc 0 full')


def check(a, s, ch):
    worst = {}
    for cpl, vs in (('dc50', ['2m', '3.1m', '5m', '7.2m', '10m', '14m', '20m', '50m', '88m', '100m', '0.31', '500m', '1']),
                    ('gnd', ['2m', '3.1m', '5m', '10m', '50m', '100m', '500m', '1', '3.1', '10'])):
        for v in vs:
            e = []
            for off in (-2.5, 0, 2.5):
                out = cmd(a, f'vert {ch} {v} {cpl} {off} full')
                got = float(re.search(r'offset ([-+.\d]+) div', out)[1])
                e.append(st.mean(samples(s, ch)) / 32 - got)
            worst[cpl] = max(worst.get(cpl, 0), *map(abs, e))
            print(f'ch{ch} {cpl:4s} {v:5s}: off by {e[0]:+.3f} {e[1]:+.3f} {e[2]:+.3f} div', flush=True)
    print(f'ch{ch}: worst {worst}', flush=True)
    cmd(a, f'vert {ch} 500m dc 0 full')


# 50 ohm V/div, the 1 Mohm one with the same divisions, and the two levels of the CAL BNC in mV (open; half into 50 ohm)
CAL = [('1', '2', 100, 1000), ('500m', '1', 100, 1000), ('200m', '0.4', 100, 1000), ('0.11', '0.22', 100, 1000),
       ('0.095', '0.19', 100, 1000), ('50m', '100m', 100, 500), ('20m', '0.04', 50, 200), ('10m', '20m', 50, 100)]


def cal(a, s, ch):
    def volts(v):
        return float(v[:-1]) / 1000 if v.endswith('m') else float(v)

    def step(v, cpl, lo, hi, part):
        """between two DC levels of the CAL BNC, by this V/div; part of them is at the input: that sets the offset"""
        x = []
        cmd(a, f'vert {ch} {v} {cpl} {-(lo + hi) / 2000 * part / volts(v):.2f} full')
        for mv in (lo, hi):
            cmd(a, f'calbnc dc square 1000 {mv}')
            time.sleep(0.05)
            x.append(st.mean(samples(s, ch, 6)) / 32)
        return (x[1] - x[0]) * volts(v)
    for v, v1, lo, hi in CAL:
        ref, x = step(v1, 'dc', lo, hi, 1), step(v, 'dc50', lo, hi, 0.5)
        print(f'ch{ch}: {lo} to {hi} mV: 1 Mohm at {v1}/div {ref * 1000:.2f} mV, 50 ohm at {v}/div (/{10 if volts(v) >= 0.1 else 1}) '
              f'{x * 1000:.2f} mV, {x / ref:.4f} of it (source {50 * (ref / x - 1):.2f} ohm)', flush=True)
    for v in ('2m', '10m', '100m'):
        print(f'ch{ch}: grounded, {v}/div: {step(v, "gnd", 100, 1000, 0) * 1000:+.3f} mV of 900', end='; ', flush=True)
        d = []
        for mode in ('dc', 'cal'):
            cmd(a, f'calbnc {mode} square 1000000 1000')
            time.sleep(0.05)
            d.append(st.pstdev(samples(s, ch, 6)) / 32 * volts(v) * 1000)
        print(f'noise {d[0]:.3f} mV rms, with 1 V of 1 MHz square wave {d[1]:.3f}', flush=True)
    cmd(a, 'calbnc default')
    cmd(a, f'vert {ch} 500m dc 0 full')


def noise(a, s, chans):
    for ch in chans:
        cmd(a, f'vert {ch} 2m dc 0 full')
    dev, peak, t0 = {c: [] for c in chans}, {c: [] for c in chans}, time.time()
    mask = sum(1 << (c - 1) for c in chans)
    while time.time() - t0 < 10:
        h = frame(s, 1000, mask, 100, 2)
        for c in chans:
            d = h['data'][c]
            m = st.mean(d)
            dev[c].append(st.pstdev(d))
            peak[c].append(max(max(d) - m, m - min(d)))
    for c in chans:
        print(f'ch{c} at 2 mV/div, {len(dev[c])} frames: {st.mean(dev[c]):.2f} counts rms (at most {max(dev[c]):.2f}), peak '
              f'{st.median(peak[c]):.1f} (at most {max(peak[c]):.1f})', flush=True)
        cmd(a, f'vert {c} 500m dc 0 full')


args = sys.argv[1:]
host = args.pop(0)
calch = int(args.pop(args.index('--cal') + 1)) if '--cal' in args else None
chans = [int(x) for x in args if x.isdigit()] or [1, 2, 3, 4]
with Adapter(host) as adapter:
    sock = socket.create_connection((host, PORT), timeout=10)
    cmd(adapter, 'tb584 20 1072')
    t = time.time()
    if '--noise' in args:
        noise(adapter, sock, chans)
    elif calch:
        cal(adapter, sock, calch)
    elif '--check' in args:
        for c_ in chans:
            check(adapter, sock, c_)
    else:
        cmd(adapter, 'zero584 clear')                     # the fit is to the tables' own zeros
        table = eeprom(adapter)
        for c_ in chans:
            measure(adapter, sock, c_, table, '--set' in args)
        cmd(adapter, 'zero584 auto on')
    print(f'{time.time() - t:.0f} s; end:', cmd(adapter, 'tb584 10 1072'))
