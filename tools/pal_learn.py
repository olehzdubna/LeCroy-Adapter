"""Recover a read-protected 20-pin registered PAL/GAL (PAL16R4/R6/R8 style, or a GAL16V8 in registered mode) by
driving it on the T48 (tools/pal_probe.py) and rebuild it as a GAL16V8 JEDEC.

  pal_learn.py learn DIR        random walks, then targeted runs until every (state, input) of every reachable
                                state has been seen; results go to DIR/*.json
  pal_learn.py solve DIR [-n names.txt] [-o out.jed] [-s SIGNATURE]
                                tables -> minimised equations -> GAL16V8 fuse map, checked against every recording
  pal_learn.py verify DIR       replay every recording on the chip in the socket and compare (e.g. a programmed copy)

With --comb the part is combinational (PAL16L8 style, possibly with latches through I/O feedback): pins 1-9 and
11 are inputs (bits 0-7 pins 2-9, 8 pin 1, 9 pin 11), plus any I/O pins given with --drive (bits 10..) that the
part only uses as inputs (check first: such a pin reads H in the pull-up pass and L in the pull-down pass
everywhere).  The T48 does not change several pins at once cleanly, so a latch can catch a transient input;
learn therefore changes one input bit per vector.  The model is: every output = f(inputs, levels of the
feedback pins 13-18) applied until it settles; the fit uses the settled reads and the reads right after each
single-bit change (one-pass settling), and the check runs the fuse map asynchronously over every recorded step.
The copy is a GAL16V8 in complex mode (7 terms + an OE term per output).

Pins 2-9 are driven (8 bits), pin 1 is the clock, pin 11 /OE is held low; pins 12-19 are only read.  Registered
pins are the ones that never change without a clock; their levels are the state.  The pull-up pass is taken as
the board's behaviour (tristate bus lines have pull-ups there); a pin reading H with pull-up and L with
pull-down is tristated.  States the chip cannot reach from power-up are don't-cares.
"""
import argparse, collections, glob, json, os, random, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pal_probe

READ = list(range(12, 20))                      # read pins, index k = pin 12 + k
IN = list(range(2, 10))                         # driven pins, bit k = pin 2 + k
INC = IN + [1, 11]                              # combinational parts: bits 8, 9 = pins 1, 11
COLS_REG = [2, 19, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 12]   # GAL16V8 input columns, registered mode
COLS_CPX = [2, 1, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 11]    # complex mode

def recordings(d):
    for fn in sorted(glob.glob(os.path.join(d, 'rec_*.json'))):
        yield json.load(open(fn))

def save(d, vs, up, down):
    json.dump({'vectors': vs, 'up': up, 'down': down},
              open(os.path.join(d, f'rec_{int(time.time() * 1000)}.json'), 'w'))

REGS = None                                     # --regs: registered pins given by hand

def reg_pins(d):
    """read-pin indexes that never change on an unclocked vector (a combinational output that depends on the
    registers only looks the same: name the registers with --regs then)"""
    if REGS: return [p - 12 for p in REGS]
    moved = set()
    for r in recordings(d):
        for k in range(1, len(r['vectors'])):
            if not r['vectors'][k][1]:
                moved |= {j for j in range(8) if r['up'][k][j] != r['up'][k - 1][j]}
    return [j for j in range(8) if j not in moved]

def tables(d, regs):
    """trans[(state, in)] = next state and comb[(state, in)] = (up, down) read pins; number of inconsistencies.
    minipro's pull-down pass starts where the pull-up pass ended, so each pass is tabulated on its own."""
    st = lambda s: ''.join(s[j] for j in regs)
    def one(key):
        trans, comb, bad = {}, {}, 0
        for r in recordings(d):
            prev = None
            for (i, c), u in zip(r['vectors'], r[key]):
                s = st(u)
                if c and prev is not None and trans.setdefault((prev, i), s) != s: bad += 1
                if comb.setdefault((s, i), u) != u: bad += 1
                prev = s
        return trans, comb, bad
    trans, up, bad = one('up')
    tdown, down, bad2 = one('down')
    bad += bad2 + sum(tdown[k] != trans[k] for k in tdown if k in trans)
    return trans, {k: (u, down[k]) for k, u in up.items() if k in down}, bad

