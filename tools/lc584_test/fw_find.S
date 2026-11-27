# find(r3 = start, r4 = length, r5 = pattern, r6 = pattern length): address of the first match, or 0.
# Position independent; load anywhere free (mon.py load fw_find.code 1000000), pattern with "wb".
# Build: build.py --code fw_find.S
        .text
        mr      %r7, %r3
        subf    %r4, %r6, %r4           # last start position = start + length - plen
        add     %r4, %r3, %r4
1:      cmplw   %r7, %r4
        bgt     9f
        li      %r8, 0
2:      lbzx    %r9, %r7, %r8
        lbzx    %r10, %r5, %r8
        cmpw    %r9, %r10
        bne     3f
        addi    %r8, %r8, 1
        cmpw    %r8, %r6
        blt     2b
        mr      %r3, %r7
        blr
3:      addi    %r7, %r7, 1
        andi.   %r9, %r7, 0xFFF         # watchdog every 4 KB
        bne     1b
        lis     %r9, 0x3480
        stb     %r9, 0(%r9)
        b       1b
9:      li      %r3, 0
        blr
