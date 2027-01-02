#!/usr/bin/env python3
"""keying.py ask|fsk|psk [OPTION...]: the generator's own keying of a sine, for the normal screen and the FFT.
It goes there and back between two states without data and without pulse shaping: not for the scope's DEMODULATION.
ask: between the full height and a second one; fsk: between two frequencies; psk: between two phases."""
import sys
from modwave import options, parse, run, si, volts_div

p = options(__doc__, '1M', wave_options=False)
p.add_argument('kind', choices=('ask', 'fsk', 'psk'))
p.add_argument('--rate', type=float, default=10e3, metavar='HZ', help='so many times a second there and back, at most 1e6; default 10e3')
p.add_argument('--to', type=float, help='the other state. ask: its height in %% of the first, default 0; fsk: its frequency in Hz, default 1.5 times '
               'the carrier; psk: its phase in degrees, default 180')
a = parse(p)
if not 0.002 <= a.rate <= 1e6:
    p.error('--rate: 0.002 to 1e6 Hz')
if a.to is None:
    a.to = {'ask': 0, 'fsk': 1.5 * a.carrier, 'psk': 180}[a.kind]
lo, hi = {'ask': (0, 100), 'fsk': (1, 25e6), 'psk': (0, 360)}[a.kind]
if not lo <= a.to <= hi or a.carrier > 25e6:
    p.error(f'--to: {lo} to {hi:g}' if a.carrier <= 25e6 else '--carrier: at most 25M')
half = 0.5 / a.rate
text = (f'{a.kind.upper()}: a sine of {si(a.carrier)}Hz, '
        + {'ask': f'{a.to:g} % of its height', 'fsk': f'{si(a.to)}Hz', 'psk': f'turned by {a.to:g} degrees'}[a.kind]
        + f' every other {half * 1e6:g} us\non the scope: {volts_div(a.level)}, about {half * 1e6 / 2:.3g} us/div. '
        + {'ask': 'The height steps', 'fsk': 'FFT: a hump at each of the two frequencies', 'psk': 'The sine jumps'}[a.kind]
        + '.\nThe generator\'s rear connector Sync/Ext Mod/Trig/FSK gives a sync signal, for the scope\'s EXT if the picture does not stand still.')


def setup(g):
    g.sine(a.out, a.carrier, -a.level, a.level)
    g.key(a.out, a.kind.upper(), 2 * a.level * a.to / 100 if a.kind == 'ask' else a.to, a.rate)


sys.exit(run(a, text, setup))
