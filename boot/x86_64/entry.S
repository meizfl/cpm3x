/* SPDX-License-Identifier: GPL-3.0-only */
/* Mandatory CPU mode/stack entry only. Tables and OS logic are C. */
.section .multiboot2,"a"
.balign 8
header:
.long 0xe85250d6,0
.long header_end-header
.long -(0xe85250d6+(header_end-header))
.short 5,1
.long 20
.long 1024,768,32
.balign 8
.short 0,0
.long 8
header_end:
.section .boot.text,"ax"
.code32
.global _start
_start:
    cli
    cld
    movl %eax,boot_magic
    movl %ebx,boot_info
    movl $cpm_boot_stack+65536,%esp
    xorl %ebp,%ebp
    call cpm_bootstrap_paging
    movl %eax,%cr3
    movl %cr4,%eax
    orl $0x620,%eax
    movl %eax,%cr4
    movl $0xc0000080,%ecx
    rdmsr
    orl $0x100,%eax
    wrmsr
    lgdt cpm_boot_gdt
    movl %cr0,%eax
    andl $0xfffffffb,%eax
    orl $0x80000003,%eax
    movl %eax,%cr0
    ljmp $8,$long_mode
.code64
long_mode:
    movw $16,%ax
    movw %ax,%ds
    movw %ax,%es
    movw %ax,%ss
    xorw %ax,%ax
    movw %ax,%fs
    movw %ax,%gs
    movl boot_magic(%rip),%edi
    movl boot_info(%rip),%esi
    movabs $cpm_kernel_start,%rax
    call *%rax
    jmp cpm_arch_halt
.section .boot.data,"aw"
boot_magic: .long 0
boot_info: .long 0
.section .note.GNU-stack,"",@progbits
