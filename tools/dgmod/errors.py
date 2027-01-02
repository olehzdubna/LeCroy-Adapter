#!/usr/bin/env python3
"""errors.py [OPTION...]: a modulated carrier with errors of a known size, to check the scope's EVM, MER, phase error and origin offset.
From a Rigol DG800/DG900 on this computer's USB. It says what the scope should show. Without an error option: noise for an MER of 20 dB."""
import math
import numpy as np
from modwave import NAMES, options, parse, play, received

p = options(__doc__)
p.add_argument('--mod', default='qpsk', choices=('bpsk', 'qpsk', '8psk', '16qam'), help='default qpsk')
p.add_argument('--mer', type=float, metavar='DB', help='noise: the symbols\' power over its, 10 to 40 dB')
p.add_argument('--leak', type=float, metavar='DB', help='carrier that leaks through, shifts all points: against the symbols\' rms, -40 to -10 dB')
p.add_argument('--gain', type=float, default=0, metavar='%', help='I higher than Q, up to 30 %%')
p.add_argument('--skew', type=float, default=0, metavar='DEG', help='I and Q not at 90 degrees but so many off, up to 15')
a = parse(p)
if a.mer is None and a.leak is None and not a.gain and not a.skew:
    a.mer = 20.0
for name, x, lo, hi in (('mer', a.mer, 10, 40), ('leak', a.leak, -40, -10), ('gain', a.gain, 0, 30), ('skew', a.skew, -15, 15)):
    if x is not None and not lo <= x <= hi:
        p.error(f'--{name}: {lo} to {hi}')
mod = ('bpsk', 'qpsk', '8psk', '16qam').index(a.mod)
said = []


def spoil(base, sent):
    n, rate = len(sent), a.symbols * len(base) / len(sent)
    def symbols(x):
        return received(x, n, a.symbols, a.rolloff, rate)
    unit = np.mean(np.abs(symbols(base)) ** 2) ** 0.5           # the symbols' rms; sent has nearly 1, by chance not quite
    i, q = base.real * (1 + a.gain / 200), base.imag * (1 - a.gain / 200)
    t = math.radians(a.skew / 2)
    x = i * math.cos(t) + q * math.sin(t) + 1j * (q * math.cos(t) + i * math.sin(t))
    if a.leak is not None:
        x = x + unit * 10 ** (a.leak / 20) * np.exp(0.6j)
    if a.mer is not None:
        r = np.random.default_rng(1)
        noise = r.standard_normal(len(x)) + 1j * r.standard_normal(len(x))
        f = np.fft.fftfreq(len(x), 1 / rate)
        noise = np.fft.ifft(np.where(np.abs(f) < a.symbols, np.fft.fft(noise), 0))      # as wide as the scope's filter needs it
        x = x + noise * unit * 10 ** (-a.mer / 20) / np.mean(np.abs(symbols(noise)) ** 2) ** 0.5
    # the readouts as sw/math/demod.c has them
    got = symbols(x)
    got = got * np.vdot(got, sent) / np.vdot(got, got).real
    err, rms = got - sent, np.mean(np.abs(sent) ** 2) ** 0.5
    evm = np.mean(np.abs(err) ** 2) ** 0.5 / rms
    phase = np.degrees(np.mean(np.angle(got * sent.conj()) ** 2) ** 0.5)
    said.append(f'\nit should show: EVM {100 * evm:.1f} %, MER {-20 * math.log10(evm):.1f} dB, phase error {phase:.1f} deg'
                + (f', origin {20 * math.log10(abs(np.mean(err)) / rms):.0f} dB' if a.leak is not None else '')
                + '; its own 1 to 2 % of EVM come on top, as the root of the sum of the squares')
    return x


play(a, mod, spoil, lambda: said[0])                            # known once the wave is made
