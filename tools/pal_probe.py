"""Functional probe of a 20-pin registered PAL/GAL on the T48 through minipro's logic test.

Pins: 1 clock, 2-9 inputs, 11 /OE (held 0), 12-19 read back (H/L/Z), 10 GND, 20 VCC; for a combinational part
(PAL16L8) pins 1 and 11 are inputs too (bits 8, 9 of inputs).  Every vector drives
only pins 1-9 and 11, so no output is ever driven.  run(vectors) takes a list of (inputs, clock) where inputs
is an 8-bit value (bit 0 = pin 2 ... bit 7 = pin 9) and clock is True for a 'C' pulse on pin 1.

minipro runs the vector list twice, once with weak pull-ups and once with weak pull-downs on the read pins, and
normally merges the two into H/L/Z.  A tristated pin that feeds back into the logic can make the two passes take
different paths, so run() needs a minipro whose --logicic_out writes the raw passes (environment MINIPRO_RAW set:
digit = 2 * pull-up + pull-down; patch in write_logic_file()), named by the environment variable MINIPRO.  It
returns two lists of strings of the 8 read pins 12..19 (H/L): the pull-up pass and the pull-down pass.
"""
import os, re, subprocess, sys, tempfile

NAME = 'PALPROBE'

def vector(inputs, clock, drive=()):
    """inputs bits 0-7 = pins 2-9; combinational parts also use bit 8 = pin 1 and bit 9 = pin 11 (clock False),
    and bits 10.. = the read pins listed in drive (I/O pins the part only uses as inputs)"""
    b = lambda k: '1' if inputs >> k & 1 else '0'
    io = [b(10 + drive.index(p)) if p in drive else 'L' for p in range(12, 20)]
    p = ['C' if clock else b(8)] + [b(k) for k in range(8)] + ['G', b(9)] + io + ['V']
    return ' '.join(p)

def run(vectors, workdir=None, drive=()):
    d = workdir or tempfile.mkdtemp()
    xml = os.path.join(d, 'probe.xml')
    out = os.path.join(d, 'probe_out.xml')
    with open(xml, 'w') as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n<logicic>\n  <database type="LOGIC">\n'
                '    <manufacturer name="Logic Ic">\n'
                f'      <ic name="{NAME}" type="5" voltage="5V" pins="20">\n')
        for n, (i, c) in enumerate(vectors):
            f.write(f'        <vector id="{n:02d}"> {vector(i, c, drive)} </vector>\n')
        f.write('      </ic>\n    </manufacturer>\n  </database>\n</logicic>\n')
    if os.path.exists(out):
        os.remove(out)
    env = dict(os.environ, MINIPRO_RAW='1')
    r = subprocess.run([os.environ.get('MINIPRO', 'minipro'), '--logicic', xml, '-p', NAME, '-T', '--logicic_out', out],
                       capture_output=True, text=True, env=env)
    if not os.path.exists(out):
        sys.exit(r.stdout + r.stderr)
    rows = re.findall(r'<vector id="\d+">([^<]*)</vector>', open(out).read())
    if len(rows) != len(vectors):
        sys.exit(f'{len(rows)} results for {len(vectors)} vectors\n' + r.stderr)
    pins = [row.split()[11:19] for row in rows]
    for (i, c), p in zip(vectors, pins):                 # driven pins: report the level driven
        for k, pin in enumerate(drive): p[pin - 12] = '3' if i >> (10 + k) & 1 else '0'
    if any(c not in '0123' for p in pins for c in p):
        sys.exit('minipro did not write raw results (MINIPRO_RAW patch missing)')
    up = [''.join('HL'[int(c) < 2] for c in p) for p in pins]
    down = [''.join('LH'[int(c) & 1] for c in p) for p in pins]
    return up, down

if __name__ == '__main__':
    vs = [(0, False), (0, False), (0, True), (0, False), (0xff, False), (0xff, True), (0xff, False),
          (0x55, True), (0xaa, True), (0, False)]
    up, down = run(vs, sys.argv[1] if len(sys.argv) > 1 else None)
    for (i, c), u, d in zip(vs, up, down):
        print(f'{i:02x} {"C" if c else " "}  12..19 pull-up {u}  pull-down {d}')
