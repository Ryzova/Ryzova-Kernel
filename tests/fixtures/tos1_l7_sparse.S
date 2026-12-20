/* SPDX-License-Identifier: GPL-3.0-only */
/* A read/modify/write straddling two pages and a second location 1 GiB
 * away. Parent and child both write before the parent checks isolation. */
.global _start
.text
_start:
    movabs $0x1020304050607080, %r12
    mov %r12, area+4092
    mov %r12, area+1073745920
    mov $57, %eax
    syscall
    test %rax, %rax
    js fail
    jz child
    mov %rax, %rdi
    mov %rax, %r13
    incq area+4092
    sub $16, %rsp
    mov %rsp, %rsi
    xor %edx, %edx
    xor %r10d, %r10d
    mov $61, %eax
    syscall
    cmp %rax, %r13
    jne fail
    cmpl $0x2500, (%rsp)
    jne fail
    cmp %r12, area+1073745920
    jne fail
    inc %r12
    cmp %r12, area+4092
    jne fail
    xor %edi, %edi
    jmp done
child:
    cmp %r12, area+4092
    jne fail
    cmp %r12, area+1073745920
    jne fail
    notq area+4092
    movq $0, area+1073745920
    not %r12
    cmp %r12, area+4092
    jne fail
    mov $37, %edi
    jmp done
fail:
    mov $80, %edi
done:
    mov $60, %eax
    syscall
.bss
.balign 4096
area:
    .skip 1073750016
.section .note.GNU-stack,"",@progbits
