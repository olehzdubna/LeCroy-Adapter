# LC584 PP1/PP2 probe — test program loaded by the LC584 boot monitor from floppy
# (A:\LECROY_P\*.BIN). Entry 0x00040000, MSR from boot = 0xB030 (IR/DR on), boot BATs:
# 0x0000_0000 DRAM cached, 0x2000_0000 / 0x3000_0000 uncached+guarded, 1:1 (docs/02).
#
# Endless cycle, timed with the 8 MHz timebase (boot service 0x160 uses 8 ticks/us):
#   report on RS-232, then 1.0 s quiet (watchdog writes only) -> scope marker
#   then 5 phases of 0.5 s back-to-back reads, 0.1 s quiet after each:
#     1: byte  0x2349_0007  MTC428 signature (acquisition register window)
#     2: half  0x2800_0000  buffer memory, channel 1
#     3: half  0x2880_0000  channel 2
#     4: half  0x2900_0000  channel 3
#     5: half  0x2980_0000  channel 4
# Every read is a bus probe: flag word 0x140 + the boot's machine-check handler at 0x200,
# exactly like boot service 0x40/0x180, so a missing _DSACK cannot crash the program.
# Per-phase results are kept at RESULTS (8 words per phase: ok count, fail count, last data),
# printed at the start of the next cycle and then cleared.
#
# RS-232 at 0x3430_0080, 115200 8N1 (9600 on a 2661), no handshake. As in the main firmware (0x190e40), bit 7 of
# 0x3430_0000 says which chip is fitted:
#   0: SCN2661C-type EPCI, registers every 2 bytes: +0 data, +2 status (bit 0 TxRDY), +4 MR1/MR2,
#      +6 command (driver 0x124200); it transmits only while CTS is asserted.
#   1: 16450/16550 family, registers every byte: THR/DLL, IER/DLM, FCR, LCR, MCR, LSR (bit 5 THR
#      empty), MSR (driver 0x122e34; divisor 1 = 115200 at 1.8432 MHz, table 0x124034).
# Without an answering chip the program runs without RS-232 output. After the banner a diag line
# prints the chip, the status bytes and 65545 register readbacks.
#
# Screen: C&T 65545 at 0x3000_0000 (VGA ports at +0x3Cx/+0x3Dx), 640x480x8 frame buffer at
# 0x3040_0000. vga_init replays the firmware's own init (Vga_InitDetectPanel 0x7061c, 640x480
# path; register lists generated into lc584_gen.inc by build.py) and shows the same text as
# RS-232 on an 80x30 console. Each report is redrawn from TABLE_ROW, so the screen holds a live table.
# Front-panel LED (lc584_led.inc), groups of flashes during start-up:
#   1 program started
#   2 RS-232 chip answered and set up       5 instead: bus probe failed
#   3 65545 answered, init done             6 instead: 65545 bus probe failed (after 0x3C3 = 1)
#   4 banner sent on RS-232                 7 instead: no RS-232 output (absent, or TxRDY timeout)
# then the LED is on during each cycle's 1 s quiet (heartbeat).
# The program uses no absolute relocations: tools/lc584_test/build.py copies .text as is.

        .set    TABLE_ROW,  12              # screen rows 0..11: banner, diag lines
        .set    SCR_WRAP,   TABLE_ROW       # the console wraps back to the table
        .set    TICKS_BURST, 4000000
        .set    TICKS_GAP,  800000

        .include "lc584_defs.inc"       # shared constants, MFTBL and PRINT

        .text
        .globl  _start
_start:
        mfmsr   %r3
        rlwinm  %r3, %r3, 0, 17, 15     # clear EE (0x8000): no interrupts during the test
        mtmsr   %r3
        isync
        lis     %r1, STACK_HI
        ori     %r1, %r1, 0xFF00
        lis     %r20, WDOG_HI           # r20 = watchdog address
        lis     %r28, RESULTS_HI        # r28 = results base
        li      %r18, 0                 # r18 = cycle counter
        bl      clear_results
        li      %r3, 1                  # LED checkpoints (flash counts), see the header
        bl      blink                   # 1: program started
        bl      uart_init               # r19 = UART base, or 0 if absent
        li      %r3, 2                  # 2: EPCI answered, set up
        cmpwi   %r19, 0
        bne     1f
        li      %r3, 5                  # 5: EPCI bus probe failed
1:      bl      blink
        bl      vga_init                # screen console, if the 65545 answers
        lwz     %r6, SCR_LO + 8(%r28)
        li      %r3, 3                  # 3: 65545 answered, init done
        cmpwi   %r6, 0
        bne     1f
        li      %r3, 6                  # 6: 65545 bus probe failed
