/* SPDX-License-Identifier: GPL-3.0-only */
/* SysV AMD64 callee-saved context. IRQ/preemption state belongs to the port. */
.text
.global cpm_x86_64_context_switch
.type cpm_x86_64_context_switch,@function
cpm_x86_64_context_switch:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp,(%rdi)
    movq %rsi,%rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
.size cpm_x86_64_context_switch,.-cpm_x86_64_context_switch
.global cpm_x86_64_thread_start
.type cpm_x86_64_thread_start,@function
cpm_x86_64_thread_start:
    subq $8,%rsp
    movq %r12,%rdi
    call *%r13
    ud2
.size cpm_x86_64_thread_start,.-cpm_x86_64_thread_start
.section .note.GNU-stack,"",@progbits