def paths(trans, start):
    p = {start: []}; q = collections.deque([start])
    while q:
        s = q.popleft()
        for i in range(256):
            t = trans.get((s, i))
            if t and t not in p: p[t] = p[s] + [i]; q.append(t)
    return p

def sync_word(trans, states):
    """shortest input word that takes every known state to one state (known transitions only)"""
    start = frozenset(states); seen = {start: []}; q = collections.deque([start])
    while q:
        S = q.popleft()
        if len(S) == 1: return seen[S], next(iter(S))
        for i in range(256):
            T = [trans.get((s, i)) for s in S]
            if None in T: continue
            T = frozenset(T)
            if T not in seen and len(seen[S]) < 16: seen[T] = seen[S] + [i]; q.append(T)
    return None, None

def clocked(word):
    return [(w, c) for w in word for c in (False, True)]

def learn_comb(d, drive, walks=10, steps=20000):
    os.makedirs(d, exist_ok=True)
    rnd = random.Random(1); nb = 10 + len(drive)
    for _ in range(walks):
        i = rnd.randrange(1 << nb); vs = []
        for _ in range(steps):
            i ^= 1 << rnd.randrange(nb); vs.append((i, False))
        up, down = pal_probe.run(vs, d, drive)
        json.dump({'vectors': vs, 'up': up, 'down': down, 'drive': drive},
                  open(os.path.join(d, f'rec_{int(time.time() * 1000)}.json'), 'w'))
    print(f'{walks} walks of {steps} single-bit steps, driven I/O pins {drive}')

def learn(d, walks=5, steps=10000, rounds=20):
    os.makedirs(d, exist_ok=True)
    rnd = random.Random(1)
    for _ in range(walks):
        vs = clocked([rnd.randrange(256) for _ in range(steps)])
        save(d, vs, *pal_probe.run(vs, d))
    for n in range(rounds):
        regs = reg_pins(d)
        trans, comb, bad = tables(d, regs)
        states = sorted({s for s, _ in comb})
        missing = [(s, i) for s in states for i in range(256) if (s, i) not in trans]
        print(f'round {n}: registered pins {[READ[j] for j in regs]}, {len(states)} states, '
              f'{len(missing)} missing, {bad} inconsistent', flush=True)
        if not missing: return
        word, home = sync_word(trans, states)
        if word is None:                       # no way back: one test per run from power-up
            power_up = next(recordings(d))['up'][0]
            home = ''.join(power_up[j] for j in regs); word = []
        p = paths(trans, home)
        vs = clocked(word)
        for s, i in missing[:2000]:
            if s not in p: continue
            vs += clocked(p[s]) + [(i, False), (i, True)]
            if word: vs += clocked(word)
            else: save(d, vs, *pal_probe.run(vs, d)); vs = []
        if vs: save(d, vs, *pal_probe.run(vs, d))
    print('gave up with missing transitions')

# ---- minimisation (Quine-McCluskey with don't-cares, essential + greedy cover) ----

def primes(on, dc, n):
    terms = {(m, (1 << n) - 1) for m in on | dc}; out = set()
    while terms:
        nxt, used, groups = set(), set(), {}
        for t in terms: groups.setdefault((t[1], bin(t[0]).count('1')), []).append(t)
        for (mask, c), g in groups.items():
            for a in g:
                for b in groups.get((mask, c + 1), []):
                    x = a[0] ^ b[0]
                    if x & (x - 1) == 0: nxt.add((a[0] & ~x, mask & ~x)); used |= {a, b}
        out |= terms - used; terms = nxt
    return out

def cover(pr, on):
    hit = lambda p, m: (m & p[1]) == p[0]
    on = set(on); sol = []
    while on:
        best = None
        for m in on:
            c = [p for p in pr if hit(p, m)]
            if len(c) == 1: best = c[0]; break
        if best is None:
            best = max(pr, key=lambda p: (sum(hit(p, m) for m in on), -bin(p[1]).count('1')))
        sol.append(best); on = {m for m in on if not hit(best, m)}
    return sol

