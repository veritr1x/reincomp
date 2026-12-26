// nier_probe_stub.s -- entry stub of the bring-up probes (nier_probe.c). A probed function's
// first 20 bytes jump here with x17 = the function's address. Every argument register is
// kept, nier_probe_hit(x17, x0) logs the hit and puts the original bytes back, and the function
// then runs from its start as if nothing had happened.
    .text
    .align 2
    .global nier_probe_stub
    .type nier_probe_stub, %function
nier_probe_stub:
    sub sp, sp, #0x160
    stp x0, x1, [sp, #0x00]
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x19, [sp, #0x80]
    stp x29, x30, [sp, #0x90]
    stp q0, q1, [sp, #0xa0]
    stp q2, q3, [sp, #0xc0]
    stp q4, q5, [sp, #0xe0]
    stp q6, q7, [sp, #0x100]
    mov x19, x17
    mov x2, x29
    mov x3, x30
    mov x1, x0
    mov x0, x17
    bl nier_probe_hit
    mov x16, x19
    ldp x0, x1, [sp, #0x00]
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x19, [sp, #0x80]
    ldp x29, x30, [sp, #0x90]
    ldp q0, q1, [sp, #0xa0]
    ldp q2, q3, [sp, #0xc0]
    ldp q4, q5, [sp, #0xe0]
    ldp q6, q7, [sp, #0x100]
    add sp, sp, #0x160
    br x16
    .size nier_probe_stub, .-nier_probe_stub
