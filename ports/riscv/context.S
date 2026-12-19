/* SPDX-License-Identifier: GPL-3.0-only */
#if __riscv_xlen == 64
#define REG 8
#define LOAD ld
#define STORE sd
#else
#define REG 4
#define LOAD lw
#define STORE sw
#endif
#define GPRS ((13*REG+15)&-16)
#if defined(__riscv_float_abi_double)
#define FREG 8
#define FLOAD fld
#define FSTORE fsd
#elif defined(__riscv_float_abi_single)
#define FREG 4
#define FLOAD flw
#define FSTORE fsw
#else
#define FREG 0
#endif
#if defined(__riscv_flen)
#define FRAME (GPRS+12*FREG+16)
#else
#define FRAME GPRS
#endif
.text
.global cpm_arch_context_switch
.type cpm_arch_context_switch,@function
cpm_arch_context_switch:
    addi sp,sp,-FRAME
    STORE s0,0*REG(sp)
    STORE s1,1*REG(sp)
    STORE s2,2*REG(sp)
    STORE s3,3*REG(sp)
    STORE s4,4*REG(sp)
    STORE s5,5*REG(sp)
    STORE s6,6*REG(sp)
    STORE s7,7*REG(sp)
    STORE s8,8*REG(sp)
    STORE s9,9*REG(sp)
    STORE s10,10*REG(sp)
    STORE s11,11*REG(sp)
    STORE ra,12*REG(sp)
#if FREG
    FSTORE fs0,GPRS+0*FREG(sp)
    FSTORE fs1,GPRS+1*FREG(sp)
    FSTORE fs2,GPRS+2*FREG(sp)
    FSTORE fs3,GPRS+3*FREG(sp)
    FSTORE fs4,GPRS+4*FREG(sp)
    FSTORE fs5,GPRS+5*FREG(sp)
    FSTORE fs6,GPRS+6*FREG(sp)
    FSTORE fs7,GPRS+7*FREG(sp)
    FSTORE fs8,GPRS+8*FREG(sp)
    FSTORE fs9,GPRS+9*FREG(sp)
    FSTORE fs10,GPRS+10*FREG(sp)
    FSTORE fs11,GPRS+11*FREG(sp)
#endif
#if defined(__riscv_flen)
    frcsr t0
    sw t0,FRAME-16(sp)
#endif
    STORE sp,0(a0)
    mv sp,a1
    LOAD s0,0*REG(sp)
    LOAD s1,1*REG(sp)
    LOAD s2,2*REG(sp)
    LOAD s3,3*REG(sp)
    LOAD s4,4*REG(sp)
    LOAD s5,5*REG(sp)
    LOAD s6,6*REG(sp)
    LOAD s7,7*REG(sp)
    LOAD s8,8*REG(sp)
    LOAD s9,9*REG(sp)
    LOAD s10,10*REG(sp)
    LOAD s11,11*REG(sp)
    LOAD ra,12*REG(sp)
#if FREG
    FLOAD fs0,GPRS+0*FREG(sp)
    FLOAD fs1,GPRS+1*FREG(sp)
    FLOAD fs2,GPRS+2*FREG(sp)
    FLOAD fs3,GPRS+3*FREG(sp)
    FLOAD fs4,GPRS+4*FREG(sp)
    FLOAD fs5,GPRS+5*FREG(sp)
    FLOAD fs6,GPRS+6*FREG(sp)
    FLOAD fs7,GPRS+7*FREG(sp)
    FLOAD fs8,GPRS+8*FREG(sp)
    FLOAD fs9,GPRS+9*FREG(sp)
    FLOAD fs10,GPRS+10*FREG(sp)
    FLOAD fs11,GPRS+11*FREG(sp)
#endif
#if defined(__riscv_flen)
    lw t0,FRAME-16(sp)
    fscsr t0
#endif
    addi sp,sp,FRAME
    ret
.global cpm_arch_thread_start
.type cpm_arch_thread_start,@function
cpm_arch_thread_start:
    mv a0,s0
    jalr s1
    ebreak
.global cpm_arch_initial_fp
.type cpm_arch_initial_fp,@function
cpm_arch_initial_fp:
#if defined(__riscv_flen)
    frcsr t0
    sw t0,FRAME-16(a0)
#endif
    ret
.section .note.GNU-stack,"",@progbits
