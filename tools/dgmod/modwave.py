"""What the scripts here have in common: digitally modulated carriers as waves for a Rigol DG800/DG900, and playing them (docs/23 §6).

A wave is up to 16384 points, played over and over: a whole number of symbols and of carrier cycles, so it has no seam. The symbols are a
fixed random series on root-raised-cosine pulses. tools/demod584.py compares what the scope decodes with the same series."""
import argparse, math, os, signal, sys, threading, time
from fractions import Fraction
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from dg900 import Generator  # noqa: E402

RATE_MAX, POINTS_MAX = 60_000_000, 16384                # the generator's, loaded points
EDGE_MIN = 8e-9                                         # s from point to point; at most 0.8 of a point
NAMES = ('BPSK', 'QPSK', '8PSK', '16-QAM')              # enum dm_mod of sw/math/demod.h, what the scope decodes
ROLLOFFS = (0.20, 0.22, 0.25, 0.30, 0.35, 0.40, 0.50)   # what its menu has


def ideal(mod):
    """the points of the constellation, rms 1"""
    if mod == 3:
        return np.array([(2 * (k & 3) - 3 + 1j * (2 * (k >> 2) - 3)) / math.sqrt(10) for k in range(16)])
    n = (2, 4, 8)[mod]
    return np.exp(2j * np.pi * (np.arange(n) / n + (0.125 if n == 4 else 0)))


def pulse(f, rs, alpha):
    """the spectrum of a root-raised-cosine pulse at f"""
    a = np.abs(f) / rs
    return np.where(a <= (1 - alpha) / 2, 1.0, np.where(a >= (1 + alpha) / 2, 0.0,
                    np.sqrt(np.maximum(0.5 + 0.5 * np.cos(np.pi / alpha * (a - (1 - alpha) / 2)), 0))))


def received(base, n, rs, alpha, rate):
    """the n symbols a perfect receiver gets from one period of the baseband"""
    f = np.fft.fftfreq(len(base), 1 / rate)
    s = np.zeros(n, complex)
    np.add.at(s, np.rint(f * len(base) / rate).astype(int) % n, np.fft.fft(base) * pulse(f, rs, alpha))
    return np.fft.ifft(s) * n / len(base)


def wave(mod, fc, rs, alpha, edge, points=16380, rate=RATE_MAX, spoil=None):
    """one period: the points, 0 to 1, and the symbols in it. spoil(baseband, symbols) gives the baseband with errors"""
    n, cycles = points * rs / rate, points * fc / rate
    if n % 1 or cycles % 1:
        raise ValueError('the wave must hold whole symbols and cycles')
    n = int(n)
    sent = ideal(mod)[np.random.default_rng(584).integers(len(ideal(mod)), size=n)]
    f = np.fft.fftfreq(points, 1 / rate)                # the pulse made as a spectrum: it goes round without a seam
    base = np.fft.ifft(np.fft.fft(sent)[np.rint(f * points / rate).astype(int) % n] * pulse(f, rs, alpha))
    if spoil:
        base = spoil(base, sent)
    x = np.real(base * np.exp(2j * np.pi * cycles * np.arange(points) / points))
    # what the generator takes off towards higher frequencies, holding each point and going to the next in a straight line
    f = np.fft.rfftfreq(points, 1 / rate)
    x = np.fft.irfft(np.fft.rfft(x) / np.where(np.abs(f - fc) < rs, np.sinc(f / rate) * np.sinc(f * edge), 1), points)
    return (x / np.max(np.abs(x)) + 1) / 2, sent


def scope_rate(fc, rs, alpha):
    """the samples/s the scope takes of such a signal: dm_period() of sw/math/demod.c"""
    b = (1 + alpha) * rs
    need = max(2.5 * (fc + b / 2), 2 * fc + 2.5 * b, 8 * rs)
    return next(x * 10 ** d for d in range(2, 10) for x in (2, 5, 10) if x * 10 ** d >= need * (1 - 1e-9))