def minimise(f, nvars):
    """f: {minterm: bool}; returns terms [(pin-literal list)] as [(var, value)] lists for the ON set"""
    sup = [v for v in range(nvars) if any(m ^ (1 << v) in f and f[m] != f[m ^ (1 << v)] for m in f)]
    proj = lambda m: sum(((m >> v) & 1) << k for k, v in enumerate(sup))
    on = {proj(m) for m, x in f.items() if x}; off = {proj(m) for m, x in f.items() if not x}
    assert not on & off, 'function not determined by its support'
    dc = set(range(1 << len(sup))) - on - off
    return [[(sup[k], (p[0] >> k) & 1) for k in range(len(sup)) if (p[1] >> k) & 1]
            for p in cover(primes(on, dc, len(sup)), on)]

# ---- GAL16V8 fuse map ----

def fuse_row(term, varpin, cols):
    """32 fuses for a product term of (var, value) literals; '0' = connected"""
    row = ['1'] * 32
    for v, val in term:
        k = cols.index(varpin[v]); row[2 * k + (0 if val else 1)] = '0'
    return row

def solve(d, names, out, sig):
    regs = reg_pins(d)
    trans, comb, bad = tables(d, regs)
    if bad: sys.exit(f'{bad} inconsistent recordings')
    rpins = [READ[j] for j in regs]
    inp = IN
    varpin = inp + rpins                                 # variable v -> pin
    cols = COLS_REG
    nm = lambda p: names.get(p, f'P{p}')
    def mt(s, i): return i | sum((c == 'H') << (len(inp) + k) for k, c in enumerate(s))
    nv = len(inp) + len(regs)
    fuses = ['0'] * 2194
    for k in range(64): fuses[2128 + k] = '1'                # all product terms enabled
    for k, ch in enumerate((sig or '').encode()[:8].ljust(8, b'\0')):
        for b in range(8): fuses[2056 + 8 * k + b] = str(ch >> (7 - b) & 1)
    fuses[2192], fuses[2193] = '0', '1'                    # registered mode
    eqs = []
    for j in range(8):
        pin = READ[j]; n = 19 - pin; base = 8 * n * 32
        reg = j in regs
        if reg:
            f = {mt(s, i): t[regs.index(j)] == 'H' for (s, i), t in trans.items()}
            oe = None
        else:
            f = {mt(s, i): u[j] == 'H' for (s, i), (u, w) in comb.items() if not (u[j] == 'H' and w[j] == 'L')}
            oe = {mt(s, i): not (u[j] == 'H' and w[j] == 'L') for (s, i), (u, w) in comb.items()}
            if not any(oe.values()):
                eqs.append(f'{nm(pin)}: never driven'); continue
        hi = minimise(f, nv); lo = minimise({m: not x for m, x in f.items()}, nv)
        pol, terms = (1, hi) if len(hi) < len(lo) else (0, lo)
        oet = [[]] if oe is None or all(oe.values()) else minimise(oe, nv)
        room = 8 if reg else 7
        if len(terms) > room or len(oet) != 1:
            sys.exit(f'pin {pin}: {len(terms)} terms, {len(oet)} OE terms do not fit')
        fuses[2048 + 7 - n] = str(pol)                     # XOR: 1 = active high
        fuses[2120 + 7 - n] = '0' if reg else '1'          # AC1: 0 = registered
        rows = ([] if reg else [fuse_row(oet[0], varpin, cols)]) + [fuse_row(t, varpin, cols) for t in terms]
        for r, row in enumerate(rows): fuses[base + 32 * r: base + 32 * (r + 1)] = row
        lit = lambda t: ' * '.join(('' if val else '/') + nm(varpin[v]) for v, val in t) or '1'
        eqs.append(f'{"" if pol else "/"}{nm(pin)} {":=" if reg else "="} ' + ('\n    + '.join(map(lit, terms)) or '0'))
        if not reg and oet != [[]]: eqs.append(f'{nm(pin)}.OE = {lit(oet[0])}')
    print('\n'.join(eqs))
    check(fuses, trans, comb, regs, inp, cols)
    if out: write_jed(out, fuses)

