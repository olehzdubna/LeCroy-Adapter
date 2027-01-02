#!/usr/bin/env python3
"""filter584.py HOST CHANNEL GENERATOR cable FROM TO [DBM]   first: the cables alone, joined where the filter will be
filter584.py HOST CHANNEL GENERATOR NAME [FROM TO]        then: the filter in between; writes NAME.csv and NAME.png
A filter's (cable's, amplifier's, attenuator's) frequency response with the LC584 and a Racal 3271 (tools/racal3271.py; GENERATOR as there or
as for freqhp.py, FROM and TO as its frequencies: 1M 500M), at 50 ohm on both sides: generator - cable - filter - cable - CHANNEL, which goes to
50 ohm. Under a minute each.

The generator goes from frequency to frequency, the scope takes the height of the sine of just that frequency: noise and harmonics do not count. What
the cables, the scope and the generator do themselves is measured first and taken off; filter584-cable.json in the present folder has it, good for any
filter within FROM..TO on the same channel and cables. Where the filter lets less through a second time at 5 mV/div; then more points where it is steep.
"floor" is what the scope sees with the generator's output off: nothing below is the filter's. A signal past the filter, by air or along the cables'
shields, can be more than that: for deep filters try it with the filter's far side open.

Let the generator warm up for half an hour: its level rises by 0.5 dB, and that would count as the filter's.

DBM is the level, -14.5 if not given (0.12 V peak to peak); +7 at most. An amplifier's output has to stay under 2 dB more than that. The output is off at
the end. Needs lc584 init and the wave port free (stop the screen first)."""
import csv, json, math, os, re, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from racal3271 import Racal3271  # noqa: E402
from rfgen import dbm, generator, number, vpp  # noqa: E402
from sine584 import bench, db  # noqa: E402

POINTS, CABLE = 4000, 'filter584-cable.json'
FINE = 0.005                                    # V/div for what the filter holds back
COARSE, MORE, ROUNDS = 60, 14, 3                # points in all; added where it is steep, how often


def rate(hz):
    """ns a sample: a record has two periods at least"""
    return 0.5 if hz >= 1e6 else 10 if hz >= 5e4 else 100


def beside(hz):
    """not where the converters' own pattern or a harmonic folds back onto it: parts of the sample rate"""
    fs, width = 1e9 / rate(hz), 2e9 / rate(hz) / POINTS
    for n in (3, 4, 5, 6, 8):
        near = round(hz * n / fs) * fs / n
        if near and abs(hz - near) < width:
            return near + (width if hz >= near and near + width <= 2.4e9 else -width)
    return hz


class Path:
    """from the generator g to the scope b"""
    def __init__(self, b, g, level):
        self.b, self.g, self.level = b, g, level
        self.wide = round(vpp(level) / 6, 4)    # V/div: 6 divisions, 8 are on the screen

    def see(self, hz, v, level):
        """dB against the level"""
        self.b.timebase(rate(hz), POINTS)
        return db(self.b.height(hz, 3, fade=True) * v / vpp(level))

    def walk(self, freqs, v, level):
        """dB at each"""
        self.b.scale(v)
        r = []
        for k, hz in enumerate(freqs):
            self.g.sine(hz, level)
            if k == 0:
                self.g.on()
            r.append(self.see(hz, v, level))
        return r

    def floor(self, freqs):
        self.g.off()
        self.b.scale(FINE)
        return [self.see(hz, FINE, self.level) for hz in freqs]


def cable(p, lo, hi):
    freqs = [beside(f) for f in np.geomspace(lo, hi, COARSE)]
    small = round(dbm(5 * FINE), 1)
    wide, fine = p.walk(freqs, p.wide, p.level), p.walk(freqs, FINE, small)
    if max(wide) < -12:
        raise RuntimeError(f'next to nothing on channel {p.b.ch}: are the cables joined and on its BNC?')
    with open(CABLE, 'w') as f:
        json.dump({'channel': p.b.ch, 'level': p.level, 'freqs': freqs, 'wide': wide, 'fine': fine}, f)
    print(f'the cables and the scope, {freqs[0] / 1e6:g} to {freqs[-1] / 1e6:g} MHz: {max(wide):+.2f} to {min(wide):+.2f} dB at {p.wide * 1000:g} mV/div, '
          f'{max(fine):+.2f} to {min(fine):+.2f} dB at {FINE * 1000:g}; kept in {os.path.abspath(CABLE)}')


