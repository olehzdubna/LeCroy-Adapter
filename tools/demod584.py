#!/usr/bin/env python3
"""demod584.py HOST CHANNEL GENERATOR [CASE...]: the demodulator (sw/math/demod.c, docs/23) with a modulated carrier from a Rigol DG800/DG900
(tools/dg900.py; GENERATOR as there), its output 1 by a plain cable on the channel's BNC, the channel at 1 Mohm. Half a minute.
The generator plays a wave of 16380 points at 60 MSa/s over and over: symbols of a fixed random series on root-raised-cosine pulses, on a carrier.
Records are taken as the screen takes them, dm_run() (built here with cc) demodulates them, and its symbols are compared with those sent.
Without CASE all of them: bpsk qpsk 8psk 16qam (10 MHz, 1 MBd), fast (QPSK), fast16 (16-QAM; both 15 MHz, 5 MBd), off (the carrier set
300 kHz wrong, the symbol rate 1 %), small (QPSK with a twentieth of the level).
The generator gives +-0.4 V, 4 divisions at 200 mV/div, and is off at the end. Needs lc584 init and the wave port free (stop the screen first)."""
import ctypes as C, math, os, socket, statistics as st, subprocess, sys, tempfile, time
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from bbbcmd import Adapter  # noqa: E402
from dg900 import Generator  # noqa: E402
from wavecat import frame, PORT, REQ_FORCE  # noqa: E402

RATE, POINTS = 60e6, 16380                      # the generator's
AMP = 0.4                                       # V
NAMES = ('BPSK', 'QPSK', '8PSK', '16-QAM')      # enum dm_mod
TURNS = (2, 4, 8, 4)                            # the constellation looks the same after so many parts of a turn
# modulation, carrier, symbol rate, roll-off, the generator's way from point to point (s), what the decoder is told: carrier, symbol rate; level (V)
# 9.09 ns takes out what the generator makes at 110 MHz, 14.8 ns at 135 MHz: at 50 MS/s that folds onto the signal
CASES = {
    'bpsk': (0, 10e6, 1e6, 0.35, 9.09e-9, 10e6, 1e6, AMP),
    'qpsk': (1, 10e6, 1e6, 0.35, 9.09e-9, 10e6, 1e6, AMP),
    '8psk': (2, 10e6, 1e6, 0.35, 9.09e-9, 10e6, 1e6, AMP),
    '16qam': (3, 10e6, 1e6, 0.35, 9.09e-9, 10e6, 1e6, AMP),
    'fast': (1, 15e6, 5e6, 0.25, 14.8e-9, 15e6, 5e6, AMP),
    'fast16': (3, 15e6, 5e6, 0.25, 14.8e-9, 15e6, 5e6, AMP),
    'off': (1, 10e6, 1e6, 0.35, 9.09e-9, 10.3e6, 1.01e6, AMP),
    'small': (1, 10e6, 1e6, 0.35, 9.09e-9, 10e6, 1e6, AMP / 20),
}
LIMIT = {'small': 15.0}                         # EVM, %
SYMBOLS_MAX = 8192


class Setup(C.Structure):
    _fields_ = [('mod', C.c_int), ('fc_hz', C.c_double), ('rs_hz', C.c_double), ('alpha', C.c_double), ('auto_fc', C.c_bool), ('auto_rs', C.c_bool)]


class Result(C.Structure):
    _fields_ = [('n', C.c_uint), ('i', C.c_float * SYMBOLS_MAX), ('q', C.c_float * SYMBOLS_MAX), ('fc_hz', C.c_double), ('rs_hz', C.c_double),
                ('sps', C.c_double), ('level_v', C.c_double), ('evm_rms', C.c_double), ('evm_peak', C.c_double), ('mer_db', C.c_double),
                ('mag_err', C.c_double), ('phase_err_deg', C.c_double), ('origin_db', C.c_double), ('err', C.c_char_p)]


