"""Stage A: one-time board init (recipe A2..A10), with read-backs. No acquisition is started."""
import sys
from lc import *

lc = LC()
lc.start()
say = lc.say

say('== before')
say('MTC', lc.hx(lc.r8(MTC, 16)))
say('MCG', lc.hx(lc.r8(MCG, 4)))
say('MTB', lc.hx(lc.r8(MTB, 0x40)))
for ch in range(4):
    say(f'MNX {"ABCD"[ch]}', lc.hx(lc.r8(MNX[ch], 16)))

say('== A2 MTC428')
lc.w8(MTC + 3, 0x0f, 'RST'); lc.w8(MTC + 3, 0x00); lc.w8(MTC + 8, 0x01, 'DRAM add inc')
say('MTC', lc.hx(lc.r8(MTC, 16)))

say('== A4 MNX427 per channel')
for ch in range(4):
    m = MNX[ch]
    lc.v = False
    lc.w8(m, 0x03); lc.w8(m, 0x80)
    fmt = []
    for v in (0xff, 0x55, 0xaa, 0x00):
        lc.w8(m + 4, v)
        fmt.append(lc.r8(m + 4)[0])
    lc.w8(m, 0x80); lc.w8(m, 0x00)
    lc.v = True
    say(f'  MNX {"ABCD"[ch]}: Format test ff 55 aa 00 -> {lc.hx(fmt)};  regs {lc.hx(lc.r8(m, 16))}')
say('== A5 MNX broadcast')
lc.w8(MNXB, 0x03); lc.w8(MNXB, 0x80)
for ch in range(4):
    say(f'  MNX {"ABCD"[ch]}: {lc.hx(lc.r8(MNX[ch], 8))}')

say('== A7 MAM write-all init')
for i in (0, 1):
    lc.w8(wa(i) + 8, 0x04, 'SR'); lc.w8(wa(i) + 8, 0x04); lc.w8(wa(i) + 0xf, 0x08, 'TC')
say('   write-all check: SA <- 0x1a5b on chip a, 0x2c6d on chip b, then read every position')
lc.v = False
lc.wbe(wa(0), 0x1a5b, 2); lc.wbe(wa(1), 0x2c6d, 2)
bad = 0
for ch in range(4):
    row = []
    for path in range(4):
        for chip in (0, 1):
            v = lc.rbe(mam(ch, path, chip), 2)
            row.append('----' if v is None else f'{v:04x}')
            if v != (0x1a5b, 0x2c6d)[chip]:
                bad += 1
    say(f'   ch {"ABCD"[ch]} paths a..d (chip a, b): ' + ' '.join(row))
say(f'   -> {"all 32 follow the write-all address" if bad == 0 else f"{bad} of 32 differ"}')
lc.wbe(wa(0), 0, 2); lc.wbe(wa(1), 0, 2)
lc.v = True
say('   chD/d chip a:', lc.hx(lc.r8(mam(3, 3, 0), 16)), '| chip b:', lc.hx(lc.r8(mam(3, 3, 1), 16)))

say('== A8 MCG426')
lc.w8(MCG + 1, 0x04, 'CS = ENPHDET')
say('MCG', lc.hx(lc.r8(MCG, 4)))

say('== A9 MTB411')
lc.w8(MTB, 0x80, 'CD')
cd = lc.r8(MTB)[0]
apart = cd is not None and bool(cd & 0x80)
say(f'   CD reads {lc.hx([cd])} -> {"MTB411A" if apart else "MTB411"}')
lc.w8(MTB, 0x88 if apart else 0x00)
lc.w8(MTB + 1, 0, 'SS')
lc.wbe(MTB + 2, 0, 2, 'PE'); lc.wbe(MTB + 4, 0, 2, 'MD'); lc.wbe(MTB + 6, 0, 2, 'MA'); lc.wbe(MTB + 0x10, 0, 4, 'PO')
lc.wbe(MTB + 0x20, 0, 4, 'T1'); lc.wbe(MTB + 0x24, 0, 4, 'T2')
if apart:
    lc.wbe(MTB + 0x30, 0, 4, 'T3'); lc.wbe(MTB + 0x34, 0, 4, 'T4')
lc.wbe(MTB + 0x28, 0, 4, 'FD'); lc.w8(MTB + 0x2c, 0, 'DV')
lc.w8(MTB + 0x0e, 0, 'CLR'); lc.w8(MCG + 3, 0, 'MCG MC')
say('MTB', lc.hx(lc.r8(MTB, 0x40)))
st = lc.r8(MCG)[0]
say(f'MCG ST {st:02x} -> S2EDGE {(st >> 4) & 1} (T0 = {"250" if st & 0x10 else "500"} ps)')

say('== A10 digitizer input select')
say('   SDROV', lc.ser(0x34404000, 16))
if '--go-ser' in sys.argv:
    say('   HSY <- EDEEF5F6:', lc.ser(0x34416000, 32, 'EDEEF5F6', 0xa))
    say('   digitizerInSel <- 66:', lc.ser(0x34418000, 8, '66', 0xa))
say(f'errors: {lc.errors}')
lc.close()