def new_fuses(sig, syn, ac0):
    fuses = ['0'] * 2194
    for k in range(64): fuses[2128 + k] = '1'                # all product terms enabled
    for k, ch in enumerate((sig or '').encode()[:8].ljust(8, b'\0')):
        for b in range(8): fuses[2056 + 8 * k + b] = str(ch >> (7 - b) & 1)
    fuses[2192], fuses[2193] = syn, ac0
    return fuses

def solve_comb(d, names, out, sig):
    recs = list(recordings(d))
    drive = recs[0].get('drive', [])
    if any(p in (12, 19) for p in drive): sys.exit('pins 12 and 19 cannot be inputs in complex mode')
    inp = INC + drive
    fb = [p for p in range(13, 19) if p not in drive]       # feedback pins
    outs = [p for p in READ if p not in drive]
    varpin = inp + fb
    nm = lambda p: names.get(p, f'P{p}')
    lv = lambda u, p: u[p - 12] == 'H'
    key = lambda i, u: i | sum(lv(u, p) << (len(inp) + k) for k, p in enumerate(fb))
    # both passes go into one table (the pull-down pass starts in the latch state the first one ended in);
    # a tristated pin or a floating input makes them disagree
    pts, steps, bad = {}, [], 0
    for r in recs:
        for pas in ('up', 'down'):
            prev = None
            for (i, c), u in zip(r['vectors'], r[pas]):
                if pts.setdefault(key(i, u), u) != u: bad += 1     # settled
                if prev is not None and bin(i ^ prev[0]).count('1') == 1:
                    steps.append((prev[1], i, u))
                    if pts.setdefault(key(i, prev[1]), u) != u: bad += 1   # one-pass settling
                prev = (i, u)
    if bad: sys.exit(f'{bad} inconsistent points (a tristated pin, or an input left floating: --drive?)')
    fuses = new_fuses(sig, '1', '1')                          # complex mode
    eqs = []
    for pin in READ:
        n = 19 - pin; base = 8 * n * 32
        fuses[2120 + 7 - n] = '1'
        if pin in drive:                                       # input: OE term never true
            eqs.append(f'{nm(pin)}: input'); continue
        f = {k: lv(u, pin) for k, u in pts.items()}
        hi = minimise(f, len(varpin)); lo = minimise({m: not x for m, x in f.items()}, len(varpin))
        pol, terms = (1, hi) if len(hi) < len(lo) else (0, lo)
        if len(terms) > 7: sys.exit(f'pin {pin}: {len(terms)} terms do not fit')
        fuses[2048 + 7 - n] = str(pol)
        rows = [['1'] * 32] + [fuse_row(t, varpin, COLS_CPX) for t in terms]
        for r, row in enumerate(rows): fuses[base + 32 * r: base + 32 * (r + 1)] = row
        lit = lambda t: ' * '.join(('' if val else '/') + nm(varpin[v]) for v, val in t) or '1'
        eqs.append(f'{"" if pol else "/"}{nm(pin)} = ' + ('\n    + '.join(map(lit, terms)) or '0'))
    print('\n'.join(eqs))
    # asynchronous check of the fuse map on every recorded single-bit step
    errs = unsettled = 0
    for prev, i, u in steps:
        lvl = {p: int(lv(prev, p)) for p in READ}
        for p in drive: lvl[p] = (i >> (10 + drive.index(p))) & 1
        for _ in range(16):
            pins = {p: (i >> k) & 1 for k, p in enumerate(INC)}; pins.update(lvl)
            t = evaluate(fuses, pins, COLS_CPX)
            new = dict(lvl)
            for p in outs:
                n = 19 - p
                new[p] = int(any(t[8 * n + 1: 8 * n + 8]) == (fuses[2048 + 7 - n] == '1'))
            if new == lvl: break
            lvl = new
        else: unsettled += 1
        errs += any('LH'[lvl[p]] != u[p - 12] for p in outs)
    print(f'fuse map run on {len(steps)} recorded steps: {errs} wrong, {unsettled} not settled')
    if errs or unsettled: sys.exit(1)
    if out: write_jed(out, fuses)

