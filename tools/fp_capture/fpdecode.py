# Decode a sigrok .sr capture of the LeCroy front-panel link (J2): D0 -FPCP, D1 -CPFP, D2 -FPRT, D3 -RESET,
# D4 -SCKD, D5 SDRD, D6 SDWD, D7 -SFPR. Prints events: handshake edges and bytes (MOSI SDWD / MISO SDRD).
import sys, zipfile, re
def load(path):
    z = zipfile.ZipFile(path)
    meta = z.read('metadata').decode()
    rate = meta.split('samplerate=')[1].split('\n')[0]
    names = sorted((n for n in z.namelist() if n.startswith('logic-1-')), key=lambda n: int(n.rsplit('-', 1)[1]))
    return rate, b''.join(z.read(n) for n in names)
def decode(data, edge='rise', maxev=None):
    ev = []
    prev = data[0]
    bits_w = bits_r = 0; n = 0
    for i in range(1, len(data)):
        s = data[i]
        ch = s ^ prev
        if ch:
            t = i
            if ch & 0x01: ev.append((t, 'FPCP' + ('_hi' if s & 1 else '_lo')))
            if ch & 0x02: ev.append((t, 'CPFP' + ('_hi' if s & 2 else '_lo')))
            if ch & 0x04: ev.append((t, 'FPRT' + ('_hi' if s & 4 else '_lo')))
            if ch & 0x08: ev.append((t, 'RESET' + ('_hi' if s & 8 else '_lo')))
            if ch & 0x80:
                ev.append((t, 'SFPR' + ('_hi' if s & 0x80 else '_lo')))
                bits_w = bits_r = 0; n = 0
            if ch & 0x10 and not (s & 0x80):      # SCKD edge while selected
                rising = bool(s & 0x10)
                if rising == (edge == 'rise'):
                    bits_w = bits_w << 1 | (s >> 6 & 1)
                    bits_r = bits_r << 1 | (s >> 5 & 1)
                    n += 1
                    if n == 8:
                        ev.append((t, f'BYTE w={bits_w:02X} r={bits_r:02X}'))
                        bits_w = bits_r = 0; n = 0
        prev = s
        if maxev and len(ev) >= maxev: break
    return ev
if __name__ == '__main__':
    rate, data = load(sys.argv[1])
    print(sys.argv[1], rate, len(data), 'samples; initial', format(data[0], '08b'))
    ev = decode(data, sys.argv[2] if len(sys.argv) > 2 else 'rise')
    lim = int(sys.argv[3]) if len(sys.argv) > 3 else 120
    for t, e in ev[:lim]:
        print(f'{t/4000:10.3f} ms  {e}')
    print('events', len(ev), 'bytes', sum(1 for _, e in ev if e.startswith('BYTE')))
