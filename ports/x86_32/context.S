/* SPDX-License-Identifier: GPL-3.0-only */
.text
.global cpm_arch_context_switch
.type cpm_arch_context_switch,@function
cpm_arch_context_switch:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp),%eax
    movl 24(%esp),%edx
#if defined(CPM_CONTEXT_NO_FPU)
#elif defined(__SSE__)
    subl $524,%esp
    fxsave (%esp)
#else
    subl $108,%esp
    fnsave (%esp)
#endif
    movl %esp,(%eax)
    movl %edx,%esp
#if defined(CPM_CONTEXT_NO_FPU)
#elif defined(__SSE__)
    fxrstor (%esp)
    addl $524,%esp
#else
    frstor (%esp)
    addl $108,%esp
#endif
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
.global cpm_arch_thread_start
.type cpm_arch_thread_start,@function
cpm_arch_thread_start:
    subl $12,%esp
    pushl %edi
    call *%esi
    ud2
.global cpm_arch_initial_fp
.type cpm_arch_initial_fp,@function
cpm_arch_initial_fp:
    movl 4(%esp),%eax
#if defined(CPM_CONTEXT_NO_FPU)
#elif defined(__SSE__)
    fxsave (%eax)
#else
    fnsave (%eax)
    frstor (%eax)
#endif
    ret
.section .note.GNU-stack,"",@progbits
