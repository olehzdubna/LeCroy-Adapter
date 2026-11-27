# Front-panel LED and timebase-free delays for the LC584 test programs. Needs r20 = watchdog (0x3480_0000).
#
# The LED is the bit the main firmware writes with front_led_set (0x2ed47c): ser_shift(0x3440_D000,
# write, flags 0x3A, 1 bit) = one byte at 0x3440_D100 (bit 7 = LED), latch strobe at 0x3440_D200,
# deselect at 0x3440_F000, a watchdog write before each access. The firmware lights it while the
# screen saver has the display off (0x2ed4d0), so 1 = on is the likely polarity.

        .set    LED_HI,     0x3440
        .set    DLY_SHORT,  0x0010          # delay counts / 0x10000 (one I/O write per count)
        .set    DLY_PAUSE,  0x0040

# led_set: LED on (r3 != 0) or off. Leaf; clobbers r5, r6.
led_set:
        lis     %r5, LED_HI
        ori     %r5, %r5, 0xD000
        li      %r6, 0
        stb     %r6, 0(%r20)            # watchdog
        cmpwi   %r3, 0
        beq     1f
        li      %r6, 0x80
1:      stb     %r6, 0x100(%r5)         # data bit
        eieio
        li      %r6, 0
        stb     %r6, 0(%r20)
        stb     %r6, 0x200(%r5)         # latch
        eieio
        stb     %r6, 0(%r20)
        ori     %r5, %r5, 0xF000        # 0x3440_F000: deselect all
        stb     %r6, 0(%r5)
        eieio
        blr

# delay: r3 watchdog writes back to back (16 MHz bus: very roughly 0.3 us each). Needs no timebase.
# Leaf; clobbers r6, CTR.
delay:
        mtctr   %r3
        li      %r6, 0
1:      stb     %r6, 0(%r20)
        bdnz    1b
        blr

# blink: checkpoint code, r3 flashes (about 0.3 s on, 0.3 s off), then about 1 s dark.
blink:
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        stw     %r31, 12(%r1)
        mr      %r31, %r3
1:      li      %r3, 1
        bl      led_set
        lis     %r3, DLY_SHORT
        bl      delay
        li      %r3, 0
        bl      led_set
        lis     %r3, DLY_SHORT
        bl      delay
        addic.  %r31, %r31, -1
        bne     1b
        lis     %r3, DLY_PAUSE
        bl      delay
        lwz     %r31, 12(%r1)
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr
