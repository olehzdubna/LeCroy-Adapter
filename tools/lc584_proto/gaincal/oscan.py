"""Why the centring stops at 2 mV/div through /1: the ground level against the offset code around the wanted
place, and the noise of the record. usage: oscan.py <frame> [gain code, hex]"""
import sys, time, json
from gcal import *
K = int(sys.argv[1]); t0 = time.time()
cj = json.load(open(f'cal_frame{K}.json'))
G = int(sys.argv[2], 16) if len(sys.argv) > 2 else [t for t in cj['table'] if t['vdiv'] == 0.002][0]['code']
cal = Cal(K)

try:
    cal.latch(GND); cal.ampl(0x2052); cal.gain(G)
    for m in (1, 10):
        cal.fe(m, 5); time.sleep(0.5)
        say(f'== /{m} x5, gain {G:04x}, ground level of the CAL BNC: offset code, mean, min..max, four ADC means')
        for code in list(range(0x1fa0, 0x2040, 8)):
            cal.offset(code, wait=0.15); x = cal.m(20000)
            say(f'   {code:04x}: {x[0]:8.2f}  {x[2]:4d}..{x[3]:4d}  ' + ' '.join(f'{p:7.2f}' for p in x[1]) + ('  off' if cal.sat(x) else ''))
        cal.offset(0x1fb4, wait=0.3); cal.look(f'/{m}, offset 1fb4')
        say('   again at one code, 8 records: ' + ', '.join(f'{cal.m(20000)[0]:.2f}' for _ in range(8)))
finally:
    cal.leave(cj, t0); cal.close()
