/* SPDX-License-Identifier: GPL-3.0-only */
/* Only operations unavailable in ISO C. Hardware policy lives in C. */
.text
.global cpm_arch_in8
.type cpm_arch_in8,@function
cpm_arch_in8:
    movw %di,%dx
    xorl %eax,%eax
    inb %dx,%al
    ret
.global cpm_arch_out8
.type cpm_arch_out8,@function
cpm_arch_out8:
    movw %di,%dx
    movb %sil,%al
    outb %al,%dx
    ret
.global cpm_arch_halt
.type cpm_arch_halt,@function
cpm_arch_halt:
    cli
1:  hlt
    jmp 1b
.section .note.GNU-stack,"",@progbits
