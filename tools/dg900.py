#!/usr/bin/env python3
"""dg900.py [USER@]COMPUTER[:/dev/usbtmcN] [COMMAND...]: a Rigol DG800/DG900 generator on another computer's USB, through ssh.
Without a command: what it is and what both outputs do. Commands go as they are, those with a ? print the answer.
"off" switches both outputs off. ":" or ":/dev/usbtmcN" alone is a generator on this computer's USB.

For the tests: class Generator. Its levels are volts with nothing connected, what a 1 Mohm input sees; a 50 ohm input gets
half of them. So whatever is connected, no more than these volts are there. Beyond Generator.limit it sets nothing.
That user must be allowed to open the device: a udev rule for vendor 1ab1, group plugdev."""
import base64, shlex, subprocess, sys

# There: a line is a command, "=" and its answer back; "B" and base64 is a command with binary data in it; "L" lets go of the generator
REMOTE = r'''
import base64, fcntl, os, sys, time
f = -1
def let_go():
    """after any command its front panel is locked: gives it back, and the USB to others, until the next command"""
    global f
    if f >= 0:
        try:
            fcntl.ioctl(f, 0x5b14)              # USBTMC488_IOCTL_GOTO_LOCAL
        except OSError:
            pass
        os.close(f)
        f = -1
def again():
    """after an error: what it did not answer would mix with the next command; and it may have left the USB for a moment"""
    global f
    if f < 0:
        return
    try:
        fcntl.ioctl(f, 0x5b02)                  # USBTMC_IOCTL_CLEAR
        return
    except OSError:
        pass
    os.close(f)
    f = -1
    for _ in range(20):
        time.sleep(0.5)
        try:
            f = os.open(sys.argv[1], os.O_RDWR)
            return
        except OSError:
            pass
for line in sys.stdin:
    line = line.rstrip("\n")
    r = ""
    try:
        if line == "L":
            let_go()
        else:
            if f < 0:
                f = os.open(sys.argv[1], os.O_RDWR)
            if line.startswith("B"):
                os.write(f, base64.b64decode(line[1:]))
            else:
                os.write(f, line[1:].encode() + b"\n")
                while "?" in line:
                    r += os.read(f, 4096).decode("ascii", "replace")
                    if r.endswith("\n"):
                        break
        print("=" + r.strip().replace("\n", " "), flush=True)
    except OSError as e:
        again()
        print("!" + str(e), flush=True)
let_go()
'''


