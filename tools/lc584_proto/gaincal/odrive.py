"""The ground level at 2 mV/div through /1 after the input has seen the 1 V square wave in that setting for 0.4 s
(what closure.py does when it enters its first setting), against the same without the square wave.
usage: odrive.py <frame> [gain code, hex]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); t0 = time.time()
cj = json.load(open(f'cal_frame{K}.json'))
G = int(sys.argv[2], 16) if len(sys.argv) > 2 else [t for t in cj['table'] if t['vdiv'] == 0.002][0]['code']
t2 = [x for x in cj['table'] if x['vdiv'] == 0.2][0]
cal = Cal(K)

def watch(title, n=40):
    t1 = time.time(); r = []
    for _ in range(n):
        x = cal.m(20000); r.append((time.time() - t1, x[0]))
    say(f'   {title}: ' + ', '.join(f'{v:.1f}' for t, v in r[:12]) + f' (first 12, {r[11][0]:.1f} s); then by 8: '
        + ', '.join(f'{sum(v for t, v in r[i:i + 4]) / 4:.2f} ({r[i + 3][0]:.1f} s)' for i in range(12, n, 4)))

try:
    say(f'== frame {K}, 2 mV/div (/1 x5, gain {G:04x}), offset 2006')
    for name, sq in (('ground level before the switch', False), ('1 V square wave for 0.4 s in the setting', True),
                     ('ground level before the switch', False), ('1 V square wave for 0.4 s in the setting', True)):
        cal.fe(t2['att'], t2['step']); cal.gain(t2['code']); cal.ampl(0x3fff); cal.latch(0); cal.offset(0x2006); time.sleep(3.0)
        if not sq: cal.latch(GND); time.sleep(0.3)
        cal.gain(G); cal.fe(1, 5)                       # 0.4 s inside
        cal.latch(GND)
        watch(name)
finally:
    cal.fe(t2['att'], t2['step']); cal.gain(t2['code']); cal.ampl(0x3fff); cal.centre(-80, tol=1.0, kest=t2.get('k'))
    cal.latch(0); time.sleep(0.2)
    cal.c('lc584 fe', show=True); x = acq(cal.lc, 100000)
    say('   ' + ' '.join(f'ch{k + 1} {x[k]["min"]}..{x[k]["max"]} ({x[k]["mean"]:.2f})' for k in range(4) if k in x))
    say(f'   gain {cal.g:04x}, offset {cal.o:04x}; errors {cal.errors + cal.lc.errors}; {time.time() - t0:.0f} s'); cal.close()
