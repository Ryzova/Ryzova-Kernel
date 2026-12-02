/* SPDX-License-Identifier: GPL-3.0-only */
/* Exit successfully when all three UID slots agree with the effective UID. */
.global _start
.text
_start:
    sub $16, %rsp
    mov %rsp, %rdi
    lea 4(%rsp), %rsi
    lea 8(%rsp), %rdx
    mov $118, %eax
    syscall
    test %rax, %rax
    jne failure
    mov $107, %eax
    syscall
    cmp %eax, (%rsp)
    jne failure
    cmp %eax, 4(%rsp)
    jne failure
    cmp %eax, 8(%rsp)
    jne failure
    xor %edi, %edi
    jmp finish
failure:
    mov $1, %edi
finish:
    mov $60, %eax
    syscall
.section .note.GNU-stack,"",@progbits
