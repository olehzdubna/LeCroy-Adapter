# LC584 serial monitor — loaded by the LC584 boot monitor from floppy (A:\LECROY_P\*.BIN), like pp_probe.
# Entry 0x00040000, MSR from boot = 0xB030 (IR/DR on), boot BATs: DRAM cached, 0x2000_0000 / 0x3000_0000
# uncached+guarded, 1:1 (docs/02).
#
# RS-232 115200 8N1 (9600 on a 2661), no handshake (2661 or 16550, picked as in pp_probe). Every line typed is echoed, also on
# the screen (80 x 30 console that wraps to the top and clears each new row). Numbers are hex; b/h/w = byte,
# halfword, word. Every access goes through the boot's machine-check probe, so a bus error is reported and
# never crashes the monitor. Addresses that no data BAT maps are refused: there the access would take a DSI
# exception, and the boot handles that by restarting (seen on the scope with rw 50000000). The boot's DBATs
# (docs/02, read back on the scope): 0000_0000, 2000_0000, 3000_0000, A000_0000, 256 MB each.
#   rb|rh|rw addr [n]        read n items (default 1), 16 bytes per line; "--" = bus error
#   wb|wh|ww addr v [v ...]  write values to consecutive addresses
#   fb|fh|fw addr n v        fill n items with v
#   lb|lh|lw addr [v]        read (or write v) in a loop until a key arrives, for scope triggering
#   g [addr [a0 .. a7]]      call addr with r3..r10 = a0..a7 and r2/r13 as set by "c" (default addr: the last
#                            S-record entry, else 0x0010_0000); prints the returned r3
#   n [addr [a0 .. a7]]      like g, but again and again with MSR EE on during each call, until a key arrives
#   v [0|1]                  monitor output on the screen off / on (the firmware's display_init takes it over)
#   h [addr]                 hook a function the firmware's main loop calls on every pass (default 0x1a7c9c, the
#                            9.3.0 user-event check called by main_loop 0x19e9dc): while the firmware runs, a key
#                            on RS-232 pauses it there and opens this prompt, with its interrupts still on
#   q                        resume the firmware paused by the hook
#   e                        the last exception caught, or why the last "n" stopped (kept in the state, so it
#                            survives when nobody was listening on RS-232)
#   c [r2 r13]               show or set the r2/r13 that "g" passes (small-data bases; default: the LC584
#                            9.3.0 firmware's, 0x0030_B350 / 0x0034_9B10, from its _start)
#   k addr n                 32-bit sum of the n bytes at addr (n a multiple of 4), to check a loaded image
#   u addr n                 receive n raw bytes into addr (no echo; gives up after 5 s without data);
#                            mon.py upload/fwload use it: 115200 baud = about 11 KB/s
#   S0..S9                   Motorola S-records (not echoed, no prompt); S7/S8/S9 prints a load summary
# A key stops a long read. Backspace/DEL edit, Ctrl-C drops the line. tools/lc584_test/mon.py loads binaries.
#
# Memory: at start the monitor copies itself to the top 1 MB of DRAM (DRAM size from RAM 0x144, as the boot
# measured it) and lowers 0x144 by that 1 MB. It keeps the true size at RAM 0x14C (marker "LCMN" at 0x148,
# neither word is used by the boot or the firmware), so a chain-loaded monitor takes the same slot. The scope firmware takes its heap from the end of its BSS up to
# that size (0x2f7fb8), so firmware code loaded at 0x0004_0000 and called with "g" never reaches the monitor.
# In the top MB: code at +0, stack down from +0xF_0000, state from +0xF_0000. The banner prints the address.
# Programs for "g" are called with the EABI: keep r1 and r14..r31 (the monitor saves r14..r31 anyway), return
# with blr.
#
# Exceptions: the monitor registers exc_catch with boot service 0xc0 at start and again before each "g". The
# boot's exception path (vector -> 0x14dc -> 0x2bb0) prints "vect=.. pc=.." to the Centronics latch, calls the
# callback, and only spins into a watchdog reset if it returns. exc_catch never returns: it prints the vector,
# pc, SRR1, DAR, DSISR, r0..r3 and a short backtrace, then goes back to the prompt with a fresh stack. A hang
# without an exception (an endless loop in called code) still needs a reset.
# An access outside the BATs is a 603e TLB miss (0x1000 instruction, 0x1100 load, 0x1200 store), handled on the
# shadow registers r0..r3; the boot's path then saves the wrong r0 as the vector. So exc_register also puts
# small stubs at those three vectors that record the vector and DMISS/IMISS in the monitor's state first.
#
# Front-panel LED, as pp_probe: 1 started, 2 RS-232 set up (5: no chip), 3 screen (6: no 65545),
# 4 banner sent (7: no RS-232 output); then the LED toggles every 0.5 s while the monitor waits for input.
# The program uses no absolute relocations: tools/lc584_test/build.py copies .text as is.

        .set    SCR_WRAP,   0               # the console wraps to the top row ...
        .set    SCR_CLEAR_LF, 1             # ... and clears each new row
        .set    LINE_LO,    0x0200          # line buffer at RESULTS + 0x200
        .set    LINE_MAX,   120
        .set    MON_LO,     0x0300          # +0 entry, +4 data records, +8 bytes, +12 errors (S-records); +16 r2, +20 r13,
                                            # +32..+63 g arguments, +96 exc_catch busy flag,
                                            # +112 TLB-miss vector, +116 DMISS, +120 IMISS (written by tlb_stub),
                                            # +128 last event (1 exception, 2 "n" stopped by a key), +132 vector / key,
                                            # +136 pc / calls, +140 SRR1, +144 DAR or miss address, +148 r1,
                                            # +152 exceptions caught so far, +160..+231 r14..r31 at the fault
        .set    HOOK_LO,    0x0400          # fw_hook: +0 UART base, +4 status offset, +8 RX mask, +12 paused stack,
                                            # +16..+47 trampoline, +48 paused flag, +52 hooked address, +64 r14..r20
        .set    MON_SIZE_HI, 0x0010         # the monitor's share at the top of DRAM: 1 MB
        .set    MON_STATE_HI, 0x000F        # stack top and state at +0xF_0000
        .set    DRAM_MAGIC, 0x4C434D4E      # "LCMN" at RAM 0x148: 0x14C holds the true DRAM size
        .set    FW_R2,      0x0030B350      # LC584 9.3.0 firmware _start: r2 (SDA2) and r13 (SDA)
        .set    FW_R13,     0x00349B10
        .set    TICKS_BLINK, 4000000        # heartbeat: LED toggles every 0.5 s while waiting for input
        .set    DEFAULT_GO, 0x0010          # "g" without an address before any S-record entry: 0x0010_0000

        .include "lc584_defs.inc"       # shared constants, MFTBL and PRINT

        .text
        .globl  _start
