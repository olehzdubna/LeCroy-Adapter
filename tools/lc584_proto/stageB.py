"""Stage B: one forced acquisition and readout (recipe B1..B10). Usage: stageB.py [N] [--ser] [--nopat]"""
import sys, math, time, json
from lc import *

args = [a for a in sys.argv[1:] if not a.startswith('--')]
N = int(args[0]) if args else 10000
P_PS = 10000
D = N // 2
FD_CODE = 0x72
LAT = 22

seglen = max(4, math.ceil(N / 64) + 3)
pre = max(1, math.ceil(D / 64))
post = max(2, math.ceil((N - D) / 64) + 1)

lc = LC()
lc.start()
say = lc.say
say(f'N {N}, seglen {seglen:#x} blocks, pre {pre}, post {post}')

if '--ser' in sys.argv:
    say('== A10 digitizer input select')
    say('   SDROV', lc.ser(0x34404000, 16))
    say('   HSY <- EDEEF5F6:', lc.ser(0x34416000, 32, 'EDEEF5F6', 0xa))
    say('   digitizerInSel <- 66:', lc.ser(0x34418000, 8, '66', 0xa))
    say('   SDROV', lc.ser(0x34404000, 16))

say('== B1 timebase')
lc.w8(MCG + 2, 0xee, 'FD'); lc.w8(MCG + 2, FD_CODE)
lc.wbe(MTB + 2, pre - 1, 2, 'PE'); lc.wbe(MTB + 0x10, post - 2, 4, 'PO')

say('== B3 arm')
lc.w8(MTB + 0x18, 0, 'CTS')
a = wa(0)
lc.w8(a + 4, 0x3d, 'CS'); lc.w8(a + 9, 0, 'OA'); lc.wbe(a, 0, 2, 'SA'); lc.wbe(a + 2, seglen, 2, 'MD'); lc.w8(a + 4, 0x06, 'CS')
for i in (0, 1):
    lc.w8(wa(i) + 8, 0x05 if i == 0 else 0x04, 'SR'); lc.w8(wa(i) + 4, 0x10, 'CS')
say('   chD/d chip a:', lc.hx(lc.r8(mam(3, 3, 0), 16)), '| chip b:', lc.hx(lc.r8(mam(3, 3, 1), 16)))

say('== B4 start')
lc.w8(MTB + 0x0e, 0, 'CLR'); lc.w8(MCG + 3, 0, 'MC'); lc.w8(MTB + 1, 0x01, 'MTB SS'); lc.w8(MCG, 0x01, 'MCG SS')
time.sleep(0.05)
say('   MTB', lc.hx(lc.r8(MTB, 0x20)))
say('   MCG', lc.hx(lc.r8(MCG, 4)))
ea1 = lc.rbe(mam(3, 3, 0) + 4, 2); ea2 = lc.rbe(mam(3, 3, 0) + 4, 2)
say(f'   running: chD/d EA {ea1:04x} then {ea2:04x}; regs {lc.hx(lc.r8(mam(3, 3, 0), 16))}')

say('== B5 stop')
st = lc.r8(MTB + 1)[0]
say(f'   MTB ST {st:02x} (bit 3 = not triggered, bit 4 = ended by a trigger)')
lc.w8(MCG, 0x00, 'MCG SS')
say('== B6 stop address')
eas = []
for ch in range(4):
    row = []
    for path in range(4):
        row.append(f'{lc.rbe(mam(ch, path, 0) + 4, 2):04x}/{lc.r8(mam(ch, path, 0) + 8)[0]:02x}')
    say(f'   ch {"ABCD"[ch]} paths a..d EA/ST: ' + ' '.join(row))
ea = lc.rbe(mam(3, 3, 0) + 4, 2); sa = lc.rbe(mam(3, 3, 0), 2)
say(f'   chD/d chip a: EA {ea:04x} SA {sa:04x}; regs {lc.hx(lc.r8(mam(3, 3, 0), 16))}')
lc.w8(MTB + 0x0e, 0, 'CLR'); lc.w8(MCG + 3, 0, 'MC')
stop = ea

t_ps = (2990 - 2000) + post * 64 * P_PS + D * P_PS - LAT * P_PS
L3 = t_ps // P_PS + 1
Q = math.ceil(L3 / 64)
rs = stop - Q
while rs < 0:
    rs += seglen
