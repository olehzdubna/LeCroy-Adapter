#!/usr/bin/env python3
"""ask.py [ADDRESS [COMMAND...]]: instruments on this computer's GPIB adapter (linux-gpib, see install.sh).
Without an address: who is on the bus. With one: what it is. Commands go as they are; those with a ? print the answer.
An address is 7, or 3.3 with a secondary one: the modules of a VXI rack have such (the rack's controller is 3.0).
"-" as the command: for programs (tools/hp8657.py); a line in is a command, a line out "=" and the answer or "!" and what went wrong.
At the end the instrument gets its front panel back."""
import ctypes, sys

BAD, END = 0x8000, 0x2000
NO_SAD, ALL_SAD, SAD = 0, -1, 0x60
T3s = 12


class Bus:
    def __init__(self, board=0):
        self.lib = ctypes.CDLL('libgpib.so.0')
        self.lib.ThreadIbcntl.restype = ctypes.c_long
        self.lib.gpib_error_string.restype = ctypes.c_char_p
        for name in ('ibwrt', 'ibrd'):
            getattr(self.lib, name).argtypes = [ctypes.c_int, ctypes.c_void_p, ctypes.c_long]
        self.board = board
        self.check(self.lib.ibsic(board), 'the adapter')        # the computer takes the bus
        self.check(self.lib.ibsre(board, 1), 'the adapter')

    def check(self, status, what):
        if status & BAD:
            raise OSError(f'{what}: {self.lib.gpib_error_string(self.lib.ThreadIberr()).decode()}')

    def listeners(self):
        found = []
        for a in range(1, 31):
            yes = ctypes.c_short(0)
            self.check(self.lib.ibln(self.board, a, ALL_SAD, ctypes.byref(yes)), f'address {a}')
            if not yes.value:
                continue
            self.check(self.lib.ibln(self.board, a, NO_SAD, ctypes.byref(yes)), f'address {a}')
            if yes.value:
                found.append(str(a))
                continue
            for s in range(31):
                self.check(self.lib.ibln(self.board, a, SAD + s, ctypes.byref(yes)), f'address {a}.{s}')
                if yes.value:
                    found.append(f'{a}.{s}')
        return found

    def open(self, address):
        primary, dot, secondary = str(address).partition('.')
        d = self.lib.ibdev(self.board, int(primary), SAD + int(secondary) if dot else NO_SAD, T3s, 1, 0)
        if d < 0:
            raise OSError(f'address {address}: cannot be opened')
        return Instrument(self, d, address)


class Instrument:
    def __init__(self, bus, d, address):
        self.bus, self.d, self.what = bus, d, f'address {address}'

    def write(self, text):
        data = text.encode('latin-1') + b'\n'
        self.bus.check(self.bus.lib.ibwrt(self.d, data, len(data)), self.what)

    def read(self, most=65536):
        b, r = ctypes.create_string_buffer(4096), b''
        while len(r) < most:
            status = self.bus.lib.ibrd(self.d, b, len(b))
            r += b.raw[:max(self.bus.lib.ThreadIbcntl(), 0)]
            self.bus.check(status, self.what)
            if status & END:
                break
        return r.decode('latin-1').strip()

    def do(self, text):
        """a command; the answer if it is one with a ?"""
        self.write(text)
        return self.read() if '?' in text else ''

    def close(self):
        self.bus.lib.ibloc(self.d)      # its front panel works again
        self.bus.lib.ibonl(self.d, 0)


def identity(bus, address):
    """*IDN? of IEEE 488.2; ID? of many older ones. Old ones without either may take the letters for commands: look at the manual first"""
    for question in ('*IDN?', 'ID?'):
        i = bus.open(address)
        try:
            answer = i.do(question)
            if answer:
                return answer
        except OSError:
            pass                        # no clear message here: many instruments reset all their settings on it (HP 8657B)
        finally:
            i.close()
    return 'there, but it answers neither *IDN? nor ID?'


def main():
    if sys.argv[1:2] in (['-h'], ['--help']):
        print(__doc__)
        return
    bus = Bus()
    if len(sys.argv) < 2:
        found = bus.listeners()
        print('addresses: ' + ' '.join(found) if found else 'nobody on the bus: instrument on, cable in, its interface set to GPIB?')
    elif len(sys.argv) == 2:
        print(identity(bus, sys.argv[1]))
    else:
        i = bus.open(sys.argv[1])
        try:
            if sys.argv[2:] == ['-']:
                for c in sys.stdin:
                    try:
                        print('=' + i.do(c.rstrip('\n')), flush=True)
                    except OSError as e:
                        print(f'!{e}', flush=True)
            else:
                for c in sys.argv[2:]:
                    answer = i.do(c)
                    if '?' in c:
                        print(answer)
        finally:
            i.close()


if __name__ == '__main__':
    try:
        main()
    except OSError as e:
        sys.exit(f'ask.py: {e}')
