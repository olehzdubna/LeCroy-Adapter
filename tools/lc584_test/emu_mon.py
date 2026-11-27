# Emulate monitor.S on Unicorn PPC32 with a fake 16550 at 0x3430_0080 that types a scripted session: each
# input line is sent once the monitor has printed its "> " prompt (or its "any key stops" line, for the
# "lx" loops). 0x2F00_0000 is a no-answer window: any access there clears the probe flag at 0x140,
# as the boot's machine-check handler does on a bus error.
# mfspr of DBAT0U..DBAT3L returns the boot's values (docs/02), so 0x5000_0000 has no BAT. MTC428 signature 0x96 at 0x2349_0007.
# With EMU_PTY=file the fake 16550 is a pseudo-terminal instead (its name written to file), to test mon.py.
# Usage: python3 emu_mon.py monitor.bin .. [screen.png]
import os, sys, struct
sys.path.insert(0, sys.argv[2])   # directory holding unlzss.py (tools/)
from unlzss import unlzss
from unicorn import *
from unicorn.ppc_const import *

def srec(addr, data, entry):
    """S3 records for data at addr, then S7 with the entry address."""
    out = []
    for k in range(0, len(data), 16):
        body = struct.pack('>BI', len(data[k:k + 16]) + 5, addr + k) + data[k:k + 16]
        out.append('S3' + body.hex().upper() + '%02X' % (~sum(body) & 0xFF))
    body = struct.pack('>BI', 5, entry)
    out.append('S7' + body.hex().upper() + '%02X' % (~sum(body) & 0xFF))
    return out

def elf_symbol(obj, name):
    """Value of a symbol in a big-endian ELF32 object (the .o next to the .bin)."""
    b = open(obj, 'rb').read()
    shoff, = struct.unpack_from('>I', b, 0x20)
    shentsize, shnum = struct.unpack_from('>HH', b, 0x2E)
    secs = [struct.unpack_from('>IIIIIIIIII', b, shoff + i * shentsize) for i in range(shnum)]
    for sh in secs:
        if sh[1] == 2:                                     # SHT_SYMTAB; sh_link = its string table
            strs = secs[sh[6]][4]
            for k in range(sh[4], sh[4] + sh[5], 16):
                st_name, st_value = struct.unpack_from('>II', b, k)
                if b[strs + st_name:].split(b'\0', 1)[0] == name.encode():
                    return st_value
    raise KeyError(name)

EXC_CATCH = 0x4000000 - 0x100000 + elf_symbol(os.path.splitext(sys.argv[1])[0] + '.o', 'exc_catch')
prog = struct.pack('>II', 0x38630001, 0x4E800020)          # addi r3,r3,1 ; blr
# A fake firmware main loop for the hook test: 0x200000 calls fn 0x200100 forever (r31 counts the passes);
# fn has a firmware-style prologue (stwu, mflr, stw r30, lis r30) and returns 7.
fake_loop = struct.pack('>4I', 0x3BE00000, 0x480000FD, 0x3BFF0001, 0x4BFFFFF8)
fake_fn = struct.pack('>11I', 0x9421FFF0, 0x7C0802A6, 0x93C10008, 0x3FC00032, 0x90010014, 0x80010014,
                      0x7C0803A6, 0x83C10008, 0x38210010, 0x38600007, 0x4E800020)
SCRIPT = ['?', 'rb 23490000 10', 'rh 28000000 3', 'rw 2F000000 2', 'wb 2F000000 1', 'rw 4FFFFFFC 2',
          'wb 50000000 1', 'fw 50000000 1 0', 'lb 50000000',
          'ww 0x100000 12345678 9abcdef0', 'rw 100000 2', 'fb 200000 8 5a', 'rb 200000 9',
          'rb 2349\x7f\x7f\x7f\x7f23490007', 'lb 23490007', 'x', 'lw 2F000000 1', 'x',
          'S30900100000FFFFFFFF00',                          # bad checksum
          *srec(0x100000, prog, 0x100000), 'g 100000 41', 'g', 'c', 'c 1 2', 'k 100000 8', 'k 50000000 4', 'rw 144',
          f'g {EXC_CATCH:x} 700 12345678', 'rw 144',     # exc_catch called the way the boot would
          'e', 'n 100000 5', 'x', 'e', 'v', 'v 0', 'rb 23490007', 'v 1',
          'zz', 'rb',
          *srec(0x200000, fake_loop, 0x200000), *srec(0x200100, fake_fn, 0x200000), 'h 200100', 'h 200100',
          'g 200000', 'x', 'rw 200100 4', 'q', 'x', 'q', 'x', 'e', '']

blob = bytes(unlzss(open(sys.argv[1], 'rb').read()))
addr, ln = struct.unpack('<II', blob[:8]); code = blob[8:8 + ln]
mu = Uc(UC_ARCH_PPC, UC_MODE_PPC32 | UC_MODE_BIG_ENDIAN)
mu.mem_map(0, 0x4000000)                     # 64 MB DRAM, as on the scope
mu.mem_write(addr, code)
mu.mem_write(0x144, struct.pack('>I', 0x4000000))
mu.mem_write(0xC0, struct.pack('>I', 0x4E800020))   # boot service 0xc0 (exception callback): a blr without the boot
if os.environ.get('EMU_BOOT'):                # the boot's RAM image at 0, so its loader routines can be called
    mu.mem_write(0, open(os.environ['EMU_BOOT'], 'rb').read())
    mu.mem_write(0x144, struct.pack('>I', 0x4000000))
