# Input routine for the boot's LZSS decoder (0xc254), reading a file that was uploaded into DRAM:
#   memsrc(r3 = buffer, r4 = n): copy up to n bytes from the source, return the count, or -1 when nothing is
#   left (the same contract as the boot's floppy/flash reader 0xbad8).
# The source pointer and the bytes left are two words at 0x01F0_0F00 / 0x01F0_0F04, set with "ww" before the
# decode. Position independent; mon.py fwload loads it at 0x01F0_0000. Build: build.py --code fw_memsrc.S
        .text
        lis     %r9, 0x01F0
        ori     %r9, %r9, 0x0F00
        lwz     %r5, 0(%r9)             # source
        lwz     %r6, 4(%r9)             # bytes left
        cmpwi   %r6, 0
        ble     9f
        cmplw   %r4, %r6
        ble     1f
        mr      %r4, %r6
1:      mtctr   %r4
        addi    %r7, %r3, -1
        addi    %r8, %r5, -1
2:      lbzu    %r10, 1(%r8)
        stbu    %r10, 1(%r7)
        bdnz    2b
        add     %r5, %r5, %r4
        subf    %r6, %r4, %r6
        stw     %r5, 0(%r9)
        stw     %r6, 4(%r9)
        lis     %r9, 0x3480             # watchdog
        stb     %r9, 0(%r9)
        mr      %r3, %r4
        blr
9:      li      %r3, -1
        blr
