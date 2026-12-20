/* SPDX-License-Identifier: GPL-3.0-only */
/* Run unchanged on AMD64 Linux and Compact Linux. Only signal this process. */
.global _start
.text
_start:
    mov $39,%eax
    syscall
    mov %eax,%r12d
    mov $13,%eax
    mov $10,%edi
    mov $action,%esi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    test %rax,%rax
    jne fail
    mov $14,%eax
    xor %edi,%edi
    mov $mask,%esi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    test %rax,%rax
    jne fail
    mov $2,%ebx
raise:
    mov $62,%eax
    mov %r12d,%edi
    mov $10,%esi
    syscall
    test %rax,%rax
    jne fail
    dec %ebx
    jne raise
    mov $127,%eax
    mov $pending,%edi
    mov $8,%esi
    syscall
    test %rax,%rax
    jne fail
    testq $512,pending
    jz fail
    cmpl $0,hits
    jne fail

    /* Unblocking delivers exactly once. Check red zone, GPR and XMM state. */
    movq $123,-96(%rsp)
    mov $987,%r14d
    movq %r14,%xmm0
    mov $14,%eax
    mov $1,%edi
    mov $mask,%esi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    cmp $42,%eax
    jne fail
    cmpq $123,-96(%rsp)
    jne fail
    cmp $987,%r14
    jne fail
    movq %xmm0,%rax
    cmp $987,%rax
    jne fail
    cmpl $1,hits
    jne fail
    mov $1,%eax
    mov $1,%edi
    mov $message,%esi
    mov $length,%edx
    syscall
    cmp $length,%eax
    jne fail
    xor %edi,%edi
    jmp done
handler:
    cmp $10,%edi
    jne fail
    cmpl $10,(%rsi)
    jne fail
    cmp %r12d,16(%rsi)
    jne fail
    mov %rsp,%rax
    and $15,%eax
    cmp $8,%eax
    jne fail
    incl hits
    xor %r14d,%r14d
    pxor %xmm0,%xmm0
    movq $42,144(%rdx) /* ucontext.uc_mcontext.gregs[REG_RAX] */
    ret
restorer:
    mov $15,%eax
    syscall
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.section .rodata
message: .ascii "TOS1-L4 SIGNAL OK\n"
.set length,.-message
mask: .quad 512
.data
hits: .long 0
pending: .quad 0
.balign 4096
.skip 4080
action: .quad handler,0x04000004,restorer,0
.section .note.GNU-stack,"",@progbits