class Demodulator:
    def __init__(self):
        with tempfile.TemporaryDirectory() as d:
            src = [os.path.join(HERE, '..', 'sw', 'math', x) for x in ('demod.c', 'fft.c')]
            subprocess.run(['cc', '-std=gnu11', '-O2', '-shared', '-fPIC', '-o', d + '/dm.so', *src, '-lm'], check=True)
            self.lib = C.CDLL(d + '/dm.so')
        self.lib.dm_new.restype = C.c_void_p
        self.lib.dm_period.restype = C.c_double
        self.lib.dm_period.argtypes = [C.POINTER(Setup), C.c_double]
        self.lib.dm_record.argtypes = [C.POINTER(Setup), C.c_double, C.c_uint]
        self.lib.dm_run.argtypes = [C.c_void_p, C.POINTER(Setup), C.POINTER(C.c_float), C.c_uint, C.c_double, C.POINTER(Result)]
        self.st = self.lib.dm_new()
        self.res = Result()

    def record(self, setup):
        """the sample period, s, and the points the screen would take"""
        p = self.lib.dm_period(setup, 0.5e-9)
        return p, self.lib.dm_record(setup, p, 65535)

    def run(self, setup, volts, period):
        x = np.asarray(volts, np.float32)
        self.lib.dm_run(self.st, setup, x.ctypes.data_as(C.POINTER(C.c_float)), len(x), 1 / period, self.res)
        return self.res, np.array(self.res.i[:self.res.n]) + 1j * np.array(self.res.q[:self.res.n])


def ideal(mod):
    """the points of the constellation, rms 1"""
    if mod == 3:
        return np.array([(2 * (k & 3) - 3 + 1j * (2 * (k >> 2) - 3)) / math.sqrt(10) for k in range(16)])
    n = (2, 4, 8)[mod]
    return np.exp(2j * np.pi * (np.arange(n) / n + (0.125 if n == 4 else 0)))


def wave(mod, fc, rs, alpha, edge):
    """one period: the points, 0 to 1, and the symbols in it"""
    n, cycles = POINTS * rs / RATE, POINTS * fc / RATE
    if n % 1 or cycles % 1:
        raise ValueError('the wave must hold whole symbols and cycles')
    n = int(n)
    sent = ideal(mod)[np.random.default_rng(584).integers(len(ideal(mod)), size=n)]
    f = np.fft.fftfreq(POINTS, 1 / RATE)        # the pulse made as a spectrum: it goes round without a seam
    a = np.abs(f) / rs
    rrc = np.where(a <= (1 - alpha) / 2, 1.0, np.where(a >= (1 + alpha) / 2, 0.0,
                   np.sqrt(np.maximum(0.5 + 0.5 * np.cos(np.pi / alpha * (a - (1 - alpha) / 2)), 0))))
    base = np.fft.ifft(np.fft.fft(sent)[np.arange(POINTS) % n] * rrc)
    x = np.real(base * np.exp(2j * np.pi * cycles * np.arange(POINTS) / POINTS))
    # what the generator takes off towards higher frequencies, holding each point and going to the next in a straight line
    f = np.fft.rfftfreq(POINTS, 1 / RATE)
    x = np.fft.irfft(np.fft.rfft(x) / np.where(np.abs(f - fc) < rs, np.sinc(f / RATE) * np.sinc(f * edge), 1), POINTS)
    return (x / np.max(np.abs(x)) + 1) / 2, sent


def errors(got, sent, mod):
    """how many of the symbols are not those sent, where they belong and how far the whole is turned being found first"""
    k, n = len(sent), len(got)
    fold = np.zeros(k, complex)
    np.add.at(fold, np.arange(n) % k, got)
    c = np.fft.ifft(np.fft.fft(fold).conj() * np.fft.fft(sent)).conj()    # for each place: the sum of got x conj(sent)
    at = int(np.argmax(np.abs(c)))
    turn = np.exp(-2j * np.pi / TURNS[mod] * round(np.angle(c[at]) / (2 * np.pi / TURNS[mod])))
    p = ideal(mod)
    return int(np.sum(np.abs(p[np.argmin(np.abs(got[:, None] * turn - p[None, :]), 1)] - sent[(np.arange(n) + at) % k]) > 1e-6))