skip = 64 * Q - L3
say(f'== B7 stop {stop:#x}, L3 {L3}, Q {Q}, rs {rs:#x}, skip {skip}')
if not (0 <= stop <= seglen):
    say('** stop address outside the region; not transferring')
    sys.exit(1)

PAT = [(i, 0xa500 | (i & 0xff)) for i in list(range(0, 24)) + list(range(N - 8, N + 24))]
if '--nopat' not in sys.argv:
    lc.win(True)
    for ch in range(4):
        for i, v in PAT:
            lc.a.cmd(f'wh {BUF(ch) + 2 * i:x} {v:x}')
    lc.win(False)

say('== B8 readout set-up')
lc.w8(MTC, 0x00, 'MTC mode: combine 0')
lc.w8(MNXB, 0x80, 'MNX Mode'); lc.w8(MNXB, 0x08); lc.w8(MNXB + 2, 0x61, 'Compute'); lc.w8(MNXB + 6, 0x01, 'MnMx')
lc.win(True)
w = lc.a.read16(BUF(0), 1)[0]
lc.a.cmd(f'wh {BUF(0):x} {w:x}')
lc.win(False)
say(f'   DRAM start: read {w:04x} at {BUF(0):08x} and wrote it back')
a, b = wa(0), wa(1)
lc.w8(a + 4, 0x3d, 'CS a'); lc.w8(a + 9, 0, 'OA'); lc.wbe(a, rs, 2, 'SA'); lc.wbe(a + 2, seglen - rs, 2, 'MD'); lc.w8(a + 4, 0x06)
lc.w8(a + 8, 0x05, 'SR'); lc.w8(a + 4, 0x10, 'CS'); lc.w8(a + 8, 0x05, 'SR')
lc.w8(b + 4, 0x3d, 'CS b'); lc.w8(b + 9, 0, 'OA'); lc.wbe(b, 0, 2, 'SA'); lc.wbe(b + 2, 0x7fff, 2, 'MD'); lc.w8(b + 4, 0x06)
lc.w8(b + 8, 0x04, 'SR'); lc.w8(b + 4, 0x10, 'CS'); lc.w8(b + 8, 0x04, 'SR')
lc.wbe(a, 0, 2, 'SA a'); lc.wbe(a + 2, seglen, 2, 'MD a')
lc.w8(MNXB + 2, 0x41, 'MNX gate off')
lc.w8(MTC + 1, 0xf0, 'hmm addr: A..D')
say('   MTC', lc.hx(lc.r8(MTC, 16)))
lc.w8(MTC, 0x10, 'mode command 1'); lc.poll_mtc('command 1')
lc.wbe(MTC + 4, skip & 0x3fff, 2, 'scan cntr = skip'); lc.poll_mtc('skip')
lc.w8(MNXB + 2, 0x61, 'MNX gate on')
lc.w8(MTC, 0x30, 'mode command 3'); lc.poll_mtc('command 3')
say('   MTC', lc.hx(lc.r8(MTC, 16)))

say('== B9 transfer')
left = N
while left > 0:
    k = min(left, 0x3fff)
    lc.wbe(MTC + 4, k, 2, 'scan cntr')
    lc.poll_mtc('transfer')
    left -= k
say('   MTC', lc.hx(lc.r8(MTC, 16)))
for ch in range(4):
    say(f'   MNX {"ABCD"[ch]}: {lc.hx(lc.r8(MNX[ch], 16))}')
lc.w8(MNXB, 0x88, 'MNX Mode')
say('   chD/d chip a:', lc.hx(lc.r8(mam(3, 3, 0), 16)))

say('== B10 buffers')
data = {}
for ch in range(4):
    wds = lc.buf(ch, 0, N + 32)
    data[ch] = wds
    hi = [x >> 8 for x in wds[:N]]
    lo = {x & 0xff for x in wds[:N]}
    kept = sum(1 for i, v in PAT if i < len(wds) and wds[i] == v)
    say(f'ch {"ABCD"[ch]}: {len(wds)} words; codes min {min(hi)} max {max(hi)} mean {sum(hi) / len(hi):.1f}; '
        f'low bytes {sorted(lo)[:6]}; pattern words left {kept}/{len(PAT)}')
    say('   first 24: ' + ' '.join(f'{x:04x}' for x in wds[:24]))
    say(f'   {N - 8}..{N + 23}: ' + ' '.join(f'{x:04x}' for x in wds[N - 8:N + 24]))
json.dump(data, open(f'acq_{N}.json', 'w'))
say(f'errors: {lc.errors}')
lc.close()