_start:
        mfmsr   %r3
        rlwinm  %r3, %r3, 0, 17, 15     # clear EE (0x8000): no interrupts
        mtmsr   %r3
        isync
        bl      1f                      # r3 = where this copy runs
1:      mflr    %r3
        addi    %r3, %r3, _start - 1b
        lwz     %r5, 0x144(0)           # DRAM size from the boot (0: 8 MB, as the firmware assumes)
        cmpwi   %r5, 0
        bne     2f
        lis     %r5, 0x0080
2:      lwz     %r6, 0x148(0)           # a monitor already ran: it left the true size at 0x14C
        lis     %r7, DRAM_MAGIC@h
        ori     %r7, %r7, DRAM_MAGIC@l
        cmplw   %r6, %r7
        bne     4f
        lwz     %r5, 0x14C(0)
4:      stw     %r7, 0x148(0)
        stw     %r5, 0x14C(0)
        addis   %r5, %r5, -MON_SIZE_HI  # r5 = home: always the same top 1 MB
        stw     %r5, 0x144(0)           # the firmware's DRAM size now ends below the monitor
        li      %r6, (code_end - _start + 3) / 4
        mtctr   %r6
        addi    %r6, %r3, -4
        addi    %r7, %r5, -4
3:      lwzu    %r8, 4(%r6)
        stwu    %r8, 4(%r7)
        bdnz    3b
        mr      %r3, %r5
        li      %r4, code_end - _start
        bl      flush_range
        addi    %r5, %r5, high - _start
        mtctr   %r5
        bctr                            # continue in the copy

high:   bl      1f
1:      mflr    %r3
        addi    %r3, %r3, _start - 1b   # r3 = base of this copy
        addis   %r28, %r3, MON_STATE_HI # r28 = state base
        addi    %r1, %r28, -16          # stack below it
        lis     %r20, WDOG_HI           # r20 = watchdog address
        lis     %r4, DEFAULT_GO
        stw     %r4, MON_LO(%r28)
        lis     %r4, FW_R2@ha
        addi    %r4, %r4, FW_R2@l
        stw     %r4, MON_LO + 16(%r28)
        lis     %r4, FW_R13@ha
        addi    %r4, %r4, FW_R13@l
        stw     %r4, MON_LO + 20(%r28)
        li      %r4, 0
        stw     %r4, MON_LO + 96(%r28)
        stw     %r4, MON_LO + 112(%r28)
        stw     %r4, MON_LO + 128(%r28)
        stw     %r4, MON_LO + 152(%r28)
        stw     %r4, HOOK_LO + 48(%r28)
        stw     %r4, HOOK_LO + 52(%r28)
        bl      exc_register
        bl      srec_reset
        li      %r18, 0                 # r18 = heartbeat LED state
        li      %r3, 1                  # LED checkpoints, as pp_probe
        bl      blink
        bl      uart_init               # r19 = UART base, or 0 if absent
        li      %r3, 2
        cmpwi   %r19, 0
        bne     1f
        li      %r3, 5
1:      bl      blink
        bl      vga_init
        lwz     %r6, SCR_LO + 8(%r28)
        li      %r3, 3
        cmpwi   %r6, 0
        bne     1f
        li      %r3, 6
1:      bl      blink
        PRINT   "\r\n\r\nLC584 monitor (tools/lc584_test/monitor.S) "
        PRINT_BUILD
        PRINT   ", ? = help\r\n"
        PRINT   "uart="
        mr      %r3, %r15
        li      %r4, 1
        bl      puthex
        PRINT   " 34300000="
        mr      %r3, %r14
        li      %r4, 2
        bl      puthex
        PRINT   " monitor at "
        bl      1f
1:      mflr    %r3
        addi    %r3, %r3, _start - 1b
        li      %r4, 8
        bl      puthex
        PRINT   ", RAM 0x144 = "
        lwz     %r3, 0x144(0)
        li      %r4, 8
        bl      puthex
        PRINT   " of "
        lwz     %r3, 0x14C(0)
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        li      %r3, 4
        cmpwi   %r19, 0
        bne     1f
        li      %r3, 7
1:      bl      blink

# Main loop. The command handlers are not subroutines: each ends with "b prompt". Registers r21..r27,
# r29..r31 are free here (PRINT and puthex keep them); probe/probe_write take r23 = address, r24 = size.
prompt:
        PRINT   "> "
cmd:    bl      getline                 # r21 = line (lower case, NUL-terminated), r22 = length
        mr      %r29, %r21              # r29 = parse pointer
        lbz     %r3, 0(%r29)
        cmpwi   %r3, 's'
        bne     1f
        bl      srec                    # r3 = 1: print a prompt (end record or error)
        cmpwi   %r3, 0
        beq     cmd
        b       prompt
1:      PRINT   "\r\n"                  # the CR that ended the line was not echoed
        lbz     %r3, 0(%r29)
        cmpwi   %r3, 0
        beq     prompt
        cmpwi   %r3, '?'
        beq     do_help
        addi    %r29, %r29, 1
        cmpwi   %r3, 'g'
        beq     do_go
        cmpwi   %r3, 'c'
        beq     do_ctx
        cmpwi   %r3, 'k'
        beq     do_sum
        cmpwi   %r3, 'u'
        beq     do_upload
        cmpwi   %r3, 'n'
        beq     do_loopcall
        cmpwi   %r3, 'v'
        beq     do_screen
        cmpwi   %r3, 'e'
        beq     do_event
        cmpwi   %r3, 'h'
        beq     do_hook
        cmpwi   %r3, 'q'
        beq     do_resume
        lbz     %r4, 0(%r29)            # size letter
        addi    %r29, %r29, 1
        li      %r24, 1
        cmpwi   %r4, 'b'
        beq     2f
        li      %r24, 2
        cmpwi   %r4, 'h'
        beq     2f
        li      %r24, 4
        cmpwi   %r4, 'w'
        bne     bad
2:      cmpwi   %r3, 'r'
        beq     do_read
        cmpwi   %r3, 'w'
        beq     do_write
        cmpwi   %r3, 'f'
        beq     do_fill
        cmpwi   %r3, 'l'
        beq     do_loop
bad:    PRINT   "?? (? = help)\r\n"
        b       prompt

