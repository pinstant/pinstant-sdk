/* SPDX-License-Identifier: MIT */
.text
.global setjmp
.global longjmp
#ifdef __arm__
.arm
.fpu neon-vfpv4
setjmp:
    stmia r0!,{r4-r11,sp,lr}
    vstmia r0!,{d8-d15}
    mov r0,#0
    bx lr
longjmp:
    ldmia r0!,{r4-r11,sp,lr}
    vldmia r0!,{d8-d15}
    cmp r1,#0
    moveq r1,#1
    mov r0,r1
    bx lr
#else
setjmp:
    mov %rbx,0(%rdi)
    mov %rbp,8(%rdi)
    mov %r12,16(%rdi)
    mov %r13,24(%rdi)
    mov %r14,32(%rdi)
    mov %r15,40(%rdi)
    lea 8(%rsp),%rax
    mov %rax,48(%rdi)
    mov (%rsp),%rax
    mov %rax,56(%rdi)
    xor %eax,%eax
    ret
longjmp:
    mov 0(%rdi),%rbx
    mov 8(%rdi),%rbp
    mov 16(%rdi),%r12
    mov 24(%rdi),%r13
    mov 32(%rdi),%r14
    mov 40(%rdi),%r15
    mov 48(%rdi),%rsp
    cmp $1,%esi
    adc $0,%esi
    mov %esi,%eax
    jmp *56(%rdi)
.section .note.GNU-stack,"",@progbits
#endif