def plan(fc, rs, alpha):
    """points, points/s and the time from point to point (s) for a wave. What the generator also makes, around the multiples of its point
    rate, folds down in the scope: these keep it off the signal, the rest (of the signal's height) comes as the fourth number"""
    fs, b, best = scope_rate(fc, rs, alpha), (1 + alpha) * rs, None
    if rs <= 0 or fc < b:
        raise ValueError('the carrier must be above the width of the signal, symbol rate x (1 + roll-off)')
    for k in (1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 24, 30, 40, 50, 60, 100, 120, 200, 300, 600, 1000):
        rate = RATE_MAX // k
        if fc + b / 2 > 0.4 * rate:
            break
        step = math.lcm(Fraction(rs, rate).denominator, Fraction(fc, rate).denominator)
        points = POINTS_MAX // step * step
        if points < POINTS_MAX // 2:
            continue
        m = np.arange(1, 400_000_000 // rate + 2) * rate
        image = np.concatenate([m - fc, m + fc])
        image = image[np.abs(np.abs(image - fs * np.rint(image / fs)) - fc) < b]
        edge = np.linspace(EDGE_MIN, 0.8 / rate, 200)[:, None]
        rest = np.sqrt(np.sum((np.sinc(image / rate) * np.sinc(image * edge)) ** 2, 1)) / np.abs(np.sinc(fc / rate) * np.sinc(fc * edge[:, 0]))
        i = int(np.argmin(rest))
        rank = -min(points * rs // rate, 128), max(rest[i], 0.003), k       # enough different symbols, then clean, then many points
        if best is None or rank < best[0]:
            best = rank, (points, rate, float(edge[i, 0]), float(rest[i]))
    if best is None:
        raise ValueError('no wave for that: the carrier and half the width of the signal at most 24 MHz, and rounder numbers')
    return best[1]


def number(text):
    """10M, 1.5k, 2e6"""
    x = Fraction(text[:-1]) * {'k': 1000, 'M': 1000000}[text[-1]] if text[-1:] in ('k', 'M') else Fraction(text)
    if x <= 0 or x.denominator != 1:
        raise argparse.ArgumentTypeError('whole Hz, above 0')
    return int(x)


def si(x):
    return f'{x / 1e6:.10g} M' if x >= 1e6 else f'{x / 1e3:.10g} k' if x >= 1e3 else f'{x:.10g} '


def options(doc, carrier='10M', wave_options=True):
    """the options all the scripts have"""
    name = os.path.basename(sys.argv[0])
    p = argparse.ArgumentParser(prog=name, description=doc.split(':', 1)[1].strip(), formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--carrier', type=number, default=carrier, metavar='HZ', help=f'default {carrier}; 10M, 455k ...')
    if wave_options:
        p.add_argument('--symbols', type=number, default='1M', metavar='BD', help='symbols a second, default 1M')
        p.add_argument('--rolloff', type=float, default=0.35, choices=ROLLOFFS, metavar='A', help='of the pulses, as in the scope\'s menu: '
                       + ', '.join(f'{x:.2f}' for x in ROLLOFFS) + '; default 0.35')
    p.add_argument('--level', type=float, default=0.4, metavar='V', help='the peak, +-V into 1 Mohm, half of it into 50 ohm; default 0.4, at most 2.5')
    p.add_argument('--out', type=int, default=1, choices=(1, 2), help='the generator\'s output, default 1')
    p.add_argument('--time', type=float, metavar='S', help='switch off after so many seconds; else at Ctrl-C')
    p.add_argument('--dev', default='/dev/usbtmc0', help='default /dev/usbtmc0')
    p.add_argument('--show', action='store_true', help='only say what it would play; the generator is not touched')
    return p


def parse(p):
    a = p.parse_args()
    if not 0.01 <= a.level <= 2.5:
        p.error('--level: 0.01 to 2.5 V')
    return a


def volts_div(level):
    """the scope's V/div for +-level: up to 6 of the 8 divisions"""
    v = next(x for x in (0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1) if 2 * level <= 6 * x)
    return f'{v * 1e3:g} mV/div' if v < 1 else f'{v:g} V/div'


def run(a, text, setup):
    """says text, lets setup(generator) set the output and has it on until Ctrl-C or for --time. It goes off also when the terminal closes"""
    print(text, flush=True)
    if a.show:
        return
    if not os.path.exists(a.dev):
        sys.exit(f'{a.dev} is not there: is the generator on and its USB cable in?')
    if not os.access(a.dev, os.R_OK | os.W_OK):
        sys.exit(f'{a.dev}: no permission, it needs a udev rule (vendor 1ab1, group plugdev)')
    stop = threading.Event()
    for s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(s, lambda *_: stop.set())
    try:
        g = Generator(':' + a.dev, limit=a.level)
        busy = [x for x in (1, 2) if g.ask(f':OUTP{x}?') != 'OFF']
        if busy:
            does = g.ask(f':SOUR{busy[0]}:APPL?').strip('"')
            g.p.stdin.close()
            g.p.wait(10)
            sys.exit(f'output {busy[0]} is on, with {does}. This would end it: switch it off first, at the generator or with\n'
                     f'python3 ../dg900.py :{a.dev} off')
        with g:
            setup(g)
            if not stop.is_set():
                g.on(a.out)
                time.sleep(0.5)
                g.let_go()
                time.sleep(0.5)
                if g.ask(f':OUTP{a.out}?') != 'ON':     # only now it is sure
                    raise RuntimeError(f'output {a.out} did not stay on')
                g.let_go()
                print(f'{g.name}: output {a.out} is ON, +-{a.level:g} V. ' + (f'{a.time:g} s ...' if a.time else 'Ctrl-C switches it off.')
                      + ' Its front panel and USB are free meanwhile.', flush=True)
                stop.wait(a.time)
    except (RuntimeError, ValueError, OSError) as e:
        sys.exit(f'{e}')
    print('both outputs off')


def play(a, mod, spoil=None, more=None):
    """plays modulation mod (of NAMES); more() gives what else to say, when the wave is made"""
    try:
        points, rate, edge, rest = plan(a.carrier, a.symbols, a.rolloff)
    except ValueError as e:
        sys.exit(f'{e}')
    data, sent = wave(mod, a.carrier, a.symbols, a.rolloff, edge, points, rate, spoil)
    text = (f'{NAMES[mod]}: carrier {si(a.carrier)}Hz, {si(a.symbols)}Bd, roll-off {a.rolloff:.2f}; {len(sent)} symbols over and over, '
            f'{points} points at {si(rate)}Sa/s\n'
            f'on the scope: {volts_div(a.level)}; MATH SETUP, DEMODULATION (menu button 5): On, the channel, {NAMES[mod]}, '
            f'roll-off {a.rolloff:.2f}, find carrier On, carrier {si(a.carrier)}Hz, symbol rate {si(a.symbols)}Bd')
    if rest > 0.02:
        text += f'\nwhat the generator also makes folds onto this carrier: it can add up to {100 * rest:.0f} % of EVM'
    run(a, text + (more() if more else ''), lambda g: g.points(a.out, data.tolist(), rate, -a.level, a.level, edge))
