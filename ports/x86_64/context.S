/* SPDX-License-Identifier: GPL-3.0-only */
/* SysV AMD64 callee-saved context. IRQ/preemption state belongs to the port. */
.text
.global cpm_arch_context_switch
.type cpm_arch_context_switch,@function
cpm_arch_context_switch:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $520,%rsp
    fxsave64 (%rsp)
    movq %rsp,(%rdi)
    movq %rsi,%rsp
    fxrstor64 (%rsp)
    addq $520,%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.size cpm_arch_context_switch,.-cpm_arch_context_switch
.global cpm_arch_thread_start
.type cpm_arch_thread_start,@function
cpm_arch_thread_start:
    movq %r12,%rdi
    call *%r13
    ud2
.size cpm_arch_thread_start,.-cpm_arch_thread_start
.global cpm_arch_initial_fp
.type cpm_arch_initial_fp,@function
cpm_arch_initial_fp:
    fxsave64 (%rdi)
    ret
.section .note.GNU-stack,"",@progbits
