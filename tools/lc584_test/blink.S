# LC584 minimal load test: blink the front-panel LED forever (about 0.3 s on, 0.3 s off).
# Uses no timebase, no RS-232 and no display, so it shows only that the boot monitor loaded and
# started the program. Entry 0x00040000, MSR from boot = 0xB030 (docs/02). Build: build.py blink.S

        .set    STACK_HI,   0x003E
        .set    WDOG_HI,    0x3480

        .text
        .globl  _start
_start:
        mfmsr   %r3
        rlwinm  %r3, %r3, 0, 17, 15     # clear EE
        mtmsr   %r3
        isync
        lis     %r1, STACK_HI
        ori     %r1, %r1, 0xFF00
        lis     %r20, WDOG_HI
loop:   li      %r3, 1
        bl      led_set
        lis     %r3, DLY_SHORT
        bl      delay
        li      %r3, 0
        bl      led_set
        lis     %r3, DLY_SHORT
        bl      delay
        b       loop

        .include "lc584_led.inc"
