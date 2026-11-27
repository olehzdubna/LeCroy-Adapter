# Emulate pp_probe (or blink) on Unicorn PPC32: fake 2661 UART, or 16550 with EMU_16550=1 (TX ready always;
# EMU_NOCTS=1 = never), MTC428 sig 0x96, buffers 0x1231..0x1234, mftb advanced by a fake clock, front-panel
# LED latch logged; machine checks not modelled (all probes succeed).
# Usage: python3 emu_pp.py pp_probe.bin .. [screen.png]
import os, sys, struct
sys.path.insert(0, sys.argv[2])   # directory holding unlzss.py (tools/)
from unlzss import unlzss
from unicorn import *
from unicorn.ppc_const import *
blob = bytes(unlzss(open(sys.argv[1], 'rb').read()))
addr, ln = struct.unpack('<II', blob[:8]); code = blob[8:8 + ln]
mu = Uc(UC_ARCH_PPC, UC_MODE_PPC32 | UC_MODE_BIG_ENDIAN)
mu.mem_map(0, 0x400000)
mu.mem_write(addr, code)
for base in (0x23490000, 0x28000000, 0x28800000, 0x29000000, 0x29800000, 0x34300000, 0x34800000,
             0x34200000, 0x30000000, 0x3440D000, 0x3440F000):
    mu.mem_map(base, 0x1000)
mu.mem_map(0x30400000, 0x50000)               # 65545 frame buffer, 640 x 480 x 8
mu.mem_write(0x34200000, b'\x08')            # status: TFT present, SHARP (bits 7..4 = 0)
vga = []
def on_vga(uc, access, a, size, value, _):
    vga.append((a - 0x30000000, value & 0xff))
mu.hook_add(UC_HOOK_MEM_WRITE, on_vga, begin=0x30000000, end=0x30000fff)
mu.mem_write(0x23490007, b'\x96')
for i, b in enumerate((0x28000000, 0x28800000, 0x29000000, 0x29800000)):
    mu.mem_write(b, struct.pack('>H', 0x1230 + i + 1))
nocts = os.environ.get('EMU_NOCTS') == '1'
u16550 = os.environ.get('EMU_16550') == '1'    # 0x3430_0000 bit 7 = 1: 16550 at byte stride
mu.mem_write(0x34300000, b'\x80' if u16550 else b'\x00')
mu.mem_write(0x34300082, b'\x00' if nocts else b'\x01')   # 2661 status: TxRDY (never, without CTS)
mu.mem_write(0x34300085, b'\x00' if nocts else b'\x60')   # 16550 LSR: THRE, TEMT
out = bytearray(); uart_writes = []; events = []; led = [0, None]
def ev(e):
    if not events or events[-1] != e: events.append(e)
def on_write(uc, access, a, size, value, _):
    if a == 0x34300080: out.append(value & 0xff); ev('[text]')
    elif 0x34300080 < a < 0x34300088: uart_writes.append((hex(a), hex(value))); ev('[uart setup]')
    if out.count(b'cycle ') >= 2: uc.emu_stop()
mu.hook_add(UC_HOOK_MEM_WRITE, on_write, begin=0x34300080, end=0x34300087)
def on_led(uc, access, a, size, value, _):
    if a == 0x3440D100: led[0] = value >> 7 & 1
    elif a == 0x3440D200: events.append('on' if led[0] else 'off')
    if events.count('on') >= 16: uc.emu_stop()      # blink codes 1+2+3+4, then heartbeats
mu.hook_add(UC_HOOK_MEM_WRITE, on_led, begin=0x3440D000, end=0x3440DFFF)
mu.hook_add(UC_HOOK_MEM_WRITE, lambda uc, ac, a, sz, v, _: ev('[vga]'), begin=0x30000000, end=0x30000fff)
tb = [0]
def on_mftb(uc, a, size, _):                  # mftb rD (both encodings of TBR 268)
    w, = struct.unpack('>I', uc.mem_read(a, 4))
    tb[0] = (tb[0] + 2000) & 0xffffffff
    uc.reg_write(UC_PPC_REG_0 + ((w >> 21) & 31), tb[0]); uc.reg_write(UC_PPC_REG_PC, a + 4)
for off in range(0, len(code), 4):             # hook only the mftb sites, so delay loops run at full speed
    if struct.unpack_from('>I', code, off)[0] & 0xfc1fffbf == 0x7c0c42a6:
        mu.hook_add(UC_HOOK_CODE, on_mftb, begin=addr + off, end=addr + off)
mu.hook_add(UC_HOOK_MEM_UNMAPPED, lambda uc, ac, a, sz, v, _: print('unmapped access', hex(a), 'pc', hex(uc.reg_read(UC_PPC_REG_PC))) or False)
try:
    mu.emu_start(addr, addr + 0x100000, count=3_000_000_000)
except UcError as e:
    print('stopped:', e, hex(mu.reg_read(UC_PPC_REG_PC)))
print('uart setup writes:', uart_writes[:6])
print('events:', ' '.join(events[:80]))
print(out.decode(errors='replace'))
print('65545 port writes:', len(vga), 'first:', [(hex(a), hex(v)) for a, v in vga[:4]], 'last:', [(hex(a), hex(v)) for a, v in vga[-8:]])
if len(sys.argv) > 3:                          # optional: save the frame buffer as a PNG
    from PIL import Image
    fb = bytes(mu.mem_read(0x30400000, 640 * 480))
    Image.frombytes('L', (640, 480), bytes(255 if x else 0 for x in fb)).save(sys.argv[3])
    print('screen saved to', sys.argv[3])
