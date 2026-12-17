"""The ground level right after a jump of the offset DAC, at 2 mV/div through /1: from a level on the scale and
from far below the scale. usage: orelax.py <frame> [gain code, hex]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); t0 = time.time()
cj = json.load(open(f'cal_frame{K}.json'))
G = int(sys.argv[2], 16) if len(sys.argv) > 2 else [t for t in cj['table'] if t['vdiv'] == 0.002][0]['code']
cal = Cal(K)

def jump(frm, to, hold, wait):
    cal.offset(frm, wait=0.3); time.sleep(hold); a = cal.m(20000)
    cal.offset(to, wait=wait); t1 = time.time(); r = []
    for _ in range(7):
        x = cal.m(20000); r.append((time.time() - t1, x[0], x[2]))
    say(f'   {frm:04x} ({a[0]:.1f}, min {a[2]}, held {hold:g} s) -> {to:04x}, first record {wait * 1000:.0f} ms after the write: '
        + ', '.join(f'{v:.2f} ({t:.2f} s{", off" if mn <= -127 else ""})' for t, v, mn in r))

try:
    cal.latch(GND); cal.ampl(0x2052); cal.gain(G); cal.fe(1, 5); time.sleep(0.5)
    say(f'== /1 x5, gain {G:04x}, ground level of the CAL BNC')
    for frm, hold in ((0x1fb4, 0.0), (0x206e, 0.0), (0x206e, 1.0), (0x2400, 0.0), (0x1fb4, 0.0), (0x1c00, 0.0)):
        jump(frm, 0x2006, hold, 0.06)
finally:
    t = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
    cal.fe(t['att'], t['step']); cal.gain(t['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