for base in (0x23490000, 0x28000000, 0x34800000, 0x34200000, 0x30000000, 0x3440D000, 0x3440F000):
    mu.mem_map(base, 0x1000)
mu.mem_map(0x30400000, 0x50000)               # 65545 frame buffer, 640 x 480 x 8
mu.mem_write(0x34200000, b'\xF7')            # as on the user's scope: no TFT
mu.mem_write(0x23490007, b'\x96')
mu.mem_write(0x28000000, struct.pack('>HHH', 0xFE00, 0x7D00, 0x1234))

out = bytearray(); rx = bytearray(); script = list(SCRIPT); quiet = [0]; regs = {}
def uart_read(uc, off, size, _):
    if off == 0:
        return 0x80                            # 0x3430_0000 bit 7: 16550 family
    if off == 0x80 and rx:
        return rx.pop(0)
    if off == 0x85 and pty:                    # LSR from the pseudo-terminal
        try:
            rx.extend(os.read(pty[0], 64))
        except BlockingIOError:
            pass
        return 0x60 | (1 if rx else 0)
    if off == 0x85:                            # LSR: THRE, TEMT, data ready
        quiet[0] += 1
        if not rx and script and (out.endswith(b'> ') or out.endswith(b'stops\r\n') and quiet[0] > 3
                                  or quiet[0] > 20000):    # a running program (the hook test) polls quietly
            rx.extend(script.pop(0).encode() + b'\r'); quiet[0] = 0
        if not rx and not script and out.endswith(b'> '):
            uc.emu_stop()
        return 0x60 | (1 if rx else 0)
    return regs.get(off, 0)
def uart_write(uc, off, size, value, _):
    if off == 0x80 and not regs.get(0x83, 0) & 0x80:
        out.append(value & 0xFF); quiet[0] = 0
        if pty:
            os.write(pty[0], bytes([value & 0xFF]))
    else:
        regs[off] = value & 0xFF
pty = []
if os.environ.get('EMU_PTY'):
    import pty as ptymod, tty
    m, sl = ptymod.openpty(); tty.setraw(sl); os.set_blocking(m, False); pty.append(m)
    open(os.environ['EMU_PTY'], 'w').write(os.ttyname(sl))
mu.mmio_map(0x34300000, 0x1000, uart_read, None, uart_write, None)
berr = [0]
def no_answer_read(uc, off, size, _):
    uc.mem_write(0x140, b'\0\0\0\0'); berr[0] += 1; return 0xFF
def no_answer_write(uc, off, size, value, _):
    uc.mem_write(0x140, b'\0\0\0\0'); berr[0] += 1
mu.mmio_map(0x2F000000, 0x1000, no_answer_read, None, no_answer_write, None)
mu.mem_map(0x4FFFF000, 0x2000)                # unmapped by the BATs: any access is a test failure
mu.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, lambda uc, ac, a, sz, v, _: print('ACCESS WITHOUT BAT', hex(a)),
            begin=0x4FFFF000, end=0x50000FFF)
DBAT = {536: 0x00001FFE, 537: 0x00000012, 538: 0x20001FFE, 539: 0x2000002A,
        540: 0x30001FFE, 541: 0x3000002A, 542: 0xA0001FFE, 543: 0xA000002A}
def on_mfspr(uc, a, size, _):
    w, = struct.unpack('>I', uc.mem_read(a, 4))
    spr = ((w >> 16) & 31) | ((w >> 11) & 31) << 5
    uc.reg_write(UC_PPC_REG_0 + ((w >> 21) & 31), DBAT[spr]); uc.reg_write(UC_PPC_REG_PC, a + 4)

tb = [0]
def on_mftb(uc, a, size, _):                  # mftb rD (both encodings of TBR 268)
    w, = struct.unpack('>I', uc.mem_read(a, 4))
    tb[0] = (tb[0] + 2000) & 0xffffffff
    uc.reg_write(UC_PPC_REG_0 + ((w >> 21) & 31), tb[0]); uc.reg_write(UC_PPC_REG_PC, a + 4)
for base in (addr, 0x4000000 - 0x100000):     # the load address and the monitor's copy in the top MB
    for off in range(0, len(code), 4):         # hook only the mftb/mfspr sites, so loops run at full speed
        w = struct.unpack_from('>I', code, off)[0]
        if w & 0xfc1fffbf == 0x7c0c42a6:
            mu.hook_add(UC_HOOK_CODE, on_mftb, begin=base + off, end=base + off)
        if w & 0xfc0007fe == 0x7c0002a6 and (((w >> 16) & 31) | ((w >> 11) & 31) << 5) in DBAT:
            mu.hook_add(UC_HOOK_CODE, on_mfspr, begin=base + off, end=base + off)
mu.hook_add(UC_HOOK_MEM_UNMAPPED, lambda uc, ac, a, sz, v, _: print('unmapped access', hex(a), 'pc', hex(uc.reg_read(UC_PPC_REG_PC))) or False)
try:
    mu.emu_start(addr, addr + 0x100000, count=3_000_000_000)
except UcError as e:
    print('stopped:', e, hex(mu.reg_read(UC_PPC_REG_PC)))
print(out.decode(errors='replace'))
print('--- script lines left:', len(script), ' no-answer accesses:', berr[0])
if len(sys.argv) > 3:                          # optional: save the frame buffer as a PNG
    from PIL import Image
    fb = bytes(mu.mem_read(0x30400000, 640 * 480))
    Image.frombytes('L', (640, 480), bytes(255 if x else 0 for x in fb)).save(sys.argv[3])
    print('screen saved to', sys.argv[3])
