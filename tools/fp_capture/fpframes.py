# Group decoded front-panel bytes into -SFPR transactions: time, CPU->panel bytes (SDWD), panel->CPU (SDRD),
# and the handshake edges inside. Usage: fpframes.py file.sr [rise|fall] [max frames] [start ms]
import sys
sys.path.insert(0, sys.argv[0].rsplit('/', 1)[0])
from fpdecode import load, decode
rate, data = load(sys.argv[1])
edge = sys.argv[2] if len(sys.argv) > 2 else 'rise'
maxf = int(sys.argv[3]) if len(sys.argv) > 3 else 60
start = float(sys.argv[4]) if len(sys.argv) > 4 else 0
frames = []; cur = None
for t, e in decode(data, edge):
    ms = t / 4000
    if e == 'SFPR_lo':
        cur = [ms, [], [], []]
    elif e == 'SFPR_hi' and cur:
        cur.append(ms); frames.append(cur); cur = None
    elif cur is not None:
        if e.startswith('BYTE'):
            w, r = e.split()[1][2:], e.split()[2][2:]
            cur[1].append(w); cur[2].append(r)
        elif not e.startswith('FPRT'):
            cur[3].append(e)
k = 0
for f in frames:
    if f[0] < start: continue
    print(f'{f[0]:10.2f}..{f[4]:9.2f} ms  w: {" ".join(f[1]) or "-":40} r: {" ".join(f[2]) or "-":40} {" ".join(f[3])}')
    k += 1
    if k >= maxf: break
print(len(frames), 'frames')