def measure(p, ref, lo, hi):
    """{Hz: dB}, the floor"""
    known = np.log(ref['freqs'])
    got = {}

    def off(kind, hz):
        return float(np.interp(math.log(hz), known, ref[kind]))

    def add(freqs):
        seen = dict(zip(freqs, p.walk(freqs, p.wide, p.level)))
        low = [f for f in freqs if vpp(p.level + seen[f]) < 6 * FINE]
        got.update({f: seen[f] - off('wide', f) for f in freqs})
        if low:
            got.update({f: x - off('fine', f) for f, x in zip(low, p.walk(low, FINE, p.level))})

    add(sorted({beside(f) for f in np.geomspace(lo, hi, COARSE)}))
    quiet = [beside(f) for f in np.geomspace(lo, hi, 5)]
    floor = max(x - off('fine', f) for f, x in zip(quiet, p.floor(quiet)))
    for _ in range(ROUNDS):
        f = sorted(got)
        g = [max(got[x], floor + 10) for x in f]
        steep = sorted(((abs(g1 - g0), f0, f1) for f0, f1, g0, g1 in zip(f, f[1:], g, g[1:])), reverse=True)
        ends = {g.index(max(g)), g.index(min(g))}                   # and around its highest and lowest
        pairs = [x[1:] for x in steep[:MORE] if x[0] > 1] + [(f[k], f[k + 1]) for e in ends for k in (e - 1, e) if 0 <= k < len(f) - 1]
        new = {beside(math.sqrt(f0 * f1)) for f0, f1 in pairs} - set(got)
        if new:
            add(sorted(new))
    return got, floor


def cross(f, g, start, step, level):
    """Hz where g first falls through level on the way from start; None: it does not"""
    k = start
    while 0 <= k + step < len(f):
        if g[k] >= level > g[k + step]:
            part = (g[k] - level) / (g[k] - g[k + step])
            return f[k] * (f[k + step] / f[k]) ** part
        k += step
    return None


def text(hz):
    return 'none here' if hz is None else f'{hz / 1e6:.4g} MHz' if hz >= 1e6 else f'{hz / 1e3:.4g} kHz'


def report(f, g, floor):
    """lines on what it is"""
    top = int(np.argmax(g))
    peak = g[top]
    left, right = g[0] > peak - 3, g[-1] > peak - 3
    low = int(np.argmin(g))
    kind = ('no filter within these' if min(g) > peak - 3 else 'band-stop') if left and right else \
        'low-pass' if left else 'high-pass' if right else 'band-pass'
    out = [f'{kind}: lets through {peak:+.2f} dB at best, at {text(f[top])}']
    if kind == 'band-stop':
        out.append(f'lowest {g[low]:.1f} dB at {text(f[low])}')
    start, sign = (low, -1) if kind == 'band-stop' else (top, 1)
    for d in (3, 20, 40, 60):
        if peak - d < floor + 3:
            break
        a, b = (cross(f, [sign * x for x in g], start, step, sign * (peak - d)) for step in (-1, 1))
        if a is None and b is None:
            break
        if kind == 'low-pass':
            out.append(f'-{d} dB at {text(b)}')
        elif kind == 'high-pass':
            out.append(f'-{d} dB at {text(a)}')
        else:
            out.append(f'-{d} dB at {text(a)} and {text(b)}' + (f', {text(b - a)} wide, middle {text(math.sqrt(a * b))}' if a and b else ''))
    out.append(f'floor {floor:.0f} dB')
    return out


