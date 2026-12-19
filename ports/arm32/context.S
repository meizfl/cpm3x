/* SPDX-License-Identifier: GPL-3.0-only */
.syntax unified
#if defined(__thumb__)
.thumb
#else
.arm
#endif
.text
.global cpm_arch_context_switch
.type cpm_arch_context_switch,%function
#if defined(__thumb__)
.thumb_func
#endif
cpm_arch_context_switch:
#if defined(__ARM_FP) && __ARM_FP
    vpush {d8-d15}
    vmrs r2,fpscr
    push {r2,r3}
#endif
    stmdb sp!,{r4-r11,lr}
    str sp,[r0]
    mov sp,r1
    ldmia sp!,{r4-r11,lr}
#if defined(__ARM_FP) && __ARM_FP
    pop {r2,r3}
    vmsr fpscr,r2
    vpop {d8-d15}
#endif
    bx lr
.global cpm_arch_thread_start
.type cpm_arch_thread_start,%function
#if defined(__thumb__)
.thumb_func
#endif
cpm_arch_thread_start:
    mov r0,r4
    blx r5
    udf #0
.global cpm_arch_initial_fp
.type cpm_arch_initial_fp,%function
#if defined(__thumb__)
.thumb_func
#endif
cpm_arch_initial_fp:
#if defined(__ARM_FP) && __ARM_FP
    vmrs r1,fpscr
    str r1,[r0,#36]
#endif
    bx lr
.section .note.GNU-stack,"",%progbits
