/* SPDX-License-Identifier: GPL-3.0-only */
.text
.global cpm_arch_context_switch
.type cpm_arch_context_switch,%function
cpm_arch_context_switch:
    sub sp,sp,#176
    stp x19,x20,[sp,#0]
    stp x21,x22,[sp,#16]
    stp x23,x24,[sp,#32]
    stp x25,x26,[sp,#48]
    stp x27,x28,[sp,#64]
    stp x29,x30,[sp,#80]
    stp d8,d9,[sp,#96]
    stp d10,d11,[sp,#112]
    stp d12,d13,[sp,#128]
    stp d14,d15,[sp,#144]
    mrs x2,fpcr
    mrs x3,fpsr
    stp x2,x3,[sp,#160]
    mov x2,sp
    str x2,[x0]
    mov sp,x1
    ldp x19,x20,[sp,#0]
    ldp x21,x22,[sp,#16]
    ldp x23,x24,[sp,#32]
    ldp x25,x26,[sp,#48]
    ldp x27,x28,[sp,#64]
    ldp x29,x30,[sp,#80]
    ldp d8,d9,[sp,#96]
    ldp d10,d11,[sp,#112]
    ldp d12,d13,[sp,#128]
    ldp d14,d15,[sp,#144]
    ldp x2,x3,[sp,#160]
    msr fpcr,x2
    msr fpsr,x3
    add sp,sp,#176
    ret
.global cpm_arch_thread_start
.type cpm_arch_thread_start,%function
cpm_arch_thread_start:
    mov x0,x19
    blr x20
    brk #0
.global cpm_arch_initial_fp
.type cpm_arch_initial_fp,%function
cpm_arch_initial_fp:
    mrs x2,fpcr
    mrs x3,fpsr
    stp x2,x3,[x0,#160]
    ret
.section .note.GNU-stack,"",%progbits