1:      bl      blink
        PRINT   "\r\n\r\nLC584 PP probe (tools/lc584_test/pp_probe.S) "
        PRINT_BUILD
        PRINT   "\r\n"
        PRINT   "phases: 1 = 23490007 (byte), 2..5 = buffer ch1..ch4 (halfword)\r\n"
        bl      diag
        li      %r3, 4                  # 4: banner sent on RS-232
        cmpwi   %r19, 0
        bne     1f
        li      %r3, 7                  # 7: no RS-232 output (absent, or TxRDY timeout)
1:      bl      blink                   # then the LED is on during each 1 s quiet

cycle:
        bl      report
        bl      clear_results
        addi    %r18, %r18, 1
        li      %r3, 1
        bl      led_set                 # heartbeat: LED on during the 1 s quiet
        lis     %r3, TICKS_1S@ha
        addi    %r3, %r3, TICKS_1S@l
        bl      wait_ticks
        li      %r3, 0
        bl      led_set
        bl      table                   # r3 = address of the phase table
        mr      %r21, %r3
        li      %r22, 5                 # phases left
        mr      %r29, %r28              # result slot of this phase

phase:
        lwz     %r23, 0(%r21)           # address
        lwz     %r24, 4(%r21)           # access size: 1 = byte, 2 = halfword
        MFTBL   25                    # burst start
        lis     %r27, TICKS_BURST@ha
        addi    %r27, %r27, TICKS_BURST@l
burst:
        li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        bl      probe                   # r9 = 1 ok / 0 bus error, r8 = data
        cmpwi   %r9, 0
        beq     fail
        lwz     %r6, 0(%r29)
        addi    %r6, %r6, 1
        stw     %r6, 0(%r29)
        stw     %r8, 8(%r29)
        b       next
fail:   lwz     %r6, 4(%r29)
        addi    %r6, %r6, 1
        stw     %r6, 4(%r29)
next:   MFTBL   26
        subf    %r26, %r25, %r26
        cmplw   %r26, %r27
        blt     burst

        lis     %r3, TICKS_GAP@ha
        addi    %r3, %r3, TICKS_GAP@l
        bl      wait_ticks
        addi    %r21, %r21, 8
        addi    %r29, %r29, 32
        addic.  %r22, %r22, -1
        bne     phase
        b       cycle


# clear_results: zero 5 x 32 bytes at r28
clear_results:
        li      %r3, 0
        li      %r4, 40
        mtctr   %r4
        addi    %r5, %r28, -4
1:      stwu    %r3, 4(%r5)
        bdnz    1b
        blr

# report: print the results of the previous cycle (clobbers r21, r22, r29)
report:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        cmpwi   %r18, 0
        beq     9f                      # nothing measured yet
        li      %r3, TABLE_ROW
        bl      screen_at               # redraw the table below the banner and diag lines
        PRINT   "cycle "
        mr      %r3, %r18
        li      %r4, 8
        bl      puthex
        PRINT   "\r\n"
        bl      table
        mr      %r21, %r3
        mr      %r29, %r28
        li      %r22, 1
1:      PRINT   "  "
        mr      %r3, %r22
        li      %r4, 1
        bl      puthex
        PRINT   " "
        lwz     %r3, 0(%r21)
        li      %r4, 8
        bl      puthex
        PRINT   " ok="
        lwz     %r3, 0(%r29)
        li      %r4, 8
        bl      puthex
        PRINT   " berr="
        lwz     %r3, 4(%r29)
        li      %r4, 8
        bl      puthex
        PRINT   " last="
        lwz     %r3, 8(%r29)
        li      %r4, 4
        bl      puthex
        PRINT   "\r\n"
        addi    %r21, %r21, 8
        addi    %r29, %r29, 32
        addi    %r22, %r22, 1
        cmpwi   %r22, 6
        blt     1b
9:      lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# diag: one line of hardware readbacks (RS-232 chip, status bytes, 65545 registers)
diag:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        PRINT   "uart="
        mr      %r3, %r15
        li      %r4, 1
        bl      puthex
        PRINT   " 34300000="
        mr      %r3, %r14
        li      %r4, 2
        bl      puthex
        PRINT   " 34200000="
        lis     %r6, 0x3420
        lbz     %r3, 0(%r6)
        li      %r4, 2
        bl      puthex
        PRINT   " 65545 probe before/after 3C3=1: "
        lwz     %r3, SCR_LO + 16(%r28)
        li      %r4, 1
        bl      puthex
        PRINT   "/"
        lwz     %r3, SCR_LO + 8(%r28)
        li      %r4, 1
        bl      puthex
        lwz     %r6, SCR_LO + 8(%r28)
        cmpwi   %r6, 0
        beq     9f                      # 65545 did not answer: no register reads
        PRINT   "\r\n65545 3CC="
        lis     %r6, 0x3000
        lbz     %r3, 0x3CC(%r6)
        li      %r4, 2
        bl      puthex
        bl      xr_list
        mr      %r30, %r3
