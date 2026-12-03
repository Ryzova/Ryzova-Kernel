/* SPDX-License-Identifier: GPL-3.0-only */
/* A live Compact application announces readiness before entering a bounded-by-runtime compute loop. */
.global _start
.text
_start:
    mov $1, %eax
    mov $1, %edi
    lea ready(%rip), %rsi
    mov $6, %edx
    syscall
work:
    add $1, %eax
    jmp work
.section .rodata
ready: .ascii "READY\n"
.section .note.GNU-stack,"",@progbits
