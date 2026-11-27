# One pass of the LC584 9.3.0 firmware's main loop (main_loop 0x19e9dc): cadaloops_step(0x31C51C, 0), then the
# user-event check 0x1a7c9c and, if it reports an event, its handler 0x1a747c. Returns 1 if an event was
# handled, else 0. For the monitor's "n" (interrupts on during each pass): load at 0x01F01000, n 1f01000.
# Position independent; the firmware calls are absolute. Build: build.py --code fw_mainpass.S
        .text
        mflr    %r0
        stwu    %r1, -16(%r1)
        stw     %r0, 20(%r1)
        stw     %r31, 12(%r1)
        lis     %r3, 0x0032
        addi    %r3, %r3, -0x3AE4       # 0x31C51C: the CADALOOPS state
        li      %r4, 0
        lis     %r12, 0x0019
        ori     %r12, %r12, 0xECBC      # cadaloops_step
        mtctr   %r12
        bctrl
        li      %r31, 0
        lis     %r12, 0x001A
        ori     %r12, %r12, 0x7C9C      # user event pending?
        mtctr   %r12
        bctrl
        cmpwi   %r3, 0
        beq     1f
        lis     %r12, 0x001A
        ori     %r12, %r12, 0x747C      # handle it
        mtctr   %r12
        bctrl
        li      %r31, 1
1:      mr      %r3, %r31
        lwz     %r31, 12(%r1)
        lwz     %r0, 20(%r1)
        mtlr    %r0
        addi    %r1, %r1, 16
        blr
