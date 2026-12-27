/* The Go compiler reserves x18 on AArch64. Each libnx thread keeps its
 * bridge state there while executing Go. Never run C code on a goroutine's
 * small, movable stack. See tools/build_bunker_server.py for the call site. */
.section .text.nxgo_entry, "ax", %progbits
.align 4
.global nxgo_entry
.type nxgo_entry, %function
nxgo_entry:
    mov x18, x0
    mov x17, sp
    str x17, [x18, #8]
    ldp x17, x16, [x18, #16]
    mov sp, x16
    mov x16, xzr
    mov x28, xzr
    mov x29, xzr
    mov x0, xzr
    br x17

.global nxgo_bridge
.type nxgo_bridge, %function
nxgo_bridge:
    mov x17, sp
    str x17, [x18, #32]
    str x30, [x18, #40]
    ldr x17, [x18, #8]
    mov sp, x17
    sub sp, sp, #672
    stp x1, x2, [sp, #0]
    stp x3, x4, [sp, #16]
    stp x5, x6, [sp, #32]
    stp x7, x8, [sp, #48]
    stp x9, x10, [sp, #64]
    stp x11, x12, [sp, #80]
    stp x13, x14, [sp, #96]
    stp x15, x16, [sp, #112]
    stp x18, x30, [sp, #128]
    mrs x17, nzcv
    str x17, [sp, #144]
    stp q0, q1, [sp, #160]
    stp q2, q3, [sp, #192]
    stp q4, q5, [sp, #224]
    stp q6, q7, [sp, #256]
    stp q8, q9, [sp, #288]
    stp q10, q11, [sp, #320]
    stp q12, q13, [sp, #352]
    stp q14, q15, [sp, #384]
    stp q16, q17, [sp, #416]
    stp q18, q19, [sp, #448]
    stp q20, q21, [sp, #480]
    stp q22, q23, [sp, #512]
    stp q24, q25, [sp, #544]
    stp q26, q27, [sp, #576]
    stp q28, q29, [sp, #608]
    stp q30, q31, [sp, #640]
    mov x6, x8
    mov x7, x18
    bl nxgo_call
    ldp q0, q1, [sp, #160]
    ldp q2, q3, [sp, #192]
    ldp q4, q5, [sp, #224]
    ldp q6, q7, [sp, #256]
    ldp q8, q9, [sp, #288]
    ldp q10, q11, [sp, #320]
    ldp q12, q13, [sp, #352]
    ldp q14, q15, [sp, #384]
    ldp q16, q17, [sp, #416]
    ldp q18, q19, [sp, #448]
    ldp q20, q21, [sp, #480]
    ldp q22, q23, [sp, #512]
    ldp q24, q25, [sp, #544]
    ldp q26, q27, [sp, #576]
    ldp q28, q29, [sp, #608]
    ldp q30, q31, [sp, #640]
    ldr x17, [sp, #144]
    msr nzcv, x17
    ldp x1, x2, [sp, #0]
    ldp x3, x4, [sp, #16]
    ldp x5, x6, [sp, #32]
    ldp x7, x8, [sp, #48]
    ldp x9, x10, [sp, #64]
    ldp x11, x12, [sp, #80]
    ldp x13, x14, [sp, #96]
    ldp x15, x16, [sp, #112]
    ldp x18, x30, [sp, #128]
    ldr x17, [x18, #32]
    mov sp, x17
    ret