do_help:
        PRINT   "LC584 monitor "
        PRINT_BUILD
        PRINT   "\r\nhex numbers; b/h/w = byte/halfword/word; all accesses bus-error protected\r\n"
        PRINT   "data BATs: 0-0FFFFFFF 20000000-3FFFFFFF A0000000-AFFFFFFF; others refused\r\n"
        PRINT   "  rb|rh|rw addr [n]       read n items (default 1), -- bus error, .. no BAT\r\n"
        PRINT   "  wb|wh|ww addr v [v..]   write values to consecutive addresses\r\n"
        PRINT   "  fb|fh|fw addr n v       fill n items with v\r\n"
        PRINT   "  lb|lh|lw addr [v]       read (or write v) in a loop until a key\r\n"
        PRINT   "  g [addr [a0..a7]]       call addr, r3..r10 = a0..a7 (default: S-record entry)\r\n"
        PRINT   "  n [addr [a0..a7]]       call again and again with interrupts on, until a key\r\n"
        PRINT   "  c [r2 r13]              show/set r2, r13 for g (default: LC584 9.3.0 firmware)\r\n"
        PRINT   "  v [0|1]                 monitor output on the screen off/on\r\n"
        PRINT   "  e                       last exception, or why the last n stopped\r\n"
        PRINT   "  h [addr]                hook the firmware main loop (default 1a7c9c): a key pauses\r\n"
        PRINT   "  q                       resume the paused firmware\r\n"
        PRINT   "  k addr n                32-bit sum of n bytes (n multiple of 4)\r\n"
        PRINT   "  u addr n                receive n raw bytes (mon.py upload)\r\n"
        PRINT   "  S0..S9 lines            Motorola S-records, not echoed; S7/8/9 = summary\r\n"
        PRINT   "the monitor lives in the top 1 MB of DRAM; RAM 0x144 is lowered to exclude it\r\n"
        b       prompt

# rX addr [n]: dump n items, 16 bytes per line
do_read:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        bl      get_hex
        mr      %r25, %r3               # r25 = items left
        cmpwi   %r4, 0
        bne     1f
        li      %r25, 1
1:      cmpwi   %r25, 0
        beq     prompt
        li      %r27, 16
        divwu   %r27, %r27, %r24        # r27 = items per line
        li      %r26, 0                 # r26 = items on this line
2:      cmpwi   %r26, 0
        bne     3f
        mr      %r3, %r23
        li      %r4, 8
        bl      puthex
        PRINT   ":"
3:      PRINT   " "
        bl      mprobe
        cmpwi   %r9, 0
        ble     4f
        mr      %r3, %r8
        slwi    %r4, %r24, 1
        bl      puthex
        b       5f
4:      li      %r31, '-'               # bus error: "--" in the width of the item
        beq     40f
        li      %r31, '.'               # no data BAT: ".."
40:     slwi    %r30, %r24, 1
41:     mr      %r3, %r31
        bl      putc
        addic.  %r30, %r30, -1
        bne     41b
5:      add     %r23, %r23, %r24
        addi    %r26, %r26, 1
        addic.  %r25, %r25, -1
        beq     7f
        cmpw    %r26, %r27
        blt     2b
        PRINT   "\r\n"
        li      %r26, 0
        bl      uart_getc               # a key stops the dump
        cmpwi   %r3, -1
        beq     2b
        PRINT   "(stopped)\r\n"
        b       prompt
7:      PRINT   "\r\n"
        b       prompt

# wX addr v [v ...]
do_write:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        mr      %r30, %r3               # start, for the cache sync
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
1:      mr      %r8, %r3
        bl      mprobe_write
        cmpwi   %r9, 0
        ble     werr
        add     %r23, %r23, %r24
        bl      get_hex
        cmpwi   %r4, 0
        bne     1b
        bl      dram_sync
        b       prompt
werr:   cmpwi   %r9, 0                  # r9 = 0 bus error, -1 no data BAT
        beq     1f
        PRINT   "no data BAT for "
        b       2f
1:      PRINT   "bus error at "
2:
        mr      %r3, %r23
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# fX addr n v
do_fill:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r25, %r3
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r26, %r3
        cmpwi   %r25, 0
        beq     prompt
        mr      %r30, %r23              # start, for the cache sync
1:      li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        mr      %r8, %r26
        bl      mprobe_write
        cmpwi   %r9, 0
        ble     werr
        add     %r23, %r23, %r24
        addic.  %r25, %r25, -1
        bne     1b
        bl      dram_sync
        b       prompt

# dram_sync: after writes to r30 .. r23 (exclusive), sync the caches if that is DRAM (DBAT0, below
# 0x1000_0000), so code written with w/f can run. I/O addresses are uncached and need nothing.
dram_sync:
        lis     %r3, 0x1000
        cmplw   %r30, %r3
        bgelr
        mr      %r3, %r30
        subf    %r4, %r30, %r23
        b       flush_range

# lX addr [v]: read (or write v) back to back until a key arrives (checked every 1024 accesses), then
# print the counts. Each access is followed by a watchdog write, as in pp_probe.
do_loop:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        bl      bat_check
        cmpwi   %r9, 0
        li      %r9, -1
        beq     werr
        bl      get_hex
        mr      %r26, %r3               # value to write
        mr      %r31, %r4               # r31 != 0: write
        li      %r25, 0                 # ok count
        li      %r27, 0                 # bus errors
        li      %r30, 0                 # last data
        li      %r22, 0                 # accesses since the last key check
        PRINT   "looping, any key stops\r\n"
1:      li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        cmpwi   %r31, 0
        beq     2f
        mr      %r8, %r26
        bl      probe_write
        b       3f
2:      bl      probe
3:      cmpwi   %r9, 0
        beq     4f
        addi    %r25, %r25, 1
        mr      %r30, %r8
        b       5f
4:      addi    %r27, %r27, 1
5:      addi    %r22, %r22, 1
        andi.   %r6, %r22, 0x3FF
        bne     1b
        bl      uart_getc
        cmpwi   %r3, -1
        beq     1b
        PRINT   "ok="
        mr      %r3, %r25
        li      %r4, 8
        bl      puthex
        PRINT   " berr="
        mr      %r3, %r27
        li      %r4, 8
        bl      puthex
        PRINT   " last="
        mr      %r3, %r30
        slwi    %r4, %r24, 1
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# g [addr [arg]]: call addr with r3 = arg, print the returned r3
do_go:
        bl      parse_call
        PRINT   "go "
        mr      %r3, %r23
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        li      %r25, 0                 # interrupts stay off
        bl      call_once
        mr      %r30, %r3
        PRINT   "returned r3="
        mr      %r3, %r30
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# n [addr [a0..a7]]: call addr again and again, with external interrupts (MSR EE) on during each call, until
# a key arrives. This is how the firmware's main loop runs: its interrupt handlers (end of acquisition, RTC
# tick, ...) need EE. Between calls EE is off and the monitor polls RS-232.
do_loopcall:
        bl      parse_call
        PRINT   "running "
        mr      %r3, %r23
        li      %r4, 8
        bl      puthex
        PRINT   " with interrupts on, any key stops\r\n"
        li      %r22, 0                 # calls
