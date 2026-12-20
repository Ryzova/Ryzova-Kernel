/* SPDX-License-Identifier: GPL-3.0-only */
/* AMD64 guest. No args exercises the pipes, one keeps the CPU busy,
 * two provide a deterministic nonzero application exit. */
.global _start
.text
_start:
    mov (%rsp),%rax
    cmp $2,%eax
    je spin
    cmp $3,%eax
    je fail
    mov $17,%ebx
more:
    mov $1,%eax
    mov $1,%edi
    lea payload(%rip),%rsi
    mov $4096,%edx
    syscall
    cmp $4096,%eax
    jne fail
    dec %ebx
    jnz more
    mov $1,%eax
    mov $2,%edi
    lea diagnostic(%rip),%rsi
    mov $10,%edx
    syscall
    xor %edi,%edi
    jmp done
spin:
    jmp spin
fail:
    mov $7,%edi
done:
    mov $60,%eax
    syscall
diagnostic:
    .ascii "K4_STDERR\n"
.balign 4096
payload:
    .fill 4096,1,0x51
