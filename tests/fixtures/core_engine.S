/* SPDX-License-Identifier: GPL-3.0-only */
/* Identical unsigned recurrence across ELF, PE and Mach-O. The Python
 * fixture generator computes the expected value independently. */
.global _start
.text
_start:
    mov $ROUNDS,%ecx
#ifdef K12_CARRY
    mov $11,%eax
    mov $0x9e3779b9,%r8d
1:
    add $-17,%rax
    adc %rax,%r8
    xor %r8,%rax
    sub $3,%r8
    dec %ecx
    jnz 1b
    cmp $CHECK,%r8d
#else
    mov $0x89abcdef,%eax
    mov $0x9e3779b9,%r8d
1:
    add %ecx,%eax
    xor %r8d,%eax
    mov %eax,%edx
    add %edx,%r8d
    sub $3,%r8d
    dec %ecx
    jnz 1b
    cmp $CHECK,%eax
#endif
    jne 2f
    xor %eax,%eax
#ifdef ELF_EXIT
    mov %eax,%edi
    mov $60,%eax
    syscall
#else
    ret
#endif
2:
    mov $7,%eax
#ifdef ELF_EXIT
    mov %eax,%edi
    mov $60,%eax
    syscall
#else
    ret
#endif