def judge(name, results):
    """prints a case's records; whether they are good. results: (Result's values, wrong symbols) of each"""
    mod, fc, rs, *_ = CASES[name]
    if any(r['n'] == 0 for r, _ in results):
        print(f'  {name:7} no symbols: {[r["err"] for r, _ in results]}  <-- BAD', flush=True)
        return False
    evm, wrong = max(r['evm_rms'] for r, _ in results), sum(w for _, w in results)
    ppm = [(r['fc_hz'] / fc - 1) * 1e6 for r, _ in results], [(r['rs_hz'] / rs - 1) * 1e6 for r, _ in results]
    good = wrong == 0 and evm < LIMIT.get(name, 3.0) and max(map(abs, ppm[0])) < 20 and max(map(abs, ppm[1])) < 100
    print(f'  {name:7} {NAMES[mod]:6} {fc / 1e6:g} MHz, {rs / 1e6:g} MBd: {wrong} of {sum(r["n"] for r, _ in results)} symbols wrong, EVM '
          f'{st.mean(r["evm_rms"] for r, _ in results):.2f} % (peak {max(r["evm_peak"] for r, _ in results):.1f}), MER {st.mean(r["mer_db"] for r, _ in results):.1f} dB, '
          f'phase {st.mean(r["phase_err_deg"] for r, _ in results):.2f} deg, carrier {st.mean(ppm[0]):+.1f} ppm, symbol rate {st.mean(ppm[1]):+.0f} ppm, '
          f'{st.mean(r["level_v"] for r, _ in results) * 1e3:.0f} mV rms{"" if good else "  <-- BAD"}', flush=True)
    return good


def values(r):
    return {k: getattr(r, k) for k in ('n', 'fc_hz', 'rs_hz', 'level_v', 'evm_rms', 'evm_peak', 'mer_db', 'phase_err_deg', 'origin_db', 'err')}


def main():
    names = sys.argv[4:] or list(CASES)
    if len(sys.argv) < 4 or sys.argv[2] not in ('1', '2', '3', '4') or set(names) - set(CASES):
        sys.exit(__doc__)
    ch, mask, bad, playing = int(sys.argv[2]), 1 << (int(sys.argv[2]) - 1), 0, None
    dm = Demodulator()
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s, Generator(sys.argv[3], limit=AMP) as g:
        def cmd(line):
            return a.cmd(line, check=True)[1].strip()
        try:
            cmd('seq584 off')
            cmd(f'vert {ch} 200m dc 0 full')
            for name in names:
                mod, fc, rs, alpha, edge, fc_set, rs_set, amp = CASES[name]
                if playing != (mod, fc, rs, alpha, edge, amp):
                    points, sent = wave(mod, fc, rs, alpha, edge)
                    g.off()
                    g.points(1, points.tolist(), RATE, -amp, amp, edge)
                    g.on(1)
                    if g.ask(':OUTP2?') != 'OFF':
                        raise RuntimeError('output 2 is on too')
                    time.sleep(0.5)
                    playing = mod, fc, rs, alpha, edge, amp
                setup = Setup(mod, fc_set, rs_set, alpha, True, True)
                period, n = dm.record(setup)
                cmd(f'tb584 {period * 1e9:g} {n}')
                frame(s, n, mask, 100, REQ_FORCE)       # the first after the change
                results = []
                for _ in range(3):
                    h = frame(s, n, mask, 100, REQ_FORCE)
                    if h['points'] != n or abs(h['sample_ns'] * h['decim'] / period / 1e9 - 1) > 1e-6:
                        raise RuntimeError(f'asked for {n} points, {period * 1e9:g} ns: {h["points"]}, {h["sample_ns"]:g} ns x {h["decim"]}')
                    d = np.array(h['data'][ch], np.float32)
                    r, got = dm.run(setup, d / 32 * 0.2, period)
                    results.append((values(r), errors(got, sent, mod) if len(got) else 0))
                bad += not judge(name, results)
                if np.max(np.abs(d)) >= 127:
                    print('  the samples are at the end of their range')
        finally:
            g.off()
            print('end:', cmd('tb584 10 1072').splitlines()[0], '| both outputs off')
    print(f'{bad} bad')
    return bad != 0


if __name__ == '__main__':
    sys.exit(main())