1:      lbz     %r31, 0(%r30)
        cmpwi   %r31, 0xFF
        beq     9f
        cmpwi   %r31, 0x28
        bne     2f
        PRINT   "\r\n     "               # second line from XR28, so both fit 80 columns
2:      PRINT   " XR"
        mr      %r3, %r31
        li      %r4, 2
        bl      puthex
        PRINT   "="
        lis     %r6, 0x3000
        stb     %r31, 0x3D6(%r6)
        eieio
        lbz     %r3, 0x3D7(%r6)
        li      %r4, 2
        bl      puthex
        addi    %r30, %r30, 1
        b       1b
9:      PRINT   "\r\nRS-232 34300080..87:"
        lis     %r3, UART_HI
        ori     %r3, %r3, UART_LO
        li      %r4, 8
        bl      dump_bytes
        cmpwi   %r15, 1
        bne     1f
        PRINT   "  SCR 5A->"            # 16550 scratch register: a real chip reads back 5A
        lis     %r6, UART_HI
        li      %r3, 0x5A
        stb     %r3, UART_LO + 7(%r6)
        eieio
        lis     %r3, UART_HI
        ori     %r3, %r3, UART_LO + 7
        li      %r4, 1
        bl      dump_bytes
        cmpwi   %r19, 0
        beq     1f
        bl      uart_loop_test          # r30 = received byte (0x100 = none), r31 = ticks
        PRINT   "\r\n16550 loopback 55->"
        mr      %r3, %r30
        li      %r4, 3
        bl      puthex
        PRINT   " in "
        mr      %r3, %r31
        li      %r4, 8
        bl      puthex
        PRINT   " ticks (115200 baud: about 000002B6)"
1:      PRINT   "\r\nGPIB   343000C0..C7:"
        lis     %r3, UART_HI
        ori     %r3, %r3, 0xC0
        li      %r4, 8
        bl      dump_bytes
        PRINT   "\r\nMTC428 23490000..0F:"
        lis     %r3, 0x2349
        li      %r4, 16
        bl      dump_bytes
        PRINT   "\r\n"
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# uart_loop_test: 16550 internal loopback (MCR bit 4): send 0x55 and time it with the timebase until it
# arrives. One 8N1 character at 115200 baud = 10 bits = 86.8 us = about 694 (0x2B6) ticks of 8 MHz.
# Returns r30 = byte received (0x100 if nothing within about 1 s), r31 = ticks. Clobbers r5..r9, r25, r26.
uart_loop_test:
        lis     %r5, 0x0010             # wait until the transmitter is idle (LSR bit 6 TEMT)
1:      lbz     %r6, 5(%r19)
        andi.   %r6, %r6, 0x40
        bne     2f
        stb     %r6, 0(%r20)
        addic.  %r5, %r5, -1
        bne     1b
2:      li      %r6, 0x13               # MCR: loopback, DTR, RTS
        stb     %r6, 4(%r19)
        eieio
        li      %r6, 0x07               # FCR: clear both FIFOs
        stb     %r6, 2(%r19)
        eieio
        lbz     %r6, 0(%r19)            # drop anything already received
        li      %r6, 0x55
        MFTBL   25
        stb     %r6, 0(%r19)
        eieio
        li      %r30, 0x100
        lis     %r9, 0x0080             # about 1 s of 8 MHz ticks
3:      li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        MFTBL   26
        subf    %r31, %r25, %r26
        lbz     %r6, 5(%r19)
        andi.   %r6, %r6, 0x01          # LSR bit 0: data ready
        bne     4f
        cmplw   %r31, %r9
        blt     3b
        b       5f
4:      lbz     %r30, 0(%r19)
5:      li      %r6, 0x03               # MCR: back to normal (DTR, RTS)
        stb     %r6, 4(%r19)
        eieio
        blr

# xr_list: r3 = list of 65545 extension registers to read back (chip id, config, display type, power)
xr_list:
        mflr    %r0
        bl      1f
1:      mflr    %r3
        mtlr    %r0
        addi    %r3, %r3, 2f - 1b
        blr
2:      .byte   0x00, 0x01, 0x02, 0x06, 0x0E, 0x28, 0x51, 0x52, 0x72, 0x73, 0xFF
        .balign 4

# table: returns its own data address in r3 (position independent; clobbers r0)
table:
        mflr    %r0
        bl      1f
1:      mflr    %r3
        mtlr    %r0
        addi    %r3, %r3, 2f - 1b
        blr
        .balign 4
2:      .long   0x23490007, 1
        .long   0x28000000, 2
        .long   0x28800000, 2
        .long   0x29000000, 2
        .long   0x29800000, 2

        .include "lc584_io.inc"         # probe, uart, puthex, dump_bytes, screen, gen_addr
        .include "lc584_led.inc"        # led_set, delay, blink

        .balign 4
gen_base:
        .include "lc584_gen.inc"