class Generator:
    def __init__(self, where, limit=5.0):
        host, _, dev = where.partition(':')
        self.limit, self.on_now = limit, set()
        args = [sys.executable, '-u', '-c', REMOTE, dev or '/dev/usbtmc0']
        if host:
            args = ['ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=6', host, 'python3 ' + shlex.join(args[1:])]
        # a session of its own: Ctrl-C is for us, this is still needed to switch the outputs off
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, start_new_session=True)
        self.name = self.ask('*IDN?').split(',')[1]
        self.ask('*CLS;*OPC?')
        self.keyed = {x for x in (1, 2) if self.ask(f':SOUR{x}:MOD?') == 'ON'}
        self.stale, self.loaded = {1, 2}, False         # see _leave_points: it does not say whether its sine is a right one

    def __enter__(self):
        return self

    def __exit__(self, *_):
        try:
            self.off()
            for x in list(self.keyed):
                self._unkey(x)
            for x in (1, 2) if self.loaded else ():     # nobody is to find it with that quarter wave
                self._leave_points(x, 1, 0)
        finally:
            self.p.stdin.close()
            self.p.wait(10)

    def _line(self, text):
        self.p.stdin.write(text + '\n')
        self.p.stdin.flush()
        r = self.p.stdout.readline()
        if r[:1] != '=':
            raise RuntimeError(f'generator: {text[:60]}: {r.strip()[1:] or "no connection"}')
        return r[1:].strip()

    def ask(self, question):
        return self._line('?' + question)

    def cmd(self, *lines):
        """sets, and looks whether the generator took it"""
        for x in lines:
            self._line(' ' + x)
        e = self.ask(':SYST:ERR?')
        if not e.startswith(('0,', '+0,')):
            raise RuntimeError(f'generator: {"; ".join(lines)}: {e}')

    def _apply(self, out, shape, hz, lo, hi, phase=0):
        if not -self.limit <= lo < hi <= self.limit:
            raise ValueError(f'{lo} to {hi} V: beyond +-{self.limit} V')
        if out in self.keyed:
            self._unkey(out)
        self.cmd(f':OUTP{out}:LOAD INF', f':SOUR{out}:BURS OFF')
        if shape == 'SEQ':
            self.stale, self.loaded = {1, 2}, True      # that mode is for both
        elif out in self.stale:
            self._leave_points(out, hi - lo, (hi + lo) / 2)
        self.cmd(f':SOUR{out}:APPL:{shape} {hz:.10g},{hi - lo:.6g},{(hi + lo) / 2:.6g},{phase:g}')
        # what it made of that: it corrects without an error what does not go together
        got = [float(x) for x in self.ask(f':SOUR{out}:APPL?').strip('"').split(',')[1:4]]
        if abs(got[0] / hz - 1) > 1e-5 or abs(got[1] - hi + lo) > 0.002 * (hi - lo) + 1e-4 or abs(got[2] - (hi + lo) / 2) > 2e-3:
            self.off()
            raise RuntimeError(f'generator: asked for {shape} {hz:g} Hz, {lo} to {hi} V, it set {got}')

    def _leave_points(self, out, vpp, mid):
        """After loaded points its sine is a quarter of the wave, over and over, also when set again; right again after a square wave in
        between, but only if that is not the first thing after the points (each tried on the scope, firmware 00.02.06)"""
        for shape, v, m in (('SIN', vpp, mid), ('SQU', vpp, mid), ('SIN', vpp / 2, mid + vpp / 8), ('SIN', vpp, mid)):
            self.cmd(f':SOUR{out}:APPL:{shape} 1000,{v:.6g},{m:.6g},0')
        self.stale.discard(out)

    def sine(self, out, hz, lo, hi, phase=0):
        self._apply(out, 'SIN', hz, lo, hi, phase)

    def retune(self, out, hz):
        """another frequency for what is set, quicker than all of it again; its height stays, or this fails"""
        was = self.ask(f':SOUR{out}:APPL?').strip('"').split(',')
        self.cmd(f':SOUR{out}:FREQ {hz:.10g}')
        got = self.ask(f':SOUR{out}:APPL?').strip('"').split(',')
        if abs(float(got[1]) / hz - 1) > 1e-5 or got[2:4] != was[2:4]:
            self.off()
            raise RuntimeError(f'generator: asked for {hz:g} Hz, it went from {was} to {got}')

    def square(self, out, hz, lo, hi, phase=0):
        self._apply(out, 'SQU', hz, lo, hi, phase)

    def ramp(self, out, hz, lo, hi, symmetry=50, phase=0):
        self._apply(out, 'RAMP', hz, lo, hi, phase)
        self.cmd(f':SOUR{out}:FUNC:RAMP:SYMM {symmetry:g}')

    def pulse(self, out, hz, width, lo, hi, edge=None):
        """width and edges in s; without edge the fastest"""
        self._apply(out, 'PULS', hz, lo, hi)
        self.cmd(f':SOUR{out}:FUNC:PULS:TRAN ' + (f'{edge:.6g}' if edge else 'MIN'), f':SOUR{out}:FUNC:PULS:WIDT {width:.6g}')
        got = float(self.ask(f':SOUR{out}:FUNC:PULS:WIDT?'))
        if abs(got - width) > 1e-9 + width * 1e-5:
            raise RuntimeError(f'generator: a pulse of {width:g} s: it made {got:g}')

    def points(self, out, data, rate, lo, hi, edge=None):
        """data: 8 to 16384 numbers, 0 (lo) to 1 (hi), at rate points/s, over and over; from one to the next in edge s, by default
        the longest, 0.8 of a point. The other output goes into this mode too, with a wave of its own; sine() etc. end it for both"""
        if not 8 <= len(data) <= 16384 or min(data) < 0 or max(data) > 1:
            raise ValueError('points: 8 to 16384 from 0 to 1')
        # the guides have 0 to 3FFF; it takes signed 16-bit numbers, 0 the middle (seen on the scope, firmware 00.02.06)
        raw = b''.join(round(65534 * x - 32767).to_bytes(2, 'little', signed=True) for x in data)
        size = str(len(raw))
        self._apply(out, 'SEQ', min(rate, 30e6), lo, hi)        # APPLy takes no more, SRATe does
        self.cmd(f':SOUR{out}:FUNC:SEQ:SRAT {rate:.10g}', f':SOUR{out}:FUNC:SEQ:FILT INSE', f':SOUR{out}:FUNC:SEQ:EDGET {edge or 0.8 / rate:.6g}')
        self._line('B' + base64.b64encode(f':SOUR{out}:TRAC:DATA:DAC16 VOLATILE,END,#{len(size)}{size}'.encode() + raw + b'\n').decode())
        self.cmd()
        got = float(self.ask(f':SOUR{out}:FUNC:SEQ:SRAT?'))
        if abs(got / rate - 1) > 1e-6:
            raise RuntimeError(f'generator: {rate:g} points/s: it made {got:g}')

    def burst(self, out, cycles, period):
        """cycles of what is set, every period s"""
        self.cmd(f':SOUR{out}:BURS ON', f':SOUR{out}:BURS:MODE TRIG')   # on first: it takes no values without
        if self.ask(f':SOUR{out}:BURS:TRIG:SOUR?') != 'INT':            # and an error if it is that already
            self.cmd(f':SOUR{out}:BURS:TRIG:SOUR INT')
        self.cmd(f':SOUR{out}:BURS:NCYC {cycles}', f':SOUR{out}:BURS:INT:PER {period:.9g}')
        got = float(self.ask(f':SOUR{out}:BURS:INT:PER?')), float(self.ask(f':SOUR{out}:BURS:NCYC?'))
        if abs(got[0] / period - 1) > 1e-5 or got[1] != cycles:
            raise RuntimeError(f'generator: {cycles} cycles every {period:g} s: it made {got[1]:g} every {got[0]:g}')

    def key(self, out, kind, to, rate):
        """the generator's own keying of the sine() etc. that is set: between that and a second state, rate times a second there and back.
        kind and to: ASK and the other height, V peak to peak; FSK and the other frequency, Hz; PSK and the other phase, degrees"""
        if kind == 'ASK' and not 0 <= to <= 2 * self.limit:
            raise ValueError(f'{to} V peak to peak: beyond +-{self.limit} V')
        name = f':SOUR{out}:{kind}'
        other = name + {'ASK': ':AMPL', 'FSK': ':FREQ', 'PSK': ':PHAS'}[kind]
        self.keyed.add(out)
        self.cmd(name + ':STAT ON')
        if self.ask(name + ':SOUR?') != 'INT':
            self.cmd(name + ':SOUR INT')
        self.cmd(f'{other} {to:.10g}', f'{name}:INT:RATE {rate:.9g}')
        got = self.ask(f':SOUR{out}:MOD:TYPE?'), float(self.ask(other + '?')), float(self.ask(name + ':INT:RATE?'))
        if got[0] != kind or abs(got[1] - to) > 1e-5 * abs(to) + 1e-4 or abs(got[2] / rate - 1) > 1e-5:
            raise RuntimeError(f'generator: asked for {kind} to {to:g}, {rate:g} times a second, it set {got}')

    def _unkey(self, out):
        self.cmd(f':SOUR{out}:MOD OFF')
        self.keyed.discard(out)

    def let_go(self):
        """its front panel works again and its USB is free, until the next command here; it also does this when we are done"""
        self._line('L')

    def together(self):
        """both outputs start their waves at the same time; only after both are on, before it does nothing"""
        self.cmd(':SOUR1:PHAS:SYNC')

    def on(self, *outs):
        for x in outs:
            self.on_now.add(x)
            self.cmd(f':OUTP{x} ON')

    def off(self, *outs):
        """whatever went wrong before, and sure of it"""
        left = list(outs or (1, 2))
        for _ in range(3):
            for x in left[:]:
                try:
                    self._line(f' :OUTP{x} OFF')
                    if self.ask(f':OUTP{x}?') == 'OFF':
                        left.remove(x)
                        self.on_now.discard(x)
                except RuntimeError:
                    pass
        self._line(' *CLS')
        if left:
            raise RuntimeError(f'generator: output {left} IS STILL ON, switch it off by hand')


def main():
    if len(sys.argv) < 2 or sys.argv[1].startswith('-'):
        sys.exit(__doc__)
    g = Generator(sys.argv[1])
    try:
        for c in sys.argv[2:]:
            if c == 'off':
                g.off()
            elif '?' in c:
                print(f'{c} {g.ask(c)}')
            else:
                g.cmd(c)
        if not sys.argv[2:]:
            print(g.name)
            for n in (1, 2):
                print(f'output {n}: {g.ask(f":OUTP{n}?")}, load {float(g.ask(f":OUTP{n}:LOAD?")):.3g} ohm, {g.ask(f":SOUR{n}:APPL?")}, '
                      f'burst {g.ask(f":SOUR{n}:BURS?")}')
    finally:                                    # leaves the outputs as they are
        g.p.stdin.close()
        g.p.wait(10)


if __name__ == '__main__':
    main()