1:      li      %r25, 1
        bl      call_once
        mr      %r30, %r3
        addi    %r22, %r22, 1
        li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        bl      uart_getc
        cmpwi   %r3, -1
        beq     1b
        li      %r6, 2                  # record why it stopped, for "e"
        stw     %r6, MON_LO + 128(%r28)
        stw     %r3, MON_LO + 132(%r28)
        stw     %r22, MON_LO + 136(%r28)
        PRINT   "calls="
        mr      %r3, %r22
        li      %r4, 8
        bl      puthex
        PRINT   " last r3="
        mr      %r3, %r30
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# parse_call: "[addr [a0..a7]]" at r29 -> r23 = addr (default: the last S-record entry), a0..a7 at MON + 32
# (0 where not given).
parse_call:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        bl      get_hex
        mr      %r23, %r3
        cmpwi   %r4, 0
        bne     1f
        lwz     %r23, MON_LO(%r28)
1:      addi    %r26, %r28, MON_LO + 32
        li      %r27, 8
2:      bl      get_hex
        stw     %r3, 0(%r26)
        addi    %r26, %r26, 4
        addic.  %r27, %r27, -1
        bne     2b
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# call_once: call r23 with r3..r10 = a0..a7 (MON + 32) and r2/r13 from "c", with MSR EE on during the call if
# r25 != 0. Re-registers the exception catcher first (the firmware may have installed its own callback).
# Returns the callee's r3; keeps r14..r31 even if the callee does not.
call_once:
        mflr    %r0
        stwu    %r1, -96(%r1)
        stw     %r0, 100(%r1)
        stmw    %r14, 16(%r1)
        bl      exc_register
        lwz     %r2, MON_LO + 16(%r28)
        lwz     %r13, MON_LO + 20(%r28)
        mfmsr   %r11
        stw     %r11, 8(%r1)            # restored after the call
        cmpwi   %r25, 0
        beq     1f
        ori     %r11, %r11, 0x8000      # EE
        mtmsr   %r11
1:      mtctr   %r23
        lwz     %r3, MON_LO + 32(%r28)  # r3..r10 = a0..a7
        lwz     %r4, MON_LO + 36(%r28)
        lwz     %r5, MON_LO + 40(%r28)
        lwz     %r6, MON_LO + 44(%r28)
        lwz     %r7, MON_LO + 48(%r28)
        lwz     %r8, MON_LO + 52(%r28)
        lwz     %r9, MON_LO + 56(%r28)
        lwz     %r10, MON_LO + 60(%r28)
        bctrl
        lwz     %r11, 8(%r1)            # the MSR from before the call (EE on while the firmware is paused
        mtmsr   %r11                    # by fw_hook, off otherwise)
        lmw     %r14, 16(%r1)           # leaves r3 alone
        lwz     %r0, 100(%r1)
        mtlr    %r0
        addi    %r1, %r1, 96
        blr

# h [addr]: install fw_hook at the entry of addr (default 0x1a7c9c). Its first four instructions (they must not
# be PC-relative) move to a trampoline in the state, followed by a jump back to addr + 16; addr gets
# "lis/ori r12, fw_hook; mtctr r12; bctr". Also records the UART access for fw_hook and r14..r20 for the prompt.
do_hook:
        bl      get_hex
        mr      %r23, %r3
        cmpwi   %r4, 0
        bne     1f
        lis     %r23, 0x001A
        ori     %r23, %r23, 0x7C9C
1:      lwz     %r6, HOOK_LO + 52(%r28)
        cmpw    %r6, %r23
        bne     2f
        PRINT   "already hooked\r\n"
        b       prompt
2:      cmpwi   %r19, 0
        bne     3f
        PRINT   "no RS-232: no hook\r\n"
        b       prompt
3:      stw     %r19, HOOK_LO + 0(%r28) # UART access for the fast path
        stw     %r16, HOOK_LO + 4(%r28)
        li      %r6, 1                  # 16550: LSR bit 0
        cmpwi   %r15, 0
        bne     4f
        li      %r6, 2                  # 2661: status bit 1
4:      stw     %r6, HOOK_LO + 8(%r28)
        stw     %r14, HOOK_LO + 64(%r28)
        stw     %r15, HOOK_LO + 68(%r28)
        stw     %r16, HOOK_LO + 72(%r28)
        stw     %r17, HOOK_LO + 76(%r28)
        stw     %r18, HOOK_LO + 80(%r28)
        stw     %r19, HOOK_LO + 84(%r28)
        stw     %r20, HOOK_LO + 88(%r28)
        addi    %r7, %r28, HOOK_LO + 16 # trampoline: the four displaced instructions ...
        lwz     %r6, 0(%r23)
        stw     %r6, 0(%r7)
        lwz     %r6, 4(%r23)
        stw     %r6, 4(%r7)
        lwz     %r6, 8(%r23)
        stw     %r6, 8(%r7)
        lwz     %r6, 12(%r23)
        stw     %r6, 12(%r7)
        addi    %r8, %r23, 16           # ... then lis/ori r12, addr + 16; mtctr; bctr
        mr      %r3, %r8
        lis     %r4, 0x3D80             # lis r12, hi
        bl      put_lis_ori
        stw     %r4, 16(%r7)
        stw     %r5, 20(%r7)
        lis     %r6, 0x7D89
        ori     %r6, %r6, 0x03A6        # mtctr r12
        stw     %r6, 24(%r7)
        lis     %r6, 0x4E80
        ori     %r6, %r6, 0x0420        # bctr
        stw     %r6, 28(%r7)
        mr      %r3, %r7
        li      %r4, 32
        bl      flush_range
        bl      1f                      # the patch at addr: lis/ori r12, fw_hook; mtctr r12; bctr
1:      mflr    %r3
        addi    %r3, %r3, fw_hook - 1b
        bl      put_lis_ori
        stw     %r4, 0(%r23)
        stw     %r5, 4(%r23)
        lis     %r6, 0x7D89
        ori     %r6, %r6, 0x03A6
        stw     %r6, 8(%r23)
        lis     %r6, 0x4E80
        ori     %r6, %r6, 0x0420
        stw     %r6, 12(%r23)
        mr      %r3, %r23
        li      %r4, 16
        bl      flush_range
        stw     %r23, HOOK_LO + 52(%r28)
        PRINT   "hooked "
        mr      %r3, %r23
        li      %r4, 8
        bl      puthex
        PRINT   ": while the firmware runs, a key pauses it here; q resumes\r\n"
        b       prompt

