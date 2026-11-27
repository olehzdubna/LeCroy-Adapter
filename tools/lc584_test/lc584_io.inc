# Routines shared by the LC584 test programs: bus probes, timebase wait, RS-232 (2661 or 16550), hex output,
# and the 65545 screen console. Needs lc584_defs.inc, and after this file the program provides gen_addr /
# gen_base / lc584_gen.inc (build.py) for vga_init and screen_putc.
#
# Register conventions (kept by every routine here):
#   r14 0x3430_0000 status byte, r15 UART chip (0 = 2661, 1 = 16550), r16 status offset, r17 TX-ready mask,
#   r19 UART base or 0 (no RS-232), r20 watchdog 0x3480_0000, r28 state base (64 KB aligned).
# Screen state block at RESULTS + SCR_LO: +0 row, +4 column, +8 enabled, +12 saved LR, +16 probe before 3C3=1.
# Optional: SCR_CLEAR_LF set = clear each new row when the cursor moves to it (for a wrapping console).

# probe: read r23 (size r24: 1, 2 or 4) with machine-check protection; returns r9 = 1 ok / 0 bus error,
# r8 = data. Flag word 0x140 + the boot's machine-check handler at 0x200, exactly like boot service
# 0x40/0x180: on a bus error the handler clears the flag and returns past the access. Clobbers r6, r7.
probe:
        li      %r7, 0x140
        li      %r6, 1
        stw     %r6, 0(%r7)
        dcbf    0, %r7
        sync
        cmpwi   %r24, 2
        beq     ph
        bgt     pw
        lbz     %r8, 0(%r23)
        b       pd
ph:     lhz     %r8, 0(%r23)
        b       pd
pw:     lwz     %r8, 0(%r23)
pd:     sync
        lwz     %r9, 0(%r7)             # boot MC handler clears the flag on a bus error
        li      %r6, 0
        stw     %r6, 0(%r7)
        blr

# probe_write: write r8 to r23 (size r24) with the same protection; r9 = 1 ok / 0 bus error. Clobbers r6, r7.
# The sync after the store makes a late bus error arrive while the flag is still set.
probe_write:
        li      %r7, 0x140
        li      %r6, 1
        stw     %r6, 0(%r7)
        dcbf    0, %r7
        sync
        cmpwi   %r24, 2
        beq     1f
        bgt     2f
        stb     %r8, 0(%r23)
        b       3f
1:      sth     %r8, 0(%r23)
        b       3f
2:      stw     %r8, 0(%r23)
3:      sync
        lwz     %r9, 0(%r7)
        li      %r6, 0
        stw     %r6, 0(%r7)
        blr

# wait_ticks: wait r3 timebase ticks, writing the watchdog meanwhile
wait_ticks:
        MFTBL   4
wt:     li      %r6, 0
        stb     %r6, 0(%r20)
        MFTBL   5
        subf    %r5, %r4, %r5
        cmplw   %r5, %r3
        blt     wt
        blr

# uart_init: pick the RS-232 chip the way the main firmware does (0x190e40: 0x3430_0000 bit 7), set 8N1:
# 115200 on a 16550 (UART_DIV), 9600 on a 2661. r19 = base (0x3430_0080) or 0 if absent, r16 = status
# offset, r17 = TX-ready mask, r15 = chip (0 = 2661, 1 = 16550 family), r14 = the 0x3430_0000 status byte
# (or 0xFF if no answer).
uart_init:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        li      %r19, 0
        li      %r14, 0xFF
        lis     %r23, UART_HI           # 0x3430_0000: option-board status
        li      %r24, 1
        bl      probe
        cmpwi   %r9, 0
        beq     9f
        mr      %r14, %r8
        lis     %r23, UART_HI
        ori     %r23, %r23, UART_LO
        andi.   %r0, %r14, 0x80
        bne     5f
        li      %r15, 0                 # 2661 EPCI, registers every 2 bytes (firmware 0x124200)
        addi    %r23, %r23, 2           # status register
        bl      probe
        cmpwi   %r9, 0
        beq     9f
        lis     %r19, UART_HI
        ori     %r19, %r19, UART_LO
        li      %r16, 2                 # status, bit 0 TxRDY
        li      %r17, 0x01
        lbz     %r6, 6(%r19)            # reading CR also resets the MR1/MR2 pointer
        andi.   %r6, %r6, 0xFA          # TxEN and RxEN off while reprogramming
        stb     %r6, 6(%r19)
        li      %r6, MR1_8N1
        stb     %r6, 4(%r19)
        li      %r6, MR2_9600
        stb     %r6, 4(%r19)
        li      %r6, CR_ON
        stb     %r6, 6(%r19)
        b       9f