def picture(name, f, g, floor, lines):
    import matplotlib
    matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    from matplotlib.ticker import FuncFormatter, LogLocator, NullFormatter
    ink, soft, line = '#0b0b0b', '#52514e', '#2a78d6'
    fig, ax = plt.subplots(figsize=(11, 6.2), dpi=110)
    x = np.array(f) / 1e6
    ax.plot(x, g, color=line, lw=2, solid_joinstyle='round')
    bottom = min(min(g), floor) - 5
    ax.axhspan(bottom, floor, color='#e9e8e4', lw=0)
    ax.text(0.01, floor - 0.6, "the scope's floor", transform=ax.get_yaxis_transform(), color=soft, va='top', fontsize=9)
    peak = max(g)
    ax.axhline(peak - 3, color=soft, lw=0.8, ls=(0, (4, 4)))
    ax.text(0.99, peak - 3.4, '-3 dB', transform=ax.get_yaxis_transform(), color=soft, ha='right', va='top', fontsize=9)
    if x[-1] > 8 * x[0]:
        ax.set_xscale('log')
        ax.xaxis.set_major_locator(LogLocator(subs=(1, 2, 5)))
        ax.xaxis.set_major_formatter(FuncFormatter(lambda v, _: f'{v:g}'))
        ax.xaxis.set_minor_formatter(NullFormatter())
    ax.set(xlim=(x[0], x[-1]), ylim=(bottom, max(peak + 5, 5)), xlabel='MHz', ylabel='dB against the cables alone')
    ax.grid(color='#e1e0d9', lw=0.8)
    ax.set_axisbelow(True)
    for s in ax.spines.values():
        s.set_visible(False)
    ax.tick_params(colors=soft, length=0)
    ax.set_title(os.path.basename(name), loc='left', color=ink, fontsize=14, pad=24)
    ax.text(0, 1.02, ';  '.join(lines[:2]), transform=ax.transAxes, color=soft, fontsize=10)
    fig.tight_layout()
    fig.savefig(name + '.png')


def main():
    a = sys.argv[1:]
    first = len(a) in (6, 7) and a[3] == 'cable'
    if not first and len(a) not in (4, 6) or a[1] not in ('1', '2', '3', '4') or a[3:] == ['cable'] or not re.fullmatch(r'[\w./ +-]+', a[3]):
        sys.exit(__doc__)
    ch, ref = int(a[1]), None
    if first:
        lo, hi, level = number(a[4]), number(a[5]), float(a[6]) if len(a) == 7 else -14.5
    else:
        if not os.path.exists(CABLE):
            sys.exit(f'no {CABLE} here: the cables first')
        with open(CABLE) as f:
            ref = json.load(f)
        if ref['channel'] != ch:
            sys.exit(f'the cables were measured on channel {ref["channel"]}')
        level, (lo, hi) = ref['level'], (number(a[4]), number(a[5])) if len(a) == 6 else (ref['freqs'][0], ref['freqs'][-1])
        if lo < ref['freqs'][0] * 0.98 or hi > ref['freqs'][-1] * 1.02:
            sys.exit(f'the cables were measured from {text(ref["freqs"][0])} to {text(ref["freqs"][-1])}')
    if not Racal3271.bottom <= lo < hi <= Racal3271.top or not -20 <= level <= Racal3271.limit:
        sys.exit(f'9 kHz to 2400 MHz, -20 to {Racal3271.limit:g} dBm')
    with bench(a[0], ch) as b, generator(a[2], level, ('racal',)) as g:
        p = Path(b, g, level)
        if first:
            cable(p, lo, hi)
        else:
            got, floor = measure(p, ref, lo, hi)
    if not first:
        f, r = zip(*sorted(got.items()))
        lines = report(f, r, floor)
        print('\n'.join(lines))
        with open(a[3] + '.csv', 'w', newline='') as o:
            csv.writer(o).writerows([('Hz', 'dB')] + [(f'{x:.0f}', f'{y:.2f}') for x, y in zip(f, r)])
        picture(a[3], f, r, floor, lines)
        print(f'{len(f)} points: {os.path.abspath(a[3])}.csv, .png')


if __name__ == '__main__':
    try:
        main()
    except (RuntimeError, ValueError) as e:
        sys.exit(f'filter584.py: {e}')