def evaluate(fuses, pins, cols):
    """product terms (64) for pin levels pins[p] (0/1)"""
    out = []
    for r in range(64):
        fz = fuses[32 * r: 32 * (r + 1)]
        out.append(all(not ((fz[2 * k] == '0' and not pins[p]) or (fz[2 * k + 1] == '0' and pins[p]))
                       for k, p in enumerate(cols)))
    return out

def check(fuses, trans, comb, regs, inp, cols):
    """simulate the fuse map on every recorded (state, input)"""
    errs = 0
    for (s, i), (u, w) in comb.items():
        pins = {p: (i >> k) & 1 for k, p in enumerate(inp)}
        pins.update({p: int(c == 'H') for p, c in zip(READ, u)})     # feedback = pin levels (pull-up pass)
        t = evaluate(fuses, pins, cols)
        for j, pin in enumerate(READ):
            n = 19 - pin; xor = fuses[2048 + 7 - n] == '1'
            rows = t[8 * n: 8 * n + 8]
            if j in regs:
                if (s, i) in trans:
                    nxt = (any(rows) == xor)
                    errs += nxt != (trans[(s, i)][regs.index(j)] == 'H')
            else:
                z = u[j] == 'H' and w[j] == 'L'
                en = rows[0]
                errs += en == z
                if en and not z: errs += (any(rows[1:]) == xor) != (u[j] == 'H')
    print(f'fuse map checked on {len(comb)} recorded (state, input): {errs} mismatches')
    if errs: sys.exit(1)

def write_jed(path, fuses):
    body = '\r\nDevice: GAL16V8\r\n\r\nNOTE: rebuilt by tools/pal_learn.py from a functional readout\r\n\r\n'
    body += '*QP20\r\n*QF2194\r\n*G0\r\n*F0\r\n'
    for a in range(0, 2194, 32):
        body += f'*L{a:05d} {"".join(fuses[a:a + 32])}\r\n'
    cs = sum(int(fuses[a + b]) << b for a in range(0, 2194, 8) for b in range(8) if a + b < 2194) & 0xffff
    body += f'*C{cs:04X}\r\n'
    data = '\x02' + body + '\x03'
    open(path, 'w', newline='').write(data + f'{sum(data.encode()) & 0xffff:04X}\r\n')
    print('wrote', path)

def verify(d):
    errs = total = 0
    for fn in sorted(glob.glob(os.path.join(d, 'rec_*.json'))):
        r = json.load(open(fn))
        vs = [tuple(v) for v in r['vectors']]
        up, down = pal_probe.run(vs, d, r.get('drive', []))
        e = sum(a != b for a, b in zip(up, r['up'])) + sum(a != b for a, b in zip(down, r['down']))
        print(f'{os.path.basename(fn)}: {len(vs)} vectors, {e} differing reads')
        errs += e; total += len(vs)
    print(f'{total} vectors, {errs} differing reads: {"MATCH" if not errs else "DIFFERENT"}')

def main():
    a = argparse.ArgumentParser()
    a.add_argument('cmd', choices=('learn', 'solve', 'verify')); a.add_argument('dir')
    a.add_argument('-n', '--names'); a.add_argument('-o', '--out'); a.add_argument('-s', '--signature')
    a.add_argument('--comb', action='store_true', help='combinational part (PAL16L8 style)')
    a.add_argument('--regs', default='', help='comma-separated registered pins (default: detected)')
    a.add_argument('--drive', default='', help='comma-separated I/O pins to drive as inputs (with --comb)')
    o = a.parse_args()
    names = {}
    if o.names:
        for ln in open(o.names):
            if ln.strip() and not ln.startswith('#'):
                p, n = ln.split(None, 1); names[int(p)] = n.strip()
    drive = [int(p) for p in o.drive.split(',') if p]
    global REGS
    REGS = [int(p) for p in o.regs.split(',') if p] or None
    if o.cmd == 'learn': learn_comb(o.dir, drive) if o.comb else learn(o.dir)
    elif o.cmd == 'solve': (solve_comb if o.comb else solve)(o.dir, names, o.out, o.signature)
    else: verify(o.dir)

if __name__ == '__main__':
    main()
