#!/usr/bin/env python3
"""ilvcal584.py HOST [--save]: gain, offset and sampling time of the LC584's 16 ADCs where several take one signal
(Channel Use, 2 GS/s on four channels), measured with the internal calibration signal and written with `ilv584`.

Signal: the DDS at 30.65 MHz, 261 x 125 ps, so every point of it falls on every ADC, through the front ends in the
calibration position; nothing at the inputs. Per ADC the line's phase gives the sampling time, its size the gain, and
the mean the offset (docs/12 §11.12). Each set starts from zero, is corrected by what is measured, and measured again.
Sets 1, 1f, 1ff: input 1 on all digitizers. Sets 2, 2f: input 2 on digitizers 1 + 2 (with 3) and on 3 + 4 (with 1), so
that both pairs get the same level; the time inside each pair (the signal reaches input 2, 3, 4 about 0.4, 0.8, 1.2 ns
after input 1, so it cannot tell the time between pairs). Set 4f: inside each digitizer. Sets 1 and 2 keep the nominal
delays: at up to 2 GS/s the ADCs' times have a pattern of the clock, 50 to 100 ps, that moves by two ADCs from one
acquisition to the next. `ref` is what the digitizers differ by with their own trims. --save keeps the result (cal save).
Needs lc584 init and the wave port free (stop the screen first). Ends with the front ends and the CAL output as usual."""
import os, re, socket, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bbbcmd import Adapter  # noqa: E402
from wavecat import frame, PORT  # noqa: E402

F = 125e6 * 0x3ec62159 / 2**32                  # as loaded by lc584 cal 30651341
CODES = [0, 30, 60, 90, 114, 137, 160, 190, 222, 255]
PS = [-112, -101, -66, 0, 56, 111, 164, 222, 274, 305]
RATE = {'4f': 0.5, '2': 0.5, '2f': 0.25, '1': 0.5, '1f': 0.25, '1ff': 0.125}    # ns per sample
START = {'2f': [[117, 110, 116, 108], [131, 113, 128, 110], [104, 85, 103, 87], [126, 101, 122, 102]],
         '1f': [[93, 75, 92, 74], [103, 78, 104, 75], [103, 81, 105, 85], [93, 80, 91, 81]],
         '1ff': [[62, 49, 61, 45], [77, 56, 74, 49], [104, 85, 103, 87], [126, 101, 122, 102]]}
ORDER = {4: [1, 3, 0, 2]}


class Set:
    def __init__(self, name):
        self.name = name
        self.gain, self.off = np.zeros((4, 4)), np.zeros((4, 4))
        self.delay = np.array(START.get(name, [[90] * 4] * 4), float)

    def send(self, a):
        for d in range(4):
            v = [*self.gain[d], *self.off[d], *self.delay[d]]
            a.cmd(f'ilv584 {self.name} {d + 1} ' + ' '.join(str(round(x)) for x in v), check=True)

    def late(self, ps):
        """every ADC later by ps (4 x 4), along the DACs' mean curve"""
        self.delay = np.clip(np.interp(np.interp(self.delay, CODES, PS) + ps, PS, CODES), 0, 255)


