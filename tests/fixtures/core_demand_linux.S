/* SPDX-License-Identifier: GPL-3.0-only */
/* A 2 GiB anonymous mapping, followed by a fresh zeroed reuse of its space. */
.global _start
.text
_start:
    xor %ebp,%ebp
again:
    mov $9,%eax
    xor %edi,%edi
    mov $0x80000000,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js failed
    mov %rax,%rdi
    mov %rax,%rbx
    mov $2048,%ecx
1:
    cmpl $0,(%rbx)
    jne failed
    mov %ecx,(%rbx)
    add $1048576,%rbx
    dec %ecx
    jnz 1b
2:
    sub $1048576,%rbx
    inc %ecx
    cmp %ecx,(%rbx)
    jne failed
    cmp $2048,%ecx
    jne 2b
    mov $11,%eax
    mov $0x80000000,%esi
    syscall
    test %rax,%rax
    jne failed
    inc %ebp
    cmp $2,%ebp
    jne again
    xor %edi,%edi
    jmp done
failed:
    mov $7,%edi
done:
    mov $60,%eax
    syscall