# put_lis_ori: r4 = "lis r12, hi(r3)", r5 = "ori r12, r12, lo(r3)". Leaf; clobbers r4..r6.
put_lis_ori:
        srwi    %r6, %r3, 16
        lis     %r4, 0x3D80
        or      %r4, %r4, %r6
        lis     %r5, 0x618C
        andi.   %r6, %r3, 0xFFFF
        or      %r5, %r5, %r6
        blr

# fw_hook: entered from the patched function's entry with r12 = fw_hook, LR and r1 as the firmware's caller left
# them, MSR as the firmware runs (EE on). Fast path: only r0, r11, r12 (volatile there) are used; with no byte
# waiting on RS-232 it continues in the trampoline (the displaced instructions, then the rest of the function).
fw_hook:
        addi    %r11, %r12, _start - fw_hook
        addis   %r11, %r11, MON_STATE_HI # r11 = the monitor's state
        lwz     %r12, HOOK_LO + 0(%r11)
        lwz     %r0, HOOK_LO + 4(%r11)
        lbzx    %r0, %r12, %r0          # UART status
        lwz     %r12, HOOK_LO + 8(%r11)
        and.    %r0, %r0, %r12
        bne     1f
        addi    %r12, %r11, HOOK_LO + 16
        mtctr   %r12
        bctr
1:      stwu    %r1, -0x100(%r1)        # a key: save the firmware's context on its stack
        stmw    %r2, 8(%r1)             # r2..r31 at 8..127
        mflr    %r0
        stw     %r0, 0xF0(%r1)
        mfcr    %r0
        stw     %r0, 0xF4(%r1)
        mfmsr   %r0
        stw     %r0, 0xF8(%r1)
        mr      %r28, %r11
        stw     %r1, HOOK_LO + 12(%r28)
        li      %r0, 1
        stw     %r0, HOOK_LO + 48(%r28)
        lwz     %r14, HOOK_LO + 64(%r28) # the monitor's registers
        lwz     %r15, HOOK_LO + 68(%r28)
        lwz     %r16, HOOK_LO + 72(%r28)
        lwz     %r17, HOOK_LO + 76(%r28)
        lwz     %r18, HOOK_LO + 80(%r28)
        lwz     %r19, HOOK_LO + 84(%r28)
        lwz     %r20, HOOK_LO + 88(%r28)
        bl      uart_getc               # drop the key
        PRINT   "\r\n*** firmware paused in its main loop (interrupts still on); q resumes\r\n"
        b       prompt

# q: resume the firmware paused in fw_hook: its registers, CR, MSR, LR and stack back, then on through the
# trampoline as if the key had never come.
do_resume:
        lwz     %r6, HOOK_LO + 48(%r28)
        cmpwi   %r6, 0
        bne     1f
        PRINT   "not paused\r\n"
        b       prompt
1:      PRINT   "resumed\r\n"
        li      %r6, 0
        stw     %r6, HOOK_LO + 48(%r28)
        addi    %r6, %r28, HOOK_LO + 16
        mtctr   %r6                     # the trampoline (lmw leaves CTR alone)
        lwz     %r1, HOOK_LO + 12(%r28)
        lwz     %r0, 0xF8(%r1)
        mtmsr   %r0
        lwz     %r0, 0xF4(%r1)
        mtcrf   0xFF, %r0
        lwz     %r0, 0xF0(%r1)
        mtlr    %r0
        lmw     %r2, 8(%r1)
        addi    %r1, %r1, 0x100
        bctr