5:      li      %r15, 1                 # 16450/16550 family, registers every byte (firmware 0x122e34)
        addi    %r23, %r23, 5           # LSR
        bl      probe
        cmpwi   %r9, 0
        beq     9f
        lis     %r19, UART_HI
        ori     %r19, %r19, UART_LO
        li      %r16, 5                 # LSR, bit 5 THR empty
        li      %r17, 0x20
        li      %r6, 0
        stb     %r6, 1(%r19)            # IER: no interrupts
        eieio
        li      %r6, 0x80
        stb     %r6, 3(%r19)            # LCR: DLAB
        eieio
        li      %r6, UART_DIV           # divisor: 1 = 115200 at 1.8432 MHz
        stb     %r6, 0(%r19)
        eieio
        li      %r6, 0
        stb     %r6, 1(%r19)
        eieio
        li      %r6, 0x03               # LCR: 8N1, DLAB off
        stb     %r6, 3(%r19)
        eieio
        li      %r6, 0x07               # FCR: FIFOs on and cleared (ignored by a 16450)
        stb     %r6, 2(%r19)
        eieio
        li      %r6, 0x03               # MCR: DTR, RTS; no loopback, no auto flow control
        stb     %r6, 4(%r19)
        eieio
9:      lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# putc: send r3 to RS-232 and the screen (clobbers r0, r3..r12; keeps r13..r31)
putc:
        mflr    %r12
        bl      uart_putc
        bl      screen_putc
        mtlr    %r12
        blr

# uart_putc: send r3 (leaf; clobbers r5, r6). If TX ready does not come within about 1 s (a 2661 without
# CTS, for example), RS-232 output is switched off for good (r19 = 0) so the screen keeps up.
uart_putc:
        cmpwi   %r19, 0
        beqlr
        lis     %r5, 0x0010
1:      li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        lbzx    %r6, %r19, %r16         # status register of the chip in use
        and.    %r6, %r6, %r17          # TX ready
        bne     2f
        addic.  %r5, %r5, -1
        bne     1b
        li      %r19, 0
        blr
2:      stb     %r3, 0(%r19)
        blr

# uart_getc: r3 = received character, or -1 if none is waiting (does not wait). Leaf; clobbers r6.
# 16550: LSR (+5) bit 0 data ready. 2661: status (+2) bit 1 RxRDY. Data register at +0 for both.
uart_getc:
        li      %r3, -1
        cmpwi   %r19, 0
        beqlr
        lbzx    %r6, %r19, %r16
        cmpwi   %r15, 0
        bne     1f
        srwi    %r6, %r6, 1             # 2661: RxRDY is bit 1
1:      andi.   %r6, %r6, 0x01
        beqlr
        lbz     %r3, 0(%r19)
        blr

# puts: send the NUL-terminated string at r3
puts:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        stw     %r31, 12(%r1)
        mr      %r31, %r3
1:      lbz     %r3, 0(%r31)
        cmpwi   %r3, 0
        beq     2f
        bl      putc
        addi    %r31, %r31, 1
        b       1b
2:      lwz     %r31, 12(%r1)
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# puthex: send r3 as r4 hex digits (1..8)
puthex:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        stw     %r30, 8(%r1)
        stw     %r31, 12(%r1)
        mr      %r30, %r4
        subfic  %r6, %r4, 8
        slwi    %r6, %r6, 2
        slw     %r31, %r3, %r6          # first digit to the top nibble
