@ hevc_arm.S - the run-time helpers for 64-bit division that the compiler calls on Windows on ARM: the divisor comes in r0:r1, the
@ number in r2:r3, and the quotient goes back in r0:r1 and the remainder in r2:r3. The work is done in C (hevc.c).
    .syntax unified
    .thumb
    .text

    .macro divide name, with
    .globl \name
    .p2align 2
    .thumb_func
\name:
    push    {r4, r5, r6, lr}
    sub     sp, sp, #16             @ [sp]: the third argument; [sp, #8]: the remainder
    mov     r4, r0
    mov     r5, r1
    mov     r0, r2
    mov     r1, r3
    mov     r2, r4
    mov     r3, r5
    add     r6, sp, #8
    str     r6, [sp]
    bl      \with
    ldrd    r2, r3, [sp, #8]
    add     sp, sp, #16
    pop     {r4, r5, r6, pc}
    .endm

    divide  __rt_udiv64, hevc_udivmod64
    divide  __rt_sdiv64, hevc_sdivmod64