def measure(a, s, name, inputs, ch, frames):
    """{(input, digitizer): (time ps, amplitude, mean) of its ADCs a..d}; ch: the inputs read, in one record"""
    ns = RATE[name]
    pts = 65520 if len(ch) == 1 else 4096
    a.cmd(f'tb584 {ns} {pts} exact 0 {inputs}', check=True)
    skip = int(re.search(r'skip (\d+)', a.cmd(f'lc584 acq {pts}', check=True)[1]).group(1))
    c = {4: 1, 2: 2, 1: 4}[len(inputs)]
    w = 2 * np.pi * F * ns * 1e-9
    acc = {}
    for _ in range(frames):
        h = frame(s, pts, sum(1 << (k - 1) for k in ch), 200, 2)
        if h['status'] & 0xc or len(h['data']) != len(ch):
            raise SystemExit(f'{name} {inputs}: status {h["status"]:#x}, channels {sorted(h["data"])}')
        base = None
        for k in ch:
            x, i = np.array(h['data'][k], float), np.arange(pts)
            if np.abs(x).max() > 125:
                raise SystemExit(f'input {k} is off the ADC range')
            dig = {1: [[0, 2, 1, 3][k - 1]], 2: [1, 0] if k == int(inputs[0]) else [3, 2], 4: ORDER[4]}[c]
            for t in range(c):
                for q in range(4):
                    j = i[(i % c == t) & ((skip + i // c) % 4 == q)]
                    win = np.hanning(len(j))
                    mean = (x[j] * win).sum() / win.sum()
                    z = ((x[j] - mean) * win * np.exp(-1j * w * j)).sum() * 2 / win.sum()
                    if base is None:
                        base = z / abs(z)       # the signal is not in step with the records
                    acc.setdefault((k, dig[t]), [[] for _ in range(4)])[q].append((z / base, mean))
    out = {}
    for key, adcs in acc.items():
        z = np.array([np.mean([v[0] for v in q]) for q in adcs])
        out[key] = (np.angle(z) / (2 * np.pi * F) * 1e12, np.abs(z), np.array([np.mean([v[1] for v in q]) for q in adcs]))
    return out


def centre(a, s):
    """the offset DACs, so that the signal lies about the middle: code up, trace down by 0.0976 counts (docs/12 §11.4)"""
    code = [0x14e5, 0x10ae, 0x136f, 0x1604]             # with the gain DACs at 0x1000 (docs/12 §11.11)
    for k in range(4):
        a.cmd(f'lc584 gain {k} 1000', check=True)
    a.cmd('tb584 10 4096 exact', check=True)
    for _ in range(8):
        for k in range(4):
            a.cmd(f'lc584 offset {k} {code[k]:x}', check=True)
        h = frame(s, 4096, 0xf, 200, 2)
        mid = [(max(h['data'][k]) + min(h['data'][k])) / 2 for k in range(1, 5)]
        if max(map(abs, mid)) < 3:
            break
        code = [int(min(max(c + m / 0.0976, 0), 0x3ffe)) for c, m in zip(code, mid)]
    print('signal:', ', '.join(f'{k}: {min(h["data"][k])}..{max(h["data"][k])}' for k in range(1, 5)))


def table(m):
    """the 4 x 4 of a measurement with every digitizer in it once"""
    t, g, o = np.zeros((4, 4)), np.zeros((4, 4)), np.zeros((4, 4))
    for (_, d), (x, y, z) in m.items():
        t[d], g[d], o[d] = x, y, z
    return t, g, o


def main():
    save = '--save' in sys.argv
    with Adapter(sys.argv[1]) as a, socket.create_connection((sys.argv[1], PORT), timeout=30) as s:
        fe = {}
        for d in a.cmd('lc584 fe', check=True)[1].splitlines():
            m = re.match(r'front end (\d).*: ([0-9a-f]{6})', d)
            if m:
                fe[int(m.group(1))] = m.group(2)
        old = a.cmd('ilv584', check=True)[1]
        done = False
        try:
            a.cmd('lc584 cal 30651341', check=True)
            for k in range(4):
                a.cmd(f'lc584 fe {k} cal', check=True)
            centre(a, s)
            for d in range(4):
                a.cmd(f'ilv584 ref {d + 1} 0 0', check=True)

            def one(name, st, n=8):
                """time, amplitude and mean, 4 x 4 digitizer x ADC, of one signal; and what they should be"""
                st.send(a)
                if name[0] == '1':
                    t, g, o = table(measure(a, s, name, '1', [1], n))
                    return t - t.mean(), g, o
                if name[0] == '2':
                    lo, hi = measure(a, s, name, '23', [2], n), measure(a, s, name, '12', [2], n)
                    t, g, o = table({**lo, **hi})
                    for p in (slice(0, 2), slice(2, 4)):
                        t[p] -= t[p].mean()
                    return t, g, o
                m = {}
                for k in range(1, 5):
                    m.update(measure(a, s, name, '1234', [k], n // 2))
                t, g, o = table(m)
                return t - t.mean(1, keepdims=True), g, o

            # what a step of the trims does: 40 on every ADC of digitizer 1
            st = Set('1')
            t, g0, o0 = one('1', st)
            ref_o, ref_g = o0.mean(1) - o0[0].mean(), g0.mean(1) / g0[0].mean() - 1
            st.gain[0] += 40
            _, g, _ = one('1', st)
            st.gain[0] -= 40
            st.off[0] += 40
            _, _, o = one('1', st)
            sg, so = ((g[0] / g0[0]).mean() - 1) / 40, (o[0] - o0[0]).mean() / 40
            print(f'a gain step {sg * 100:.4f} %, an offset step {so:.4f} counts')
            if not (1e-4 < abs(sg) < 1e-3 and 0.02 < abs(so) < 0.15):
                raise SystemExit('not the trim steps known from docs/12 §11.4: stopped')
            sets = {}
            for name in RATE:
                st = sets[name] = Set(name)
                for turn in range(4):
                    t, g, o = one(name, st, 8 if turn < 3 else 16)
                    if turn == 0:
                        gt, ot = (g.mean(1, keepdims=True), o.mean(1, keepdims=True)) if name == '4f' else \
                            (g[0].mean(), o[0].mean())
                    e = g / gt - 1, o - ot
                    print(f'{name:3} {turn}: time {t.std():5.1f} ps rms, {abs(t).max():5.1f} at most; gain '
                          f'{e[0].std() * 100:.2f} %; offset {e[1].std():.2f} counts rms, {abs(e[1]).max():.2f} at most',
                          flush=True)
                    if turn < 3:
                        if name not in ('1', '2'):
                            st.late(-t)
                        st.gain -= e[0] / sg
                        # the gain works about the middle of the ADC: its change moves the mean with it
                        st.off -= (e[1] - e[0] * ot) / so
            for d in range(4):
                a.cmd(f'ilv584 ref {d + 1} {round(ref_g[d] / sg)} {round(ref_o[d] / so)}', check=True)
            print(a.cmd('ilv584', check=True)[1].strip())
            done = True
            if save:
                print(a.cmd('cal save', check=True)[1].strip())
        finally:
            if not done:                    # back to what there was
                for ln in old.splitlines():
                    m = re.match(r'(\S+)\s+(\d): gain (.*?)\s+offset (.*?)\s+delay (.*)', ln)
                    r = re.match(r'ref (\d): gain (\S+) offset (\S+)', ln)
                    if m:
                        a.cmd('ilv584 ' + ' '.join(m.groups()))
                    elif r:
                        a.cmd('ilv584 ref ' + ' '.join(r.groups()))
            for k, w in fe.items():
                a.cmd(f'lc584 fe {k} {w}')
            for k in range(1, 5):           # the offset DACs: any calibrated setting
                a.cmd(f'vert {k} 500m dc 0 full')
            a.cmd('lc584 cal off')              # left on it reaches every input, in the normal position too
            a.cmd('calbnc default')
            a.cmd('tb584 10 1072')


if __name__ == '__main__':
    main()