1:      rlwinm  %r3, %r31, 4, 28, 31
        slwi    %r31, %r31, 4
        cmpwi   %r3, 10
        blt     2f
        addi    %r3, %r3, 7
2:      addi    %r3, %r3, 0x30
        bl      putc
        addic.  %r30, %r30, -1
        bne     1b
        lwz     %r30, 8(%r1)
        lwz     %r31, 12(%r1)
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# dump_bytes: print r4 bytes from r3 as " xx" each, every read a bus probe ("--" = bus error)
dump_bytes:
        mflr    %r0
        stwu    %r1, -32(%r1)
        stw     %r0, 36(%r1)
        stw     %r30, 8(%r1)
        stw     %r31, 12(%r1)
        stw     %r23, 16(%r1)
        stw     %r24, 20(%r1)
        mr      %r30, %r3
        mr      %r31, %r4
1:      mr      %r23, %r30
        li      %r24, 1
        bl      probe
        cmpwi   %r9, 0
        bne     2f
        PRINT   " --"
        b       3f
2:      stw     %r8, 24(%r1)            # PRINT clobbers r5..r12
        PRINT   " "
        lwz     %r3, 24(%r1)
        li      %r4, 2
        bl      puthex
3:      addi    %r30, %r30, 1
        addic.  %r31, %r31, -1
        bne     1b
        lwz     %r24, 20(%r1)
        lwz     %r23, 16(%r1)
        lwz     %r31, 12(%r1)
        lwz     %r30, 8(%r1)
        lwz     %r0, 36(%r1)
        mtlr    %r0
        addi    %r1, %r1, 32
        blr

# ---------------------------------------------------------------- screen
# vga_init: probe the 65545, replay the firmware's 640x480 init, set a palette, clear,
# and enable the console. Applies the SHARP-panel list when 0x3420_0000 says so (firmware
# option 0x3B: bit 3 = TFT present, bits 7..4 = 0).
vga_init:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        addi    %r7, %r28, SCR_LO
        li      %r6, 0
        stw     %r6, 0(%r7)
        stw     %r6, 4(%r7)
        stw     %r6, 8(%r7)             # disabled until the chip answers
        lis     %r23, 0x3000
        ori     %r23, %r23, 0x3CC       # misc output register (read)
        li      %r24, 1
        bl      probe                   # for the diag line only: answers before the enable?
        addi    %r7, %r28, SCR_LO
        stw     %r9, 16(%r7)
        lis     %r4, 0x3000             # 0x3C3 = 1: video subsystem enable, the firmware's first
        li      %r5, 1                  # 65545 write (0x706f0); until then the chip ignores its ports
        stb     %r5, 0x3C3(%r4)
        eieio
        bl      probe
        cmpwi   %r9, 0
        beq     9f
        bl      gen_addr
        addi    %r3, %r11, vga_list_a - gen_base
        bl      vga_replay
        lis     %r6, 0x3420
        lbz     %r6, 0(%r6)             # CPU-board status: TFT type
        andi.   %r0, %r6, 0x08
        beq     1f
        andi.   %r0, %r6, 0xF0
        bne     1f
        bl      gen_addr
        addi    %r3, %r11, vga_list_sharp - gen_base
        bl      vga_replay
1:      bl      gen_addr
        addi    %r3, %r11, vga_list_b - gen_base
        bl      vga_replay
        lis     %r4, 0x3000             # palette: 0 dark blue (a lit screen shows the init worked), 1 white
        li      %r5, 0
        stb     %r5, 0x3C8(%r4)
        eieio
        stb     %r5, 0x3C9(%r4)         # entry 0: 0, 0, 40
        eieio
        stb     %r5, 0x3C9(%r4)
        eieio
        li      %r5, 40
        stb     %r5, 0x3C9(%r4)
        eieio
        li      %r5, 63
        li      %r6, 3
3:      stb     %r5, 0x3C9(%r4)         # entry 1: 63, 63, 63
        eieio
        addic.  %r6, %r6, -1
        bne     3b
        lis     %r4, FB_HI              # clear 640 x 480 bytes
        lis     %r5, 1
        ori     %r5, %r5, 76800 - 65536 # 76800 words
        mtctr   %r5
        li      %r5, 0
        addi    %r4, %r4, -4
