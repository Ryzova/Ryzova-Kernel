/* SPDX-License-Identifier: GPL-3.0-only */
/* Use a smaller gap to exercise the ordinary Compact Linux arena too. */
#ifndef L1_GAP
#define L1_GAP 1073741824
#endif
.global _start
.text
_start:
    movl $0x31534f54, first(%rip)       /* TOS1 */
    movl $0x0a214b4f, last(%rip)        /* OK!\n */
    mov $20, %eax
    mov $1, %edi
    lea vectors(%rip), %rsi
    mov $4, %edx
    syscall
    cmp $12, %rax
    jne failed

    mov $20, %eax
    mov $2, %edi
    lea vectors+48(%rip), %rsi
    mov $1, %edx
    syscall
    cmp $4, %rax
    jne failed

    mov $20, %eax
    xor %esi, %esi
    xor %edx, %edx
    syscall
    test %rax, %rax
    jne failed
    xor %edi, %edi
    jmp done
failed:
    mov $1, %edi
done:
    mov $60, %eax
    syscall

.section .rodata
.balign 4096
middle:
    .ascii "-L1 "
    .skip 4091-4
vectors:                               /* First iov_base straddles a page. */
    .quad first, 4
    .quad 0, 0
    .quad middle, 4
    .quad last, 4

.bss
.balign 4096
    .skip 4094
first:                                 /* Both four-byte buffers cross pages. */
    .skip L1_GAP
last:
    .skip 4
.section .note.GNU-stack,"",@progbits
