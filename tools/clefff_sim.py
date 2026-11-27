"""Simulate the 93xx CPU2 option key "CLEFFF" (GAL16V8 in registered mode, a PAL16R6 replacement) as 6.7.0's
FUN_3b28 reads it: 8 bytes from serial device 2 at 0x0140_D000 + {90,30,A0,50,80,C0,20,E0} (ROM 0xFB04C),
8 clocks (_SCKD) per byte with BA7..4 = the offset's high nibble, MSB first; then 12 x (4-bit signature, 1 option
bit), signatures from ROM 0xE8F9F = 9 9 1 4 C 8 9 1 3 2 8 9.  Pins (9374 A49): 2 _SSER, 3 BA13, 4 BA12, 5 BA7,
6 BA6, 7 BA5, 8 BA4, 9 BR_W, 13-18 registers (outputs disabled, /OE = VCC), 19 and 12 tied to SDRD (pull-up).
usage: clefff_sim.py file.jed
"""
import itertools, re, sys

COLS = [2, 19, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 12]       # registered-mode input columns
OFFS = [0x90, 0x30, 0xA0, 0x50, 0x80, 0xC0, 0x20, 0xE0]
SIG = [9, 9, 1, 4, 12, 8, 9, 1, 3, 2, 8, 9]

def load(path):
    t = open(path).read(); f = ['0'] * 2194
    for m in re.finditer(r'\*L(\d+)\s+([01]+)', t):
        for i, c in enumerate(m.group(2)): f[int(m.group(1)) + i] = c
    return ''.join(f)

def rows_true(f, pins):
    """product terms (64) for pin values pins[p] (0/1)"""
    out = []
    for r in range(64):
        fz = f[r * 32:(r + 1) * 32]; ok = True
        for k, p in enumerate(COLS):
            v = pins.get(p, 1)
            if (fz[2 * k] == '0' and not v) or (fz[2 * k + 1] == '0' and v): ok = False; break
        out.append(ok)
    return out

def run(f, active_high, carry, sample_after, state0):
    st = dict(zip((13, 14, 15, 16, 17, 18), state0))
    bits = []
    for off in OFFS:
        nib = off >> 4
        sel = {2: 0, 3: 0, 4: 1, 5: (nib >> 3) & 1, 6: (nib >> 2) & 1, 7: (nib >> 1) & 1, 8: nib & 1, 9: 1}
        for _ in range(8):
            def out():
                t = rows_true(f, {**sel, **st, 19: 1, 12: 1})
                vals = []
                for pin, n in ((19, 0), (12, 7)):
                    if t[8 * n]:
                        o = any(t[8 * n + 1:8 * n + 8]); vals.append(o if active_high else not o)
                return (int(vals[0]) if vals else 1), len(vals)
            def clock():
                t = rows_true(f, {**sel, **st, 19: 1, 12: 1})
                for pin in st:
                    n = 19 - pin; d = any(t[8 * n:8 * n + 8])
                    st[pin] = int(d if active_high else not d)
            if sample_after: clock(); b, _ = out()
            else: b, _ = out(); clock()
            bits.append(b)
        if not carry:                                   # deselect clocks the chip unselected: all terms false
            for pin in st: st[pin] = 0 if active_high else 1
    return bits

def decode(bits):
    mask, good, i = 0, 0, 0
    for k in range(12):
        sig = int(''.join(map(str, bits[i:i + 4])), 2); i += 4
        if sig != SIG[k]: return good, None
        mask = mask * 2 + bits[i]; i += 1; good += 1
    return 12, mask

def main():
    f = load(sys.argv[1])
    best = []
    for ah, carry, after in itertools.product((True, False), (True, False), (False, True)):
        for s0 in sorted({tuple([0 if ah else 1] * 6)} | set(itertools.product((0, 1), repeat=6))):
            bits = run(f, ah, carry, after, s0)
            good, mask = decode(bits)
            best.append((good, ah, carry, after, s0, mask, ''.join(map(str, bits))))
    best.sort(key=lambda b: -b[0])
    for good, ah, carry, after, s0, mask, bits in best[:8]:
        print(f'{good:2}/12 signatures  active_high={ah} carry={carry} sample_after={after} start={s0}'
              f'  mask={"%03X" % mask if mask is not None else "-"}  {bits}')

if __name__ == '__main__':
    main()