4:      stwu    %r5, 4(%r4)
        bdnz    4b
        addi    %r7, %r28, SCR_LO
        li      %r6, 1
        stw     %r6, 8(%r7)
9:      lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr

# vga_replay: write the (port, value) list at r3 to 0x3000_0000 + port, until port 0xFFFF
vga_replay:
1:      lhz     %r4, 0(%r3)
        cmplwi  %r4, 0xFFFF
        beqlr
        lhz     %r5, 2(%r3)
        addis   %r4, %r4, 0x3000
        stb     %r5, 0(%r4)
        eieio
        addi    %r3, %r3, 4
        b       1b

# screen_at: move the console cursor to row r3, column 0
screen_at:
        addi    %r7, %r28, SCR_LO
        stw     %r3, 0(%r7)
        li      %r6, 0
        stw     %r6, 4(%r7)
        blr

# screen_putc: draw r3 at the cursor (CR, LF and backspace handled; 80 x 30; wraps back to SCR_WRAP).
# Clobbers r0, r3..r11. Its return address is kept in the state block (+12), not in r12, which putc owns.
screen_putc:
        addi    %r7, %r28, SCR_LO
        lwz     %r8, 8(%r7)
        cmpwi   %r8, 0
        beqlr
        mflr    %r0
        stw     %r0, 12(%r7)            # save LR in the state block (putc keeps its own in r12)
        lwz     %r9, 0(%r7)             # row
        lwz     %r10, 4(%r7)            # column
        cmpwi   %r3, 13
        bne     1f
        li      %r10, 0
        b       8f
1:      cmpwi   %r3, 10
        bne     2f
        addi    %r9, %r9, 1
        b       7f
2:      cmpwi   %r3, 8
        bne     21f
        cmpwi   %r10, 0
        beq     8f
        addi    %r10, %r10, -1          # backspace: one column left (the caller draws the blank)
        b       8f
21:     cmpwi   %r3, 0x20
        blt     8f
        cmpwi   %r3, 0x7E
        bgt     8f
        bl      gen_addr
        addi    %r11, %r11, font8x16 - gen_base
        addi    %r5, %r3, -0x20
        slwi    %r5, %r5, 4
        add     %r5, %r11, %r5          # glyph
        mulli   %r4, %r9, 10240         # 16 lines x 640 bytes per text row
        slwi    %r6, %r10, 3
        add     %r4, %r4, %r6
        addis   %r4, %r4, FB_HI         # top-left pixel of the cell
        li      %r6, 16
        mtctr   %r6
3:      lbz     %r6, 0(%r5)
        addi    %r5, %r5, 1
        li      %r8, 0
4:      andi.   %r0, %r6, 0x80
        li      %r3, BG
        beq     5f
        li      %r3, FG
5:      stbx    %r3, %r4, %r8
        slwi    %r6, %r6, 1
        addi    %r8, %r8, 1
        cmpwi   %r8, 8
        blt     4b
        addi    %r4, %r4, 640
        bdnz    3b
        addi    %r10, %r10, 1
        cmpwi   %r10, 80
        blt     8f
        li      %r10, 0
        addi    %r9, %r9, 1
7:      cmpwi   %r9, 30
        blt     6f
        li      %r9, SCR_WRAP
6:
        .ifdef  SCR_CLEAR_LF
        mulli   %r4, %r9, 10240         # clear the new row (BG = 0), 2560 words
        addis   %r4, %r4, FB_HI
        addi    %r4, %r4, -4
        li      %r6, 2560
        mtctr   %r6
        li      %r6, 0
61:     stwu    %r6, 4(%r4)
        bdnz    61b
        .endif
8:      stw     %r9, 0(%r7)
        stw     %r10, 4(%r7)
        lwz     %r0, 12(%r7)
        mtlr    %r0
        blr

# gen_addr: r11 = address of gen_base (position independent; clobbers r0)
gen_addr:
        mflr    %r0
        bl      1f
1:      mflr    %r11
        mtlr    %r0
        addi    %r11, %r11, gen_base - 1b
        blr