# e: the last event recorded in the state: an exception (exc_catch) or an "n" stopped by a key
do_event:
        lwz     %r31, MON_LO + 128(%r28)
        cmpwi   %r31, 1
        bne     1f
        PRINT   "last: exception "
        lwz     %r3, MON_LO + 132(%r28)
        li      %r4, 4
        bl      puthex
        PRINT   " pc="
        lwz     %r3, MON_LO + 136(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " srr1="
        lwz     %r3, MON_LO + 140(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " addr="
        lwz     %r3, MON_LO + 144(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " r1="
        lwz     %r3, MON_LO + 148(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n  r14..r31:"
        addi    %r30, %r28, MON_LO + 160
        li      %r29, 0
4:      cmpwi   %r29, 6
        beq     41f
        cmpwi   %r29, 12
        bne     42f
41:     PRINT   "\r\n           "
42:     PRINT   " "
        lwz     %r3, 0(%r30)
        li      %r4, 8
        bl      puthex
        addi    %r30, %r30, 4
        addi    %r29, %r29, 1
        cmpwi   %r29, 18
        blt     4b
        b       3f
1:      cmpwi   %r31, 2
        bne     2f
        PRINT   "last: n stopped by key "
        lwz     %r3, MON_LO + 132(%r28)
        li      %r4, 2
        bl      puthex
        PRINT   " after "
        lwz     %r3, MON_LO + 136(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " calls"
        b       3f
2:      PRINT   "last: nothing recorded"
3:      PRINT   "; exceptions caught: "
        lwz     %r3, MON_LO + 152(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# v [0|1]: switch the monitor's screen output off (the firmware owns the display after its display_init)
# or on; shows the setting.
do_screen:
        bl      get_hex
        cmpwi   %r4, 0
        beq     1f
        stw     %r3, SCR_LO + 8(%r28)
1:      PRINT   "screen output "
        lwz     %r3, SCR_LO + 8(%r28)
        li      %r4, 1
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# exc_register: make exc_catch the boot's exception callback (boot service 0xc0 stores r3 at 0x1C670), and
# put tlb_stub, patched with this monitor's state address and the vector number, at 0x1000/0x1100/0x1200.
exc_register:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        bl      1f
1:      mflr    %r3
        addi    %r3, %r3, exc_catch - 1b
        li      %r4, 0xC0
        mtctr   %r4
        bctrl
        bl      1f
1:      mflr    %r5
        addi    %r5, %r5, tlb_stub - 1b # r5 = template
        addi    %r10, %r28, MON_LO + 112 # r10 = where the stub records
        li      %r11, 0x1000            # vector
2:      li      %r6, (tlb_stub_end - tlb_stub) / 4
        mtctr   %r6
        addi    %r7, %r5, -4
        addi    %r8, %r11, -4
3:      lwzu    %r9, 4(%r7)
        stwu    %r9, 4(%r8)
        bdnz    3b
        srwi    %r9, %r10, 16           # patch lis/ori/li immediates
        sth     %r9, 2(%r11)
        sth     %r10, 6(%r11)
        sth     %r11, 10(%r11)
        mr      %r3, %r11
        li      %r4, tlb_stub_end - tlb_stub
        bl      flush_range
        addi    %r11, %r11, 0x100
        cmpwi   %r11, 0x1200
        ble     2b
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# tlb_stub: template for the TLB-miss vectors (real mode, shadow r0..r3 free). Immediates patched by
# exc_register: state address (lis/ori) and vector (li). Then into the boot's common exception path.
tlb_stub:
        lis     %r1, 0
        ori     %r1, %r1, 0
        li      %r0, 0
        stw     %r0, 0(%r1)             # vector
        mfspr   %r2, 976                # DMISS
        stw     %r2, 4(%r1)
        mfspr   %r2, 980                # IMISS
        stw     %r2, 8(%r1)
        .long   0x480014DE              # ba 0x14dc
tlb_stub_end:

# exc_catch: called by the boot's exception path with r3 = vector, r4 = pc (SRR0), still on the faulting code's
# stack, MSR = 0x3030 (translation on, EE off). r0..r3 at the fault are in SPRG0..3 (the vector code saved
# them; not for TLB misses). r1 at the fault is the back chain of 0x2bb0's frame, 0(r1) here, for every vector. Reports, then continues at the prompt with the monitor's own stack and
# registers; the RS-232 port is set up again in case the called code reprogrammed it. A fault inside the
# backtrace walk enters here again; the busy flag then skips the walk.
exc_catch:
        stmw    %r14, -0x80(%r1)        # r14..r28 are still the fault's (r29..r31 fixed below); free stack space
        mr      %r25, %r1
        lwz     %r26, 0(%r1)            # r1 at the fault
        bl      1f
1:      mflr    %r5
        addi    %r5, %r5, _start - 1b
        addis   %r28, %r5, MON_STATE_HI
        addi    %r1, %r28, -16
        mr      %r29, %r3               # vector
        mr      %r30, %r4               # pc
        lwz     %r31, MON_LO + 112(%r28) # a TLB miss: the stub recorded the true vector
        cmpwi   %r31, 0
        beq     1f
        mr      %r29, %r31
        li      %r6, 0
        stw     %r6, MON_LO + 112(%r28)
1:      li      %r6, 1                  # record it for "e"
        stw     %r6, MON_LO + 128(%r28)
        stw     %r29, MON_LO + 132(%r28)
        stw     %r30, MON_LO + 136(%r28)
        mfspr   %r6, 27
        stw     %r6, MON_LO + 140(%r28)
        mfspr   %r6, 19                 # DAR, or the miss address for a TLB miss
        cmpwi   %r31, 0
        beq     2f
        lwz     %r6, MON_LO + 116(%r28)
        cmpwi   %r31, 0x1000
        bne     2f
        lwz     %r6, MON_LO + 120(%r28)
2:      stw     %r6, MON_LO + 144(%r28)
        stw     %r26, MON_LO + 148(%r28)
        li      %r6, 18                 # r14..r31 at the fault to the state
        mtctr   %r6
        addi    %r7, %r25, -0x80 - 4
        addi    %r8, %r28, MON_LO + 160 - 4
3:      lwzu    %r6, 4(%r7)
        stwu    %r6, 4(%r8)
        bdnz    3b
        lwz     %r6, 0x6C(%r25)         # 0x2bb0 saved the fault's r29..r31 in its frame
        stw     %r6, MON_LO + 220(%r28)
        lwz     %r6, 0x70(%r25)
        stw     %r6, MON_LO + 224(%r28)
        lwz     %r6, 0x74(%r25)
        stw     %r6, MON_LO + 228(%r28)
        lwz     %r6, MON_LO + 152(%r28)
        addi    %r6, %r6, 1
        stw     %r6, MON_LO + 152(%r28)
        lis     %r20, WDOG_HI
        li      %r18, 0
        bl      uart_init
        PRINT   "\r\n*** exception "
        mr      %r3, %r29
        li      %r4, 4
        bl      puthex
        PRINT   " pc="
        mr      %r3, %r30
        li      %r4, 8
        bl      puthex
        PRINT   " srr1="
        mfspr   %r3, 27
        li      %r4, 8
        bl      puthex
        PRINT   " dar="
        mfspr   %r3, 19
        li      %r4, 8
        bl      puthex
        PRINT   " dsisr="
        mfspr   %r3, 18
        li      %r4, 8
        bl      puthex
        cmpwi   %r31, 0
        beq     1f
        PRINT   "\r\n    TLB miss (no BAT) at "
        lwz     %r3, MON_LO + 116(%r28) # DMISS
        cmpwi   %r31, 0x1000
        bne     2f
        lwz     %r3, MON_LO + 120(%r28) # IMISS
2:      li      %r4, 8
        bl      puthex
        PRINT   "; r0, r2, r3 below are stale"
1:      PRINT   "\r\n    r1="
        mr      %r3, %r26
        li      %r4, 8
        bl      puthex
        PRINT   " r0..r3="
        mfspr   %r3, 272
        li      %r4, 8
        bl      puthex
        PRINT   " "
        mfspr   %r3, 273
        li      %r4, 8
        bl      puthex
        PRINT   " "
        mfspr   %r3, 274
        li      %r4, 8
        bl      puthex
        PRINT   " "
        mfspr   %r3, 275
        li      %r4, 8
        bl      puthex
        lwz     %r6, MON_LO + 96(%r28)
        cmpwi   %r6, 0
        bne     8f                      # faulted in our own walk: skip it this time
        li      %r6, 1
        stw     %r6, MON_LO + 96(%r28)
        PRINT   "\r\n    back:"         # EABI frames: 0(r1) = caller's frame, 4(caller's frame) = return address
        mr      %r31, %r26              # r1 at the fault
        li      %r27, 8
2:      andi.   %r6, %r31, 3
        bne     8f
        mr      %r23, %r31
        bl      bat_check
        cmpwi   %r9, 0
        beq     8f
        lwz     %r31, 0(%r31)
        cmpwi   %r31, 0
        beq     8f
        andi.   %r6, %r31, 3
        bne     8f
        addi    %r23, %r31, 4
        bl      bat_check
        cmpwi   %r9, 0
        beq     8f
        PRINT   " "
        lwz     %r3, 4(%r31)
        li      %r4, 8
        bl      puthex
        addic.  %r27, %r27, -1
        bne     2b
8:      li      %r6, 0
        stw     %r6, MON_LO + 96(%r28)
        PRINT   "\r\n"
        b       prompt

# c [r2 r13]: set (if given) and show the r2/r13 that "g" passes
do_ctx:
        bl      get_hex
        cmpwi   %r4, 0
        beq     1f
        stw     %r3, MON_LO + 16(%r28)
        bl      get_hex
        cmpwi   %r4, 0
        beq     1f
        stw     %r3, MON_LO + 20(%r28)
1:      PRINT   "r2="
        lwz     %r3, MON_LO + 16(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " r13="
        lwz     %r3, MON_LO + 20(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# k addr n: 32-bit sum of the n bytes at addr, read as words. Both ends must have a data BAT; the reads are
# not probed (meant for DRAM).
do_sum:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r25, %r3
        bl      bat_check
        cmpwi   %r9, 0
        li      %r9, -1
        beq     werr
        mr      %r26, %r23
        add     %r23, %r23, %r25
        addi    %r23, %r23, -4
        bl      bat_check
        cmpwi   %r9, 0
        li      %r9, -1
        beq     werr
        srwi.   %r25, %r25, 2
        li      %r27, 0
        beq     2f
        mtctr   %r25
        addi    %r26, %r26, -4
1:      lwzu    %r6, 4(%r26)
        add     %r27, %r27, %r6
        andi.   %r6, %r26, 0x3FFC       # watchdog every 4 KB
        bne     11f
        stb     %r6, 0(%r20)
11:     bdnz    1b
2:      PRINT   "sum="
        mr      %r3, %r27
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# u addr n: receive n raw bytes into addr. Both ends need a data BAT; no echo, no screen output while
# receiving. Gives up after 5 s without a byte. Prints the count, then syncs the caches for the range.
do_upload:
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r23, %r3
        bl      get_hex
        cmpwi   %r4, 0
        beq     bad
        mr      %r25, %r3
        bl      bat_check
        cmpwi   %r9, 0
        li      %r9, -1
        beq     werr
        mr      %r26, %r23
        add     %r23, %r23, %r25
        addi    %r23, %r23, -1
        bl      bat_check
        cmpwi   %r9, 0
        li      %r9, -1
        beq     werr
        mr      %r23, %r26
        PRINT   "send "
        mr      %r3, %r25
        li      %r4, 8
        bl      puthex
        PRINT   " bytes\r\n"
        li      %r26, 0                 # received
        lis     %r24, (5 * TICKS_1S)@ha
        addi    %r24, %r24, (5 * TICKS_1S)@l
        MFTBL   27                      # time of the last byte
1:      cmplw   %r26, %r25
        bge     3f
        li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        bl      uart_getc
        cmpwi   %r3, -1
        bne     2f
        MFTBL   4
        subf    %r4, %r27, %r4
        cmplw   %r4, %r24
        blt     1b
        PRINT   "timeout, "
        b       3f
2:      stbx    %r3, %r23, %r26
        addi    %r26, %r26, 1
        MFTBL   27
        b       1b
3:      mr      %r3, %r23
        mr      %r4, %r26
        bl      flush_range
        PRINT   "received "
        mr      %r3, %r26
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        b       prompt

# mprobe / mprobe_write: probe / probe_write where a data BAT maps r23; otherwise no access and r9 = -1.
# Clobbers r5..r7, r10 (and r8 for a read).
mprobe:
        mflr    %r10
        bl      bat_check
        mtlr    %r10
        cmpwi   %r9, 0
        bne     probe
        li      %r9, -1
        blr
mprobe_write:
        mflr    %r10
        bl      bat_check
        mtlr    %r10
        cmpwi   %r9, 0
        bne     probe_write
        li      %r9, -1
        blr

# bat_check: r9 = 1 if a data BAT valid in supervisor mode maps r23, else 0. Leaf; clobbers r5..r7.
# BATnU: BEPI in bits 0..14, BL (block length mask) in bits 19..29, Vs = bit 30.
        .macro  BATCHK spr
        mfspr   %r5, \spr
        andi.   %r6, %r5, 2             # Vs
        beq     1f
        rlwinm  %r6, %r5, 15, 4, 14     # BL to EA bits 4..14: the bits the block ignores
        xor     %r7, %r23, %r5
        andc    %r7, %r7, %r6
        rlwinm. %r7, %r7, 0, 0, 14      # EA and BEPI equal in the remaining upper bits?
        li      %r9, 1
        beqlr
1:
        .endm
bat_check:
        BATCHK  536                     # DBAT0U
        BATCHK  538
        BATCHK  540
        BATCHK  542
        li      %r9, 0
        blr

# getline: read a line from RS-232 with echo into the buffer at r21; r22 = length, NUL-terminated, letters
# in lower case. CR ends the line; LF ends it too unless the line is empty (CR LF from a host); backspace and
# DEL edit; Ctrl-C drops the line. A line starting with "s" (an S-record) is not echoed. While waiting, the
# watchdog is written and the LED toggles every 0.5 s. Clobbers r0, r3..r12, r25.
getline:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        addi    %r21, %r28, LINE_LO
        li      %r22, 0
        MFTBL   25
1:      li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        MFTBL   4
        subf    %r4, %r25, %r4
        lis     %r5, TICKS_BLINK@ha
        addi    %r5, %r5, TICKS_BLINK@l
        cmplw   %r4, %r5
        blt     2f
        add     %r25, %r25, %r5
        lwz     %r6, HOOK_LO + 48(%r28)
        cmpwi   %r6, 0
        bne     2f                      # firmware paused: its interrupt handlers share the bit-serial bus
        xori    %r18, %r18, 1
        mr      %r3, %r18
        bl      led_set
2:      bl      uart_getc
        cmpwi   %r3, -1
        beq     1b
        cmpwi   %r3, 13
        beq     9f
        cmpwi   %r3, 10
        bne     3f
        cmpwi   %r22, 0
        beq     1b
        b       9f
3:      cmpwi   %r3, 3                  # Ctrl-C: drop the line
        bne     4f
        li      %r22, 0
        b       9f
4:      cmpwi   %r3, 8
        beq     41f
        cmpwi   %r3, 0x7F
        bne     5f
41:     cmpwi   %r22, 0
        beq     1b
        lbz     %r4, 0(%r21)
        addi    %r22, %r22, -1
        cmpwi   %r4, 's'
        beq     1b                      # S-record lines are not echoed
        PRINT   "\b \b"
        b       1b
5:      cmpwi   %r3, 9                  # tab = blank
        bne     51f
        li      %r3, ' '
51:     cmpwi   %r3, 0x20
        blt     1b
        cmpwi   %r3, 0x7E
        bgt     1b
        cmpwi   %r3, 'A'
        blt     6f
        cmpwi   %r3, 'Z'
        bgt     6f
        ori     %r3, %r3, 0x20          # lower case
6:      cmpwi   %r22, LINE_MAX
        bge     1b
        stbx    %r3, %r21, %r22
        addi    %r22, %r22, 1
        lbz     %r4, 0(%r21)
        cmpwi   %r4, 's'
        beq     1b
        bl      putc                    # echo
        b       1b
9:      li      %r3, 0
        stbx    %r3, %r21, %r22
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# get_hex: skip blanks at r29, parse a hex number (optional 0x). r3 = value (0 if none), r4 = digits.
# Leaf; clobbers r5, r6.
get_hex:
        li      %r3, 0
        li      %r4, 0
1:      lbz     %r5, 0(%r29)
        cmpwi   %r5, ' '
        bne     2f
        addi    %r29, %r29, 1
        b       1b
2:      cmpwi   %r5, '0'
        bne     3f
        lbz     %r6, 1(%r29)
        cmpwi   %r6, 'x'
        bne     3f
        addi    %r29, %r29, 2
3:      lbz     %r5, 0(%r29)
        addi    %r6, %r5, -'0'
        cmplwi  %r6, 9
        ble     4f
        addi    %r6, %r5, -'a'
        cmplwi  %r6, 5
        bgtlr
        addi    %r6, %r6, 10
4:      slwi    %r3, %r3, 4
        or      %r3, %r3, %r6
        addi    %r4, %r4, 1
        addi    %r29, %r29, 1
        b       3b

# hex2: two hex digits at r29 -> r3 (0..255), or -1 if either is not a hex digit; r29 advances.
# Leaf; clobbers r5, r6.
hex2:
        li      %r3, 0
        li      %r5, 2
1:      lbz     %r6, 0(%r29)
        addi    %r6, %r6, -'0'
        cmplwi  %r6, 9
        ble     2f
        addi    %r6, %r6, '0' - 'a'
        cmplwi  %r6, 5
        bgt     3f
        addi    %r6, %r6, 10
2:      slwi    %r3, %r3, 4
        or      %r3, %r3, %r6
        addi    %r29, %r29, 1
        addic.  %r5, %r5, -1
        bne     1b
        blr
3:      li      %r3, -1
        blr

# srec: one S-record line at r29 (lower case). The checksum is checked before any data is written.
# S1/S2/S3 data is written byte by byte (bus-error protected), then the caches are synced for it;
# S7/S8/S9 sets the entry for "g" and prints the summary; S0/S5/S6 are ignored.
# Returns r3 = 1 when a prompt should follow (summary or error), 0 otherwise. Uses r22..r27, r30, r31.
srec:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        lbz     %r30, 1(%r29)
        addi    %r30, %r30, -'0'        # r30 = record type
        cmplwi  %r30, 9
        bgt     8f
        addi    %r29, %r29, 2
        li      %r31, 0                 # r31 = checksum
        bl      hex2
        cmpwi   %r3, 0
        blt     8f
        add     %r31, %r31, %r3
        mr      %r25, %r3               # byte count: address + data + checksum
        li      %r26, 4                 # address bytes: S3/S7 4, S2/S6/S8 3, others 2
        cmpwi   %r30, 3
        beq     1f
        cmpwi   %r30, 7
        beq     1f
        li      %r26, 3
        cmpwi   %r30, 2
        beq     1f
        cmpwi   %r30, 6
        beq     1f
        cmpwi   %r30, 8
        beq     1f
        li      %r26, 2
1:      subf    %r25, %r26, %r25
        addic.  %r25, %r25, -1          # r25 = data bytes
        blt     8f
        li      %r23, 0
2:      bl      hex2                    # address, big-endian
        cmpwi   %r3, 0
        blt     8f
        add     %r31, %r31, %r3
        slwi    %r23, %r23, 8
        or      %r23, %r23, %r3
        addic.  %r26, %r26, -1
        bne     2b
        mr      %r27, %r29              # r27 = data text
        mr      %r26, %r25
3:      cmpwi   %r26, 0                 # checksum over the data first
        beq     4f
        bl      hex2
        cmpwi   %r3, 0
        blt     8f
        add     %r31, %r31, %r3
        addi    %r26, %r26, -1
        b       3b
4:      bl      hex2
        cmpwi   %r3, 0
        blt     8f
        add     %r31, %r31, %r3
        andi.   %r31, %r31, 0xFF
        cmpwi   %r31, 0xFF
        bne     8f
        cmpwi   %r30, 7
        bge     7f
        cmpwi   %r30, 1
        blt     9f
        cmpwi   %r30, 3
        bgt     9f
        mr      %r29, %r27              # data record: write it
        mr      %r22, %r23              # start, for the cache sync
        mr      %r26, %r25
        li      %r24, 1
5:      cmpwi   %r26, 0
        beq     6f
        bl      hex2
        mr      %r8, %r3
        bl      mprobe_write
        cmpwi   %r9, 0
        bgt     51f
        lwz     %r6, MON_LO + 12(%r28)  # bus error or no data BAT: counted as an error
        addi    %r6, %r6, 1
        stw     %r6, MON_LO + 12(%r28)
51:     addi    %r23, %r23, 1
        addi    %r26, %r26, -1
        b       5b
6:      mr      %r3, %r22
        mr      %r4, %r25
        bl      flush_range
        lwz     %r6, MON_LO + 4(%r28)
        addi    %r6, %r6, 1
        stw     %r6, MON_LO + 4(%r28)
        lwz     %r6, MON_LO + 8(%r28)
        add     %r6, %r6, %r25
        stw     %r6, MON_LO + 8(%r28)
        b       9f
7:      stw     %r23, MON_LO(%r28)      # end record: entry for "g"
        PRINT   "\r\nloaded "
        lwz     %r3, MON_LO + 4(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " records, "
        lwz     %r3, MON_LO + 8(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " bytes, "
        lwz     %r3, MON_LO + 12(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   " errors, entry "
        lwz     %r3, MON_LO(%r28)
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        bl      srec_reset
        li      %r3, 1
        b       99f
8:      lwz     %r6, MON_LO + 12(%r28)  # bad record: counted, and reported at once
        addi    %r6, %r6, 1
        stw     %r6, MON_LO + 12(%r28)
        PRINT   "\r\nbad S-record\r\n"
        li      %r3, 1
        b       99f
9:      li      %r3, 0
99:     lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# srec_reset: clear the S-record counters (records, bytes, errors). Leaf.
srec_reset:
        li      %r6, 0
        stw     %r6, MON_LO + 4(%r28)
        stw     %r6, MON_LO + 8(%r28)
        stw     %r6, MON_LO + 12(%r28)
        blr

# flush_range: write back the data cache and invalidate the instruction cache for r4 bytes at r3, so
# freshly loaded code runs. 32-byte cache lines (603e). Leaf; clobbers r3, r4.
flush_range:
        cmpwi   %r4, 0
        beqlr
        add     %r4, %r3, %r4
        rlwinm  %r3, %r3, 0, 0, 26
1:      dcbst   0, %r3
        sync
        icbi    0, %r3
        addi    %r3, %r3, 32
        cmplw   %r3, %r4
        blt     1b
        sync
        isync
        blr

        .include "lc584_io.inc"         # probe, uart, puthex, screen, gen_addr
        .include "lc584_led.inc"        # led_set, delay, blink

        .balign 4
gen_base:
        .include "lc584_gen.inc"
        .balign 4
code_end:                               # the relocation copies _start .. code_end
