"""Stage C: digitizer trims, front ends and the internal calibration square wave. Usage: stageC.py [Hz]

Run after `lc584 init` of the firmware (or stage A): the records come from its `lc584 acq`. The front ends must be in
the state stage A or a _RESET leaves them in, because the script keeps no record of a clamp left on by an earlier run.
It puts everything back at the end: trims at mid-scale, front ends 1 Mohm DC, calibrator off."""
import sys, time, json
from lc import *

HZ = float(sys.argv[1]) if len(sys.argv) > 1 else 4.7e6
N = 4096
REC = (0, 2, 1, 3)                              # front-end frame -> record channel (0 = ch1)
NORMAL = (0x107600, 0x407600, 0x107600, 0x407600)   # 1 Mohm DC, /1, x1, full bandwidth
GAIN, OFFSET, DELAY, MID = 0x1000, 0x1fff, 90, 0x200
OSC = 0x10                                      # calibrator latch: square wave on. Bit 0 is power shut-down: never.

lc = LC(verbose=False)
lc.start()
say = lc.say
clamped = [False] * 4


def cal_on(k):
    """To the calibration position: relays first, then the clamp, with the transient bit between."""
    c = (NORMAL[k] & 0xf00000) | 0x07400
    fe_frame(lc, k, c); time.sleep(0.005)
    fe_frame(lc, k, c | 4); time.sleep(0.001)
    fe_frame(lc, k, c | 2); clamped[k] = True


def cal_off(k):
    """Back: the clamp opens with the 1 Mohm attenuator at /100."""
    o = (NORMAL[k] & 0xf00000) | 0x06c00
    fe_frame(lc, k, o | 4); time.sleep(0.001)
    fe_frame(lc, k, o); time.sleep(0.001)
    fe_frame(lc, k, NORMAL[k]); clamped[k] = False


def record(k):
    return [((x >> 8) ^ 0x80) - 0x80 for x in lc.buf(REC[k], 0, N)]


out = {}
try:
    say('== C1 trims at mid-scale, delays nominal, front-end DACs nominal, front ends 1 Mohm DC')
    for ch in range(4):
        di_frame(lc, ch, [MID] * 4, [MID] * 4)
        for adc in 'abcd':
            di_delay(lc, ch, adc, DELAY)
        fe_gain(lc, ch, GAIN); fe_offset(lc, ch, OFFSET)
        fe_frame(lc, ch, NORMAL[ch])
    lc.w8(CCBEEP, 0x00)
    time.sleep(0.3)
    show(lc, acq(lc, N), 'no signal')

    say('== C2 offset DAC steps, front end 0')
    for pos in ('normal', 'cal'):
        if pos == 'cal':
            cal_on(0); time.sleep(0.05)
        m = []
        for code in (0x1bff, 0x1fff, 0x23ff):
            fe_offset(lc, 0, code); time.sleep(0.1)
            m.append(acq(lc, N)[REC[0]]['mean'])
        fe_offset(lc, 0, OFFSET)
        say(f'   {pos}: {m[0]:.2f} {m[1]:.2f} {m[2]:.2f} -> {(m[2] - m[0]) / 0x800:+.4f} counts/step')
    slope = (m[2] - m[0]) / 0x800

    for k in (1, 2, 3):
        cal_on(k)
    time.sleep(0.1)
    lc.w8(CCBEEP, OSC); time.sleep(0.3)
    w = nco(lc, HZ)
    say(f'== C3 calibration position, square wave on, DDS word {w:08x} ({HZ / 1e6:g} MHz)')
    off = [OFFSET] * 4
    for k in range(4):
        for it in range(3):
            r = acq(lc, N)[REC[k]]
            centre = (r['min'] + r['max']) / 2 if -128 < r['min'] and r['max'] < 127 else (60 if r['max'] >= 127 else -60)
            if abs(centre) < 2:
                break
            off[k] = max(0, min(0x3fff, int(off[k] - centre / slope)))
            fe_offset(lc, k, off[k]); time.sleep(0.1)
        say(f'   front end {k}: offset DAC {off[k]:04x}, record ch{REC[k] + 1} {r["min"]}..{r["max"]}')
    acq(lc, N)
    for k in range(4):
        d = record(k)
        out[f'ch{REC[k] + 1}'] = d
        mid = (min(d) + max(d)) / 2
        top = [[] for _ in range(4)]; base = [[] for _ in range(4)]
        for i in range(2, N - 2):               # samples with two neighbours of the same level on each side
            s = [d[j] > mid for j in range(i - 2, i + 3)]
            if all(s): top[i % 4].append(d[i])
            elif not any(s): base[i % 4].append(d[i])
        t = [sum(x) / max(1, len(x)) for x in top]; b = [sum(x) / max(1, len(x)) for x in base]
        say(f'   record ch{REC[k] + 1} (front end {k}): {min(d)}..{max(d)}; top {sum(t) / 4:.2f}, base {sum(b) / 4:.2f}, '
            f'p-p {sum(t) / 4 - sum(b) / 4:.2f}')
        say('      every fourth sample: top ' + ' '.join(f'{x:7.2f}' for x in t) + ' | base '
            + ' '.join(f'{x:7.2f}' for x in b))
        say('      first 48: ' + ' '.join(str(v) for v in d[:48]))
    json.dump(out, open(f'cal_{int(HZ)}.json', 'w'))
finally:
    say('== C4 back to the start')
    lc.w8(CCBEEP, 0x00)
    for k in range(4):
        fe_offset(lc, k, OFFSET)
        if clamped[k]:
            cal_off(k)
    time.sleep(0.3)
    show(lc, acq(lc, N), 'no signal')
    say(f'errors: {lc.errors}')
    lc.close()
