"""Disassemble a GAL16V8 JEDEC fuse map (minipro / any programmer) into sum-of-products equations.
usage: gal16v8_dis.py file.jed [names.txt]   (names: lines "pin name", optional)

Fuse map (Lattice GAL16V8 data sheet): 0-2047 AND array, 64 rows x 32 columns, rows 8n..8n+7 belong to the
OLMC of pin 19 - n; 2048-2055 XOR (1 = active high), 2056-2119 user signature, 2120-2127 AC1, 2128-2191 PTD
(0 = product term disabled), 2192 SYN, 2193 AC0.  Fuse 0 = connected.  Column 2k = input k true, 2k+1 = inverted.
"""
import re, sys

COLS = {  # mode -> pin of each input column pair
    'registered': [2, 19, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 12],
    'complex':    [2, 1, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 11],
    'simple':     [2, 1, 3, 19, 4, 18, 5, 17, 6, 14, 7, 13, 8, 12, 9, 11],
}

def load(path):
    t = open(path).read()
    n = int(re.search(r'\*QF(\d+)', t).group(1))
    f = ['1'] * n
    df = re.search(r'\*F([01])', t)
    if df: f = [df.group(1)] * n
    for m in re.finditer(r'\*L(\d+)\s+([01\s]+)', t):
        a = int(m.group(1))
        for i, c in enumerate(m.group(2).replace(' ', '').replace('\n', '')):
            f[a + i] = c
    return ''.join(f)

def main():
    f = load(sys.argv[1])
    names = {}
    if len(sys.argv) > 2:
        for ln in open(sys.argv[2]):
            if ln.strip() and not ln.startswith('#'):
                p, n = ln.split(None, 1); names[int(p)] = n.strip()
    nm = lambda p: names.get(p, f'P{p}')
    syn, ac0 = f[2192], f[2193]
    mode = {('1', '0'): 'simple', ('1', '1'): 'complex', ('0', '1'): 'registered'}.get((syn, ac0), '?')
    cols = COLS[mode]
    sig = f[2056:2120]
    print(f'mode {mode} (SYN {syn} AC0 {ac0}); signature {bytes(int(sig[i:i + 8], 2) for i in range(0, 64, 8))!r}')
    for n in range(8):
        pin = 19 - n
        xor, ac1 = f[2048 + (7 - n)], f[2120 + (7 - n)]   # XOR/AC1 bits run pin 12 .. 19
        terms = []
        for r in range(8):
            row = 8 * n + r
            if f[2128 + row] == '0': terms.append(None); continue
            fz = f[row * 32:(row + 1) * 32]
            if fz == '0' * 32: terms.append('0'); continue
            lits = []
            for k in range(16):
                t, c = fz[2 * k], fz[2 * k + 1]
                if t == '0' and c == '0': lits = ['0']; break
                if t == '0': lits.append(nm(cols[k]))
                if c == '0': lits.append('/' + nm(cols[k]))
            terms.append(' * '.join(lits) if lits else '1')
        pol = '' if xor == '1' else '/'
        if mode == 'complex' or (mode == 'registered' and ac1 == '1'):
            oe = terms[0]; sop = [t for t in terms[1:] if t not in (None, '0')]
            if oe is None or oe == '0':
                print(f'{nm(pin):>10} (pin {pin}): output never enabled (input)')
                continue
            print(f'{pol}{nm(pin)} = ' + ('\n' + ' ' * (len(nm(pin)) + len(pol) + 1) + '+ ').join(sop or ['0']))
            if oe != '1': print(f'{nm(pin)}.OE = {oe}')
        else:
            sop = [t for t in terms if t not in (None, '0')]
            kind = ':=' if mode == 'registered' else '='
            print(f'{pol}{nm(pin)} {kind} ' + ('\n' + ' ' * (len(nm(pin)) + len(pol) + 2) + '+ ').join(sop or ['0']))
        print()

if __name__ == '__main__':
    main()
